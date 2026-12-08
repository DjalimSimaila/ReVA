#!/usr/bin/env python3
"""Entraîne l'IA joueur 2 par imitation : prédit le tilt continu (right, up) du joueur.

Usage (dans nix develop) :
  dataset.py samples data/ samples/
  train.py samples/ modele/ [--epochs 60] [--hidden 64]

Entrées d'un échantillon (voir dataset.py samples) :
  - historique du tilt sur la fenêtre (h*_right, h*_up) : à l'inférence, ce sera le tilt
    produit par l'IA elle-même (boucle fermée) ;
  - notes à venir : dt normalisé, direction one-hot, durée de hold, présence.
  Le score/combo/PV ne sont pas utilisés : le geste ne doit pas en dépendre.
Sortie : (right, up) en degrés.

Écrit dans modele/ :
  policy.bin    poids (format décrit dans write_bin) pour l'inférence C++ (phase 4)
  policy.json   colonnes, normalisation, architecture, métriques
  policy.pt     checkpoint PyTorch
"""
import argparse
import csv
import json
import struct
from pathlib import Path

import numpy as np
import torch
from torch import nn

DIRS = 4


def load_csv(path):
    with open(path, newline="") as f:
        r = csv.reader(f)
        header = next(r)[1:]  # sans la colonne session
        rows = [list(map(float, row[1:])) for row in r]
    return header, np.asarray(rows, dtype=np.float32)


def features(header, data, norm, history=True):
    """Matrice d'entrée normalisée et cibles (degrés)."""
    col = {n: i for i, n in enumerate(header)}
    hist = sorted({n.rsplit("_", 1)[0] for n in header if n[0] == "h" and n[1].isdigit()},
                  key=lambda h: -int(h[1:]))
    look = len({n.split("_")[0] for n in header if n[0] == "n" and n[1].isdigit()})
    tilt = norm["tilt_scale"]
    dt_scale = norm["dt_scale"]
    hold_scale = norm["hold_scale"]
    parts = []
    for h in (hist if history else []):
        parts += [data[:, col[f"{h}_right"]] / tilt, data[:, col[f"{h}_up"]] / tilt]
    for k in range(look):
        d = data[:, col[f"n{k}_dir"]]
        present = (d >= 0).astype(np.float32)
        parts.append(present)
        parts.append(np.where(present > 0, data[:, col[f"n{k}_dt"]] / dt_scale, 0.0))
        for j in range(DIRS):
            parts.append((d == j).astype(np.float32))
        parts.append(data[:, col[f"n{k}_hold"]] / hold_scale)
    x = np.stack(parts, axis=1).astype(np.float32)
    y = np.stack([data[:, col["y_right"]], data[:, col["y_up"]]], axis=1)
    last = np.stack([data[:, col[f"{hist[-1]}_right"]], data[:, col[f"{hist[-1]}_up"]]], axis=1)
    return x, y.astype(np.float32), last.astype(np.float32)


class Policy(nn.Module):
    def __init__(self, n_in, hidden):
        super().__init__()
        self.net = nn.Sequential(nn.Linear(n_in, hidden), nn.Tanh(),
                                 nn.Linear(hidden, hidden), nn.Tanh(),
                                 nn.Linear(hidden, 2))

    def forward(self, x):
        return self.net(x)


def write_bin(model, path):
    """Format : 'REVA' u32 version=1, u32 nb_couches, puis par couche linéaire :
    u32 entrées, u32 sorties, f32 poids[sorties][entrées], f32 biais[sorties].
    Activation tanh entre les couches, aucune sur la dernière. Little-endian."""
    layers = [m for m in model.net if isinstance(m, nn.Linear)]
    with open(path, "wb") as f:
        f.write(b"REVA" + struct.pack("<II", 1, len(layers)))
        for l in layers:
            f.write(struct.pack("<II", l.in_features, l.out_features))
            f.write(l.weight.detach().cpu().numpy().astype("<f4").tobytes())
            f.write(l.bias.detach().cpu().numpy().astype("<f4").tobytes())


