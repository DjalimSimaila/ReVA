#!/usr/bin/env python3
"""Outillage des parties enregistrées avec --donnees (bibliothèque standard uniquement).

Usage :
  dataset.py check   data/            cohérence de chaque session (phase 1)
  dataset.py stats   data/            statistiques par session et globales
  dataset.py samples data/ out/ [--window 0.5] [--seed 0] [--val 0.15] [--test 0.15]
        échantillons nettoyés (fenêtre de tilt + notes à venir + état -> action),
        split train/val/test PAR SESSION, normalisation sauvegardée dans out/norm.json.

Format d'une session : voir include/game/dataset.hpp.
"""
import argparse
import bisect
import csv
import json
import math
import random
import sys
from pathlib import Path

PLAY = 2  # GameSession::Phase
JUDGES = ["perfect", "great", "good", "bad", "miss"]
DIRS = 4  # gauche, bas, haut, droite


def sessions(root):
    root = Path(root)
    if not root.is_dir():
        sys.exit(f"{root} : dossier introuvable")
    if (root / "meta.json").exists():
        return [root]
    return sorted(p for p in root.iterdir() if p.is_dir() and (p / "meta.json").exists())


def _read_csv(path):
    """Lignes numériques ; une dernière ligne tronquée (partie en cours) est ignorée."""
    rows = []
    with open(path, newline="") as f:
        for row in csv.DictReader(f):
            try:
                rows.append({k: float(v) for k, v in row.items()})
            except (TypeError, ValueError):
                break
    return rows


def load(path):
    path = Path(path)
    meta = json.loads((path / "meta.json").read_text())
    frames = _read_csv(path / "frames.csv")
    events = _read_csv(path / "events.csv")
    rp = path / "result.json"
    result = json.loads(rp.read_text()) if rp.exists() else None
    return {"path": path, "meta": meta, "frames": frames, "events": events, "result": result}


def segments(frames):
    """Morceaux de jeu continus : images Play consécutives à song_t croissant.
    Une pause (reprise avec léger retour en arrière) ou un redémarrage coupe le morceau."""
    segs, cur, prev = [], [], None
    for fr in frames:
        if fr["phase"] != PLAY:
            prev = None
            continue
        if prev is not None and (fr["frame"] != prev["frame"] + 1 or fr["song_t"] < prev["song_t"]):
            prev = None
        if prev is None and cur:
            segs.append(cur)
            cur = []
        cur.append(fr)
        prev = fr
    if cur:
        segs.append(cur)
    return segs


def clean(frames, min_dt=1e-4):
    """Images exploitables par morceau : feuille vue et calibrée, sans doublon de song_t
    (rendu plus rapide que l'horloge musicale)."""
    out = []
    for seg in segments(frames):
        kept, last = [], -math.inf
        for fr in seg:
            if fr["found"] != 1 or fr["calibrated"] != 1 or fr["song_t"] - last < min_dt:
                continue
            last = fr["song_t"]
            kept.append(fr)
        if kept:
            out.append(kept)
    return out


# ---------------------------------------------------------------- check

def check(s):
    errs, warn = [], []
    fr, ev, res = s["frames"], s["events"], s["result"]
    if not fr:
        errs.append("frames.csv vide")
        return errs, warn
    if res is None:
        warn.append("pas de result.json (partie non terminée proprement)")
    # song_t continu pendant Play (hors pauses / reprises)
    # song_t continu : sans pause entre deux images Play consécutives, il ne recule pas
    # (un saut vers le début = redémarrage non clos) et ne saute pas.
    back = gaps = 0
    for a, b in zip(fr, fr[1:]):
        if a["phase"] == PLAY and b["phase"] == PLAY:
            back += b["song_t"] < a["song_t"] - 1e-6
            gaps += b["song_t"] - a["song_t"] > 0.25
    if back:
        errs.append(f"song_t recule {back} fois en jeu continu (redémarrage dans la session ?)")
    if gaps:
        warn.append(f"{gaps} saut(s) > 250 ms de song_t en jeu continu (saccade ?)")
    # judged compte aussi les fins de hold : il doit égaler le nombre de lignes d'events.
    last = fr[-1]
    if int(last["judged"]) != len(ev):
        msg = f"judged final {int(last['judged'])} != {len(ev)} lignes dans events.csv"
        # sans result.json, events.csv peut ne pas encore être vidé sur disque
        (errs if res else warn).append(msg)
    counts = {j: sum(1 for e in ev if int(e["judgement"]) == i) for i, j in enumerate(JUDGES)}
    if ev and int(last["last_judge"]) != int(ev[-1]["judgement"]):
        warn.append("dernier jugement de frames.csv != dernière ligne de events.csv")
    if res:
        for j in JUDGES:
            if res[j] != int(last[j]):
                errs.append(f"result.{j}={res[j]} != frames {int(last[j])}")
            if res[j] != counts[j]:
                warn.append(f"result.{j}={res[j]} != events {counts[j]}")
        if res["frames"] != len(fr):
            errs.append(f"result.frames={res['frames']} != {len(fr)} lignes")
    return errs, warn


# ---------------------------------------------------------------- stats

