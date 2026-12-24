#!/usr/bin/env python3
"""Thread scaling: nodes per second and time to depth for 1, 2, 4 ... threads.

usage: scaling.py [engine] [--max 32] [--depth 20]
Counts above the number of hardware threads only measure oversubscription and are marked so.
"""
import argparse, json, os, subprocess, time

ap = argparse.ArgumentParser()
ap.add_argument("engine", nargs="?", default="bin/omniscient")
ap.add_argument("--max", type=int, default=2 * os.cpu_count())
ap.add_argument("--depth", type=int, default=20)
ap.add_argument("--json")
a = ap.parse_args()
FENS = ["rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", "r1bq1rk1/pp2bppp/2n1pn2/3p4/3P4/2NBPN2/PP3PPP/R1BQ1RK1 w - - 4 9",
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 10", "4rrk1/1p1nq3/p7/2p1P1pp/3P2bp/3Q1Bn1/PPPB4/1K2R1NR w - - 40 21",
        "8/1p3pp1/7p/5P1P/2k3P1/8/2K2P2/8 w - - 0 1", "2rq1rk1/pb1n1ppN/4p3/1pb5/3P1Pn1/P1N5/1PQ1B1PP/R1B2RK1 b - - 0 16"]
rows, t = [], 1
while t <= a.max:
    p = subprocess.Popen([a.engine], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
    p.stdin.write(f"setoption name Hash value 128\nsetoption name Threads value {t}\n")
    nodes = secs = 0
    for f in FENS:
        p.stdin.write(f"ucinewgame\nisready\nposition fen {f}\n")
        while p.stdout.readline().strip() != "readyok":
            pass
        t0 = time.time()
        p.stdin.write(f"go depth {a.depth}\n")
        last = ""
        while not (l := p.stdout.readline()).startswith("bestmove"):
            last = l if " nodes " in l else last
        secs += time.time() - t0
        nodes += int(last.split(" nodes ")[1].split()[0])
    p.stdin.write("quit\n")
    p.wait()
    rows.append({"threads": t, "nps": int(nodes / secs), "seconds_to_depth": round(secs, 2), "oversubscribed": t > os.cpu_count()})
    r = rows[-1]
    print(f"{t:>3} threads  {r['nps']:>10} nps  x{r['nps'] / rows[0]['nps']:.2f}   time to depth {a.depth}: {r['seconds_to_depth']:.2f}s  x{rows[0]['seconds_to_depth'] / max(secs, 1e-9):.2f}"
          + ("   (more threads than CPUs)" if r["oversubscribed"] else ""))
    t *= 2
if a.json:
    json.dump({"depth": a.depth, "cpus": os.cpu_count(), "rows": rows}, open(a.json, "w"), indent=1)
