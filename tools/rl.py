#!/usr/bin/env python3
"""Apprentissage par renforcement (PPO) du joueur IA, sur des maps aléatoires.

L'IA choisit à chaque image un tilt continu (droite, haut) en degrés, à partir des 8
prochaines notes (même observation que l'inférence C++). Elle s'entraîne sur le VRAI jeu
(RhythmGame + GameSession + TiltDetector, en C++ via build/libreva_rlenv.so), sur des maps
générées au hasard à chaque partie. Elle est validée sur des maps aléatoires fixes et sur
les vraies maps de assets/maps (jamais vues à l'entraînement).

Usage (dans nix develop, après `cmake --build build`) :
  python3 tools/rl.py modele_rl/ [--iters 300] [--ouvrir]
  puis ouvrir http://127.0.0.1:8765 : courbes + replay du joueur à chaque étape.

Sorties dans modele_rl/ : policy.bin + policy.json (meilleur modèle en validation, même
format que train.py : ./CoursOpenCv ... --ia-modele modele_rl), dernier/ (dernier modèle),
metrics.jsonl, replay_*.json.
"""
import argparse
import ctypes
import http.server
import json
import math
import socketserver
import sys
import threading
import time
import webbrowser
from pathlib import Path

import numpy as np
import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))
from train import write_bin  # noqa: E402  (format policy.bin)

OBS = 56
TILT = 30.0          # degrés pour une sortie de 1.0 (= norm.tilt_scale du modèle)
ACT_CLIP = 1.5       # sortie bornée à +-45 degrés
FAILED = 6           # GameSession::Phase::Failed
HERE = Path(__file__).resolve().parent
ROOT = HERE.parent


# ---------------------------------------------------------------- environnement (C++)

class Batch:
    """N parties du vrai jeu en parallèle (libreva_rlenv.so)."""

    def __init__(self, n, fps=60.0, lib=None):
        path = Path(lib) if lib else ROOT / "build" / "libreva_rlenv.so"
        if not path.exists():
            sys.exit(f"{path} introuvable : cmake --build build --target reva_rlenv")
        L = self.lib = ctypes.CDLL(str(path))
        f32 = np.ctypeslib.ndpointer(np.float32, flags="C_CONTIGUOUS")
        f64 = np.ctypeslib.ndpointer(np.float64, flags="C_CONTIGUOUS")
        i32 = np.ctypeslib.ndpointer(np.int32, flags="C_CONTIGUOUS")
        u8 = np.ctypeslib.ndpointer(np.uint8, flags="C_CONTIGUOUS")
        L.rl_create.restype = ctypes.c_void_p
        L.rl_create.argtypes = [ctypes.c_int, ctypes.c_double]
        L.rl_destroy.argtypes = [ctypes.c_void_p]
        L.rl_obs_size.restype = ctypes.c_int
        L.rl_reset.argtypes = [ctypes.c_void_p, ctypes.c_int, f64, i32, f64, ctypes.c_int,
                               ctypes.c_double, f32]
        L.rl_step.argtypes = [ctypes.c_void_p, f32, f32, f32, u8, i32]
        L.rl_observe.argtypes = [ctypes.c_void_p, ctypes.c_int, f32]
        L.rl_info.argtypes = [ctypes.c_void_p, ctypes.c_int, f64]
        L.rl_events.restype = ctypes.c_int
        L.rl_events.argtypes = [ctypes.c_void_p, ctypes.c_int, f64, ctypes.c_int]
        assert L.rl_obs_size() == OBS, "taille d'observation différente de tools/rl.py"
        self.n, self.fps = n, fps
        self.h = L.rl_create(n, fps)
        self.obs = np.zeros((n, OBS), np.float32)
        self.rew = np.zeros(n, np.float32)
        self.done = np.zeros(n, np.uint8)
        self.judg = np.zeros((n, 5), np.int32)
        self.max_score = np.ones(n)  # score maximal de la map en cours
        self._info = np.zeros(16)
        self._ev = np.zeros((64, 5))

    def __del__(self):
        if getattr(self, "h", None):
            self.lib.rl_destroy(self.h)
            self.h = None

    def reset(self, i, m):
        t = np.ascontiguousarray(m["t"], np.float64)
        d = np.ascontiguousarray(m["dir"], np.int32)
        e = np.ascontiguousarray(m["end"], np.float64)
        self.lib.rl_reset(self.h, i, t, d, e, len(t), float(m.get("approach", 1.5)),
                          self.obs[i])
        self.max_score[i] = 300.0 * (len(t) + int((e > t).sum()))

    def step(self, actions_deg):
        a = np.ascontiguousarray(actions_deg, np.float32)
        self.lib.rl_step(self.h, a, self.obs, self.rew, self.done, self.judg)

    def info(self, i):
        self.lib.rl_info(self.h, i, self._info)
        return self._info.copy()

    def events(self, i):
        n = self.lib.rl_events(self.h, i, self._ev, len(self._ev))
        return self._ev[:n].copy()