def stats(s):
    fr, ev, meta = s["frames"], s["events"], s["meta"]
    segs = segments(fr)
    good = clean(fr)
    dur = sum(sg[-1]["song_t"] - sg[0]["song_t"] for sg in segs)
    wall = fr[-1]["t"] - fr[0]["t"] if len(fr) > 1 else 0.0
    errors = [e["error_ms"] for e in ev if int(e["judgement"]) != 4 and e["tail"] == 0]
    dirs = [0] * DIRS
    for n in meta["notes"]:
        if 0 <= n["dir"] < DIRS:
            dirs[n["dir"]] += 1
    judged = {j: sum(1 for e in ev if int(e["judgement"]) == i) for i, j in enumerate(JUDGES)}
    tot = max(1, sum(judged.values()))
    mean = sum(errors) / len(errors) if errors else 0.0
    sd = math.sqrt(sum((x - mean) ** 2 for x in errors) / len(errors)) if errors else 0.0
    return {
        "session": s["path"].name,
        "mode": meta["game_mode"],
        "map": Path(meta["map_path"]).parent.name or meta["map_path"],
        "duree_jeu_s": round(dur, 1),
        "fps": round(len(fr) / wall, 1) if wall > 0 else 0,
        "frames_utiles": f"{sum(map(len, good))}/{len(fr)}",
        "morceaux": len(segs),
        "notes": len(meta["notes"]),
        "holds": sum(1 for n in meta["notes"] if "end" in n),
        "directions": dirs,
        "jugements": judged,
        "taux_miss": round(judged["miss"] / tot, 3),
        "erreur_ms": f"{mean:+.1f} ± {sd:.1f}",
        "issue": (s["result"] or {}).get("outcome", "?"),
    }


# ---------------------------------------------------------------- samples

def build_samples(s, window, step):
    """Une ligne = tilt sur [t-window, t] (pas `step`) + notes à venir + état -> action."""
    look = s["meta"]["lookahead"]
    n_hist = int(round(window / step))
    rows = []
    for fr in clean(s["frames"]):  # la fenêtre ne traverse jamais une pause/un redémarrage
        rows += _segment_samples(fr, look, n_hist, window, step)
    names = ([f"h{k}_{a}" for k in range(n_hist, 0, -1) for a in ("right", "up")]
             + [f"n{k}_{a}" for k in range(look) for a in ("dt", "dir", "hold")]
             + ["combo", "hp", "y_right", "y_up", "y_dir"])
    return names, rows


def _segment_samples(fr, look, n_hist, window, step):
    times = [f["song_t"] for f in fr]
    rows = []
    for i, f in enumerate(fr):
        t = f["song_t"]
        if t - times[0] < window:
            continue
        hist = []
        for k in range(n_hist, 0, -1):  # dernière image <= t - k*step (passé uniquement)
            g = fr[max(0, bisect.bisect_right(times, t - k * step, 0, i) - 1)]
            hist += [g["tilt_right"], g["tilt_up"]]
        notes = []
        for k in range(look):
            notes += [f[f"n{k}_dt"], f[f"n{k}_dir"], f[f"n{k}_hold"]]
        state = [f["combo"], f["hp"]]
        action = [f["tilt_right"], f["tilt_up"], f["active_dir"]]
        rows.append(hist + notes + state + action)
    return rows


def norm_stats(names, rows):
    """Moyenne / écart-type des colonnes continues (directions et cibles exclues)."""
    out = {}
    for c, name in enumerate(names):
        if name.endswith("_dir") or name.startswith("y_"):
            continue
        col = [r[c] for r in rows]
        m = sum(col) / len(col)
        sd = math.sqrt(sum((x - m) ** 2 for x in col) / len(col)) or 1.0
        out[name] = {"mean": m, "std": sd}
    return out


def cmd_samples(args):
    all_s = [p for p in sessions(args.root) if (p / "result.json").exists()]
    if not all_s:
        sys.exit("aucune session")
    rng = random.Random(args.seed)
    order = all_s[:]
    rng.shuffle(order)
    n = len(order)
    n_test = max(1, round(n * args.test)) if n >= 3 and args.test > 0 else 0
    n_val = max(1, round(n * args.val)) if n >= 3 and args.val > 0 else 0
    split = {}
    for k, p in enumerate(order):
        split[p] = "test" if k < n_test else "val" if k < n_test + n_val else "train"
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    writers, files, names, train_rows = {}, [], None, []
    for p in all_s:
        names, rows = build_samples(load(p), args.window, 1.0 / args.rate)
        part = split[p]
        if part not in writers:
            fh = open(out / f"{part}.csv", "w", newline="")
            files.append(fh)
            writers[part] = csv.writer(fh)
            writers[part].writerow(["session"] + names)
        for r in rows:
            writers[part].writerow([p.name] + [f"{x:.6g}" for x in r])
        if part == "train":
            train_rows += rows
        print(f"{p.name}: {len(rows)} échantillons -> {part}")
    for fh in files:
        fh.close()
    if train_rows:
        (out / "norm.json").write_text(json.dumps({
            "window_s": args.window, "rate_hz": args.rate,
            "columns": names, "norm": norm_stats(names, train_rows),
            "split": {p.name: split[p] for p in all_s},
        }, indent=2))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for c in ("check", "stats"):
        sub.add_parser(c).add_argument("root")
    sp = sub.add_parser("samples")
    sp.add_argument("root")
    sp.add_argument("out")
    sp.add_argument("--window", type=float, default=0.5)
    sp.add_argument("--rate", type=float, default=30.0, help="pas de l'historique de tilt (Hz)")
    sp.add_argument("--seed", type=int, default=0)
    sp.add_argument("--val", type=float, default=0.15)
    sp.add_argument("--test", type=float, default=0.15)
    args = ap.parse_args()

    if args.cmd == "samples":
        return cmd_samples(args)
    bad = 0
    for p in sessions(args.root):
        s = load(p)
        if args.cmd == "check":
            errs, warn = check(s)
            status = "ERREUR" if errs else "avert." if warn else "OK"
            print(f"[{status}] {p.name}")
            for e in errs:
                print("   x", e)
            for w in warn:
                print("   !", w)
            bad += bool(errs)
        else:
            print(json.dumps(stats(s), ensure_ascii=False))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