def metrics(pred, y, tilt_scale):
    err = np.abs(pred - y)
    return {"mae_deg": float(err.mean()), "rmse_deg": float(np.sqrt(((pred - y) ** 2).mean()))}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("samples")
    ap.add_argument("out")
    ap.add_argument("--epochs", type=int, default=60)
    ap.add_argument("--hidden", type=int, default=64)
    ap.add_argument("--lr", type=float, default=2e-3)
    ap.add_argument("--batch", type=int, default=256)
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--historique", action="store_true",
                    help="ajoute l'historique de tilt en entrée (copie le passé, déconseillé)")
    args = ap.parse_args()

    torch.manual_seed(args.seed)
    np.random.seed(args.seed)
    src = Path(args.samples)
    header, train = load_csv(src / "train.csv")
    meta = json.loads((src / "norm.json").read_text())
    # Échelles fixes et lisibles (pas de moyenne : le neutre est déjà 0 deg).
    norm = {"tilt_scale": 30.0, "dt_scale": float(meta["window_s"]) * 4, "hold_scale": 1.0}

    xs, ys, last = {}, {}, {}
    xs["train"], ys["train"], last["train"] = features(header, train, norm, args.historique)
    for part in ("val", "test"):
        p = src / f"{part}.csv"
        if p.exists():
            h, d = load_csv(p)
            assert h == header, f"colonnes différentes dans {p}"
            xs[part], ys[part], last[part] = features(h, d, norm, args.historique)

    n_in = xs["train"].shape[1]
    model = Policy(n_in, args.hidden)
    opt = torch.optim.Adam(model.parameters(), lr=args.lr)
    xt = torch.from_numpy(xs["train"])
    yt = torch.from_numpy(ys["train"] / norm["tilt_scale"])
    val = "val" if "val" in xs else "train"
    xv = torch.from_numpy(xs[val])

    def predict(x):
        model.eval()
        with torch.no_grad():
            return model(x).numpy() * norm["tilt_scale"]

    best, best_state = float("inf"), None
    for epoch in range(args.epochs):
        model.train()
        perm = torch.randperm(len(xt))
        for i in range(0, len(xt), args.batch):
            idx = perm[i:i + args.batch]
            loss = nn.functional.smooth_l1_loss(model(xt[idx]), yt[idx])
            opt.zero_grad()
            loss.backward()
            opt.step()
        m = metrics(predict(xv), ys[val], norm["tilt_scale"])
        if m["mae_deg"] < best:
            best, best_state = m["mae_deg"], {k: v.clone() for k, v in model.state_dict().items()}
        if epoch % 10 == 0 or epoch == args.epochs - 1:
            print(f"epoch {epoch:3d}  loss {loss.item():.4f}  {val} MAE {m['mae_deg']:.2f} deg")
    model.load_state_dict(best_state)

    report = {}
    for part in xs:
        pred = predict(torch.from_numpy(xs[part]))
        report[part] = {
            "n": len(xs[part]),
            "ia": metrics(pred, ys[part], 0),
            # références : tilt neutre, et répéter le dernier tilt de l'historique
            "neutre": metrics(np.zeros_like(ys[part]), ys[part], 0),
            "repete_dernier": metrics(last[part], ys[part], 0),
        }
        r = report[part]
        print(f"{part:5s} n={r['n']:6d}  IA {r['ia']['mae_deg']:.2f}  neutre {r['neutre']['mae_deg']:.2f}"
              f"  dernier {r['repete_dernier']['mae_deg']:.2f}  (MAE deg)")

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    write_bin(model, out / "policy.bin")
    torch.save(model.state_dict(), out / "policy.pt")
    (out / "policy.json").write_text(json.dumps({
        "version": 1, "inputs": n_in, "history": args.historique, "hidden": args.hidden, "activation": "tanh",
        "outputs": ["tilt_right_deg", "tilt_up_deg"], "norm": norm,
        "window_s": meta["window_s"], "rate_hz": meta["rate_hz"],
        "sample_columns": header, "metrics": report,
        # vérifié au chargement par le C++ (src/ai/policy.cpp) : features + poids cohérents
        "check": {"input": xs[val][0].tolist(),
                  "output": model(torch.from_numpy(xs[val][:1])).detach().numpy()[0].tolist()}, "split": meta.get("split", {}),
    }, indent=2))
    print(f"modèle écrit dans {out}")


if __name__ == "__main__":
    main()