# ---------------------------------------------------------------- maps aléatoires

def gen_map(rng, duration=None):
    """Map aléatoire plausible : BPM, densité par sections, répétitions/escaliers, holds,
    longs silences (jusqu'à ~3,5 s, comme les maps osu! faciles), rafales serrées (>= 0,25 s).
    Une seule feuille : aucune note pendant un hold."""
    bpm = rng.uniform(60, 200)
    beat = 60.0 / bpm
    dur = duration or rng.uniform(35, 70)
    t = rng.uniform(2.5, 9.0)
    notes, last_dir = [], int(rng.integers(4))
    while t < dur:
        section = int(rng.choice([4, 8, 16])) * beat
        # pas en temps de battement : de la rafale au gros silence
        step = beat * float(rng.choice([4.0, 3.0, 2.0, 2.0, 2.0, 1.0, 1.0, 1.0, 0.5, 0.5]))
        step = min(max(step, 0.25), 3.5)
        p_hold = float(rng.choice([0.0, 0.0, 0.1, 0.2, 0.35]))
        s_end = t + section
        while t < s_end and t < dur:
            r = rng.random()
            if r < 0.25:
                d = last_dir
            elif r < 0.45:
                d = last_dir ^ 1  # côté opposé (haut<->bas, gauche<->droite)
            else:
                d = int(rng.integers(4))
            end = 0.0
            if rng.random() < p_hold:
                end = t + min(3.0, max(0.4, beat * float(rng.choice([1, 2, 3, 4, 6]))))
            notes.append((t, d, end))
            last_dir = d
            t = (end if end else t) + step
            if end:
                t += 0.15                       # le temps de changer de côté
            if rng.random() < 0.04:             # silence occasionnel
                t += float(rng.uniform(1.0, 3.5))
    arr = np.array(notes)
    return {"t": arr[:, 0], "dir": arr[:, 1].astype(np.int32), "end": arr[:, 2],
            "approach": 1.5, "bpm": bpm}


def load_real_maps(root):
    maps = {}
    for p in sorted(Path(root).rglob("*.json")):
        try:
            j = json.loads(p.read_text())
            notes = sorted(j["notes"], key=lambda n: n["t"])
        except Exception:
            continue
        if len(notes) < 10:
            continue
        name = p.parent.name if p.name == "map.json" else p.stem
        maps[name] = {"t": np.array([n["t"] / 1000 for n in notes]),
                      "dir": np.array([n.get("dir", 0) for n in notes], np.int32),
                      "end": np.array([n.get("end", 0) / 1000 for n in notes]),
                      "approach": j.get("approach_s", 1.5), "bpm": j.get("bpm", 120)}
    return maps


# ---------------------------------------------------------------- réseaux

class Actor(nn.Module):
    """Même structure que train.Policy : write_bin l'exporte pour le runtime C++."""

    def __init__(self, hidden):
        super().__init__()
        self.net = nn.Sequential(nn.Linear(OBS, hidden), nn.Tanh(),
                                 nn.Linear(hidden, hidden), nn.Tanh(),
                                 nn.Linear(hidden, 2))
        with torch.no_grad():
            self.net[-1].weight.mul_(0.01)
            self.net[-1].bias.zero_()

    def forward(self, x):
        return self.net(x)


def make_critic(hidden):
    return nn.Sequential(nn.Linear(OBS, hidden), nn.Tanh(), nn.Linear(hidden, hidden),
                         nn.Tanh(), nn.Linear(hidden, 1))


# ---------------------------------------------------------------- évaluation / replay

def evaluate(actor, maps, fps, record=False):
    """Parties déterministes (sortie moyenne) sur des maps fixes. Retourne un résumé par
    map et, si record, le replay de la première (tilt, état, jugements)."""
    env = Batch(len(maps), fps)
    for i, m in enumerate(maps):
        env.reset(i, m)
    finished = np.zeros(len(maps), bool)
    res = [None] * len(maps)
    rec = {"tr": [], "tu": [], "ad": [], "hp": [], "score": [], "combo": [], "song": [],
           "events": []} if record else None
    skip = max(1, int(round(fps / 30)))
    for step in range(int(fps * 400)):
        with torch.no_grad():
            a = actor(torch.from_numpy(env.obs)).clamp(-ACT_CLIP, ACT_CLIP).numpy() * TILT
        env.step(a)
        if record and not finished[0]:
            for e in env.events(0):
                rec["events"].append([round(float(e[0]), 3), int(e[1]), int(e[2]),
                                      int(e[3]), int(e[4])])
            if step % skip == 0:
                inf = env.info(0)
                rec["tr"].append(round(float(inf[13]), 2))
                rec["tu"].append(round(float(inf[14]), 2))
                rec["ad"].append(int(inf[12]))
                rec["hp"].append(int(inf[3]))
                rec["score"].append(int(inf[1]))
                rec["combo"].append(int(inf[4]))
                rec["song"].append(round(float(inf[0]), 3))
        for i in range(len(maps)):
            if env.done[i] and not finished[i]:
                finished[i] = True
                inf = env.info(i)
                res[i] = {"score": inf[1] / env.max_score[i], "accuracy": inf[2] / 100.0,
                          "failed": bool(inf[11] == FAILED), "perfect": int(inf[6]),
                          "miss": int(inf[10]), "judged": int(inf[15])}
        if finished.all():
            break
    for i in range(len(maps)):
        if res[i] is None:
            inf = env.info(i)
            res[i] = {"score": inf[1] / env.max_score[i], "accuracy": inf[2] / 100.0,
                      "failed": True, "perfect": int(inf[6]), "miss": int(inf[10]),
                      "judged": int(inf[15])}
    return res, rec


def replay_payload(m, rec, it, res0, fps):
    skip = max(1, int(round(fps / 30)))
    return {"iteration": it, "hz": fps / skip, "map": {
        "t": [round(float(x), 3) for x in m["t"]], "dir": [int(x) for x in m["dir"]],
        "end": [round(float(x), 3) for x in m["end"]], "approach": m.get("approach", 1.5)},
        **rec, "final": res0}


# ---------------------------------------------------------------- serveur du tableau de bord

class Dashboard:
    def __init__(self, port, out):
        self.lock = threading.Lock()
        self.state = {"iters": [], "val": {}, "status": "démarrage", "config": {},
                      "replays": {}}
        self.replays = {}
        self.out = out
        dash = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def _send(self, body, ctype):
                data = body if isinstance(body, bytes) else body.encode()
                self.send_response(200)
                self.send_header("Content-Type", ctype)
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(data)

            def do_GET(self):
                path = self.path.split("?")[0]
                if path in ("/", "/index.html"):
                    self._send((HERE / "rl_dashboard.html").read_bytes(), "text/html; charset=utf-8")
                elif path == "/data.json":
                    with dash.lock:
                        self._send(json.dumps(dash.state), "application/json")
                elif path.startswith("/replay/"):
                    with dash.lock:
                        body = dash.replays.get(path[8:].removesuffix(".json"))
                    if body is None:
                        self.send_error(404)
                    else:
                        self._send(body, "application/json")
                else:
                    self.send_error(404)

        socketserver.ThreadingTCPServer.allow_reuse_address = True
        self.server = socketserver.ThreadingTCPServer(("127.0.0.1", port), Handler)
        self.server.daemon_threads = True
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def update(self, **kv):
        with self.lock:
            self.state.update(kv)

    def add_iter(self, row):
        with self.lock:
            self.state["iters"].append(row)

    def set_replay(self, name, payload, meta):
        with self.lock:
            self.replays[name] = json.dumps(payload)
            self.state["replays"][name] = meta


# ---------------------------------------------------------------- export

def export(actor, out, hidden, example_obs, extra):
    out.mkdir(parents=True, exist_ok=True)
    write_bin(actor, out / "policy.bin")
    actor.eval()
    with torch.no_grad():
        y = actor(torch.from_numpy(example_obs[None])).numpy()[0]
    meta = {"version": 1, "inputs": OBS, "history": False, "hidden": hidden,
            "activation": "tanh", "algo": "ppo", "outputs": ["tilt_right_deg", "tilt_up_deg"],
            "norm": {"tilt_scale": TILT, "dt_scale": 2.0, "hold_scale": 1.0},
            "check": {"input": example_obs.tolist(), "output": y.tolist()}, **extra}
    (out / "policy.json").write_text(json.dumps(meta, indent=2))


# ---------------------------------------------------------------- PPO

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("--iters", type=int, default=300)
    ap.add_argument("--envs", type=int, default=64, help="parties en parallèle")
    ap.add_argument("--steps", type=int, default=256, help="images par partie et par itération")
    ap.add_argument("--hidden", type=int, default=64)
    ap.add_argument("--fps", type=float, default=60.0)
    ap.add_argument("--lr", type=float, default=5e-4)
    ap.add_argument("--gamma", type=float, default=0.995)
    ap.add_argument("--lissage", type=float, default=0.003,
                    help="pénalité sur les à-coups du tilt (rend le geste plus naturel)")
    ap.add_argument("--std", type=float, default=0.5, help="écart-type initial (x30 deg)")
    ap.add_argument("--init", help="dossier d'un modèle (policy.bin) pour démarrer d'un modèle appris")
    ap.add_argument("--maps-reelles", default=str(ROOT / "assets" / "maps"),
                    help="vraies maps utilisées seulement pour valider")
    ap.add_argument("--val-every", type=int, default=5)
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--sans-serveur", action="store_true")
    ap.add_argument("--ouvrir", action="store_true", help="ouvre le tableau de bord")
    ap.add_argument("--quitter", action="store_true", help="quitte à la fin (sinon le tableau de bord reste actif)")
    ap.add_argument("--seed", type=int, default=0)
    args = ap.parse_args()

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    torch.manual_seed(args.seed)
    rng = np.random.default_rng(args.seed)
    N, T = args.envs, args.steps

    actor = Actor(args.hidden)
    critic = make_critic(args.hidden)
    log_std = nn.Parameter(torch.full((2,), math.log(args.std)))
    if args.init:
        from_bin = Path(args.init) / "policy.pt"
        if from_bin.exists():
            actor.load_state_dict(torch.load(from_bin))
            print(f"départ du modèle {args.init}")
    opt = torch.optim.Adam(list(actor.parameters()) + list(critic.parameters()) + [log_std],
                           lr=args.lr, eps=1e-5)

    # Validation : maps aléatoires fixes (graine à part) + vraies maps.
    vrng = np.random.default_rng(12345)
    val_random = [gen_map(vrng) for _ in range(8)]
    real = load_real_maps(args.maps_reelles)
    val_maps = val_random + list(real.values())
    val_names = [f"aléatoire {i + 1}" for i in range(len(val_random))] + list(real)
    print(f"validation : {len(val_random)} maps aléatoires + {len(real)} vraies maps")

    dash = None
    if not args.sans_serveur:
        dash = Dashboard(args.port, out)
        url = f"http://127.0.0.1:{args.port}"
        print(f"tableau de bord : {url}")
        if args.ouvrir:
            webbrowser.open(url)
        dash.update(config={"envs": N, "steps": T, "hidden": args.hidden, "fps": args.fps,
                            "lr": args.lr, "lissage": args.lissage, "iters": args.iters,
                            "val_names": val_names})

    env = Batch(N, args.fps)
    for i in range(N):
        env.reset(i, gen_map(rng))
    obs = torch.from_numpy(env.obs.copy())
    prev_a = torch.zeros(N, 2)
    ep_ret = np.zeros(N)

    buf_obs = torch.zeros(T, N, OBS)
    buf_act = torch.zeros(T, N, 2)
    buf_logp = torch.zeros(T, N)
    buf_rew = torch.zeros(T, N)
    buf_done = torch.zeros(T, N)
    buf_val = torch.zeros(T, N)

    best = -1.0
    t0 = time.time()
    total_steps = 0
    initial_done = False
    example_obs = None

    def run_validation(it, tag):
        nonlocal best, example_obs
        res, rec = evaluate(actor, val_maps, args.fps, record=True)
        sc = np.array([r["score"] for r in res])
        rnd, rl = sc[:len(val_random)], sc[len(val_random):]
        val = {"score": float(sc.mean()), "random": float(rnd.mean()),
               "real": float(rl.mean()) if len(rl) else None,
               "fail": float(np.mean([r["failed"] for r in res])),
               "maps": {n: {"score": float(r["score"]), "accuracy": float(r["accuracy"]),
                            "failed": r["failed"], "miss": r["miss"], "judged": r["judged"]}
                        for n, r in zip(val_names, res)}}
        payload = replay_payload(val_maps[0], rec, it, res[0], args.fps)
        meta = {"iteration": it, "score": float(res[0]["score"]), "failed": res[0]["failed"]}
        improved = val["score"] > best
        if dash:
            if tag:
                dash.set_replay(tag, payload, meta)
            dash.set_replay("latest", payload, meta)
            if improved:
                dash.set_replay("best", payload, meta)
        if improved:
            best = val["score"]
        example_obs = env.obs[0].copy() if example_obs is None else example_obs
        extra = {"iteration": it, "val_score": val["score"], "val": val["maps"]}
        export(actor, out / "dernier", args.hidden, example_obs, extra)
        torch.save(actor.state_dict(), out / "dernier" / "policy.pt")
        if improved:
            export(actor, out, args.hidden, example_obs, extra)
            torch.save(actor.state_dict(), out / "policy.pt")
        (out / f"replay_{'initial' if tag == 'initial' else 'latest'}.json").write_text(json.dumps(payload))
        return val, improved

    log = open(out / "metrics.jsonl", "w")
    val = None
    for it in range(args.iters + 1):
        if it == 0 or (it % args.val_every == 0):
            val, improved = run_validation(it, "initial" if not initial_done else None)
            initial_done = True
            if dash and it == 0:
                dash.update(val=val)
            print(f"  validation it {it}: score {100 * val['score']:.1f} % "
                  f"(aléatoire {100 * val['random']:.1f} %"
                  f"{'' if val['real'] is None else f', réelles {100 * val['real']:.1f} %'}) "
                  f"échecs {100 * val['fail']:.0f} %{'  *' if improved else ''}")
            if it == 0:
                if dash:
                    dash.add_iter({"it": 0, "steps": 0, "time": 0.0, "val": val["score"],
                                   "val_random": val["random"], "val_real": val["real"]})
                    dash.update(status="entraînement")
                continue
            if dash:
                dash.update(val=val)

        # ---- collecte
        tt = time.time()
        counts = np.zeros(5)
        ep_stats = []
        for t in range(T):
            with torch.no_grad():
                mean = actor(obs)
                std = log_std.exp()
                a = mean + std * torch.randn_like(mean)
                logp = (-0.5 * ((a - mean) / std) ** 2 - log_std - 0.9189385).sum(-1)
                v = critic(obs).squeeze(-1)
            buf_obs[t], buf_act[t], buf_logp[t], buf_val[t] = obs, a, logp, v
            env.step(a.clamp(-ACT_CLIP, ACT_CLIP).numpy() * TILT)
            r = torch.from_numpy(env.rew.copy())
            ep_ret += env.rew
            counts += env.judg.sum(0)
            r = r - args.lissage * ((a - prev_a) ** 2).sum(-1)
            prev_a = a
            buf_rew[t] = r
            buf_done[t] = torch.from_numpy(env.done.astype(np.float32))
            for i in np.nonzero(env.done)[0]:
                inf = env.info(i)
                ep_stats.append((ep_ret[i], inf[1] / env.max_score[i], inf[11] == FAILED))
                ep_ret[i] = 0.0
                env.reset(i, gen_map(rng))
                prev_a[i] = 0
            obs = torch.from_numpy(env.obs.copy())
        total_steps += N * T
        t_collect = time.time() - tt

        # ---- avantages (GAE)
        with torch.no_grad():
            last_v = critic(obs).squeeze(-1)
        adv = torch.zeros(T, N)
        gae = torch.zeros(N)
        for t in reversed(range(T)):
            nxt = last_v if t == T - 1 else buf_val[t + 1]
            nonterm = 1.0 - buf_done[t]
            delta = buf_rew[t] + args.gamma * nxt * nonterm - buf_val[t]
            gae = delta + args.gamma * 0.95 * nonterm * gae
            adv[t] = gae
        ret = adv + buf_val

        # ---- mise à jour PPO
        b_obs, b_act = buf_obs.reshape(-1, OBS), buf_act.reshape(-1, 2)
        b_logp, b_adv, b_ret = buf_logp.reshape(-1), adv.reshape(-1), ret.reshape(-1)
        b_val = buf_val.reshape(-1)
        n = len(b_obs)
        tu = time.time()
        pl = vl = kl = 0.0
        for epoch in range(4):
            perm = torch.randperm(n)
            for s in range(0, n, 4096):
                idx = perm[s:s + 4096]
                mean = actor(b_obs[idx])
                std = log_std.exp()
                logp = (-0.5 * ((b_act[idx] - mean) / std) ** 2 - log_std - 0.9189385).sum(-1)
                ratio = (logp - b_logp[idx]).exp()
                A = b_adv[idx]
                A = (A - A.mean()) / (A.std() + 1e-8)
                pg = -torch.min(ratio * A, ratio.clamp(0.8, 1.2) * A).mean()
                v = critic(b_obs[idx]).squeeze(-1)
                vloss = 0.5 * ((v - b_ret[idx]) ** 2).mean()
                loss = pg + 0.5 * vloss
                opt.zero_grad()
                loss.backward()
                nn.utils.clip_grad_norm_(list(actor.parameters()) + list(critic.parameters()) + [log_std], 0.5)
                opt.step()
                with torch.no_grad():
                    kl = float((b_logp[idx] - logp).mean())
                pl, vl = float(pg.detach()), float(vloss.detach())
            if kl > 0.03:
                break
        t_update = time.time() - tu

        tot = counts.sum() or 1.0
        row = {"it": it, "steps": total_steps, "time": time.time() - t0,
               "ret": float(np.mean([e[0] for e in ep_stats])) if ep_stats else None,
               "train_score": float(np.mean([e[1] for e in ep_stats])) if ep_stats else None,
               "fail": float(np.mean([e[2] for e in ep_stats])) if ep_stats else None,
               "episodes": len(ep_stats),
               "perfect": float(counts[0] / tot), "touche": float(counts[1:4].sum() / tot),
               "miss": float(counts[4] / tot),
               "std": float(log_std.exp().mean() * TILT), "kl": kl, "pl": pl, "vl": vl,
               "sps": N * T / (t_collect + t_update),
               "val": val["score"], "val_random": val["random"], "val_real": val["real"]}
        log.write(json.dumps(row) + "\n")
        log.flush()
        if dash:
            dash.add_iter(row)
        if it % 5 == 0 or it <= 3:
            ts = "-" if row["train_score"] is None else f"{100 * row['train_score']:.1f}"
            print(f"it {it:4d}  {total_steps / 1e6:5.2f}M images  score train {ts} %  "
                  f"miss {100 * row['miss']:.0f} %  std {row['std']:.1f} deg  "
                  f"{row['sps']:.0f} img/s")

    val, improved = run_validation(args.iters, None)
    if dash:
        dash.update(val=val, status="terminé")
    print(f"terminé. meilleur modèle (validation {100 * best:.1f} %) : {out}/policy.bin")
    if dash and not args.quitter:
        print("tableau de bord toujours actif : Ctrl+C pour quitter")
        try:
            while True:
                time.sleep(3600)
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
