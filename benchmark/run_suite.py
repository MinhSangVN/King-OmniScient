#!/usr/bin/env python3
"""Run EPD best-move suites. usage: run_suite.py engine file.epd [file.epd ...] [--nodes 200000] [--json out]"""
import argparse, collections, json, os
import chess, chess.engine

ap = argparse.ArgumentParser()
ap.add_argument("engine")
ap.add_argument("suites", nargs="+")
ap.add_argument("--nodes", type=int, default=200000)
ap.add_argument("--json")
a = ap.parse_args()
e = chess.engine.SimpleEngine.popen_uci(a.engine)
e.configure({"Hash": 32})
report = {}
for path in a.suites:
    ok, n, by = 0, 0, collections.defaultdict(lambda: [0, 0])
    for line in open(path):
        if not line.strip():
            continue
        b, ops = chess.Board.from_epd(line)
        hit = e.play(b, chess.engine.Limit(nodes=a.nodes), game=object()).move in ops["bm"]
        n += 1
        ok += hit
        for m in str(ops.get("c0", "all")).split(","):
            by[m][0] += hit
            by[m][1] += 1
    name = os.path.basename(path)[:-4]
    report[name] = {"solved": ok, "positions": n, "nodes": a.nodes, "by_theme": {k: v for k, v in sorted(by.items())}}
    print(f"{name}: {ok}/{n} ({100 * ok / max(n, 1):.1f}%) at {a.nodes} nodes")
    for k, (x, y) in sorted(by.items()):
        print(f"   {k:<20} {x:>4}/{y}")
e.quit()
if a.json:
    json.dump({"engine": a.engine, "suites": report}, open(a.json, "w"), indent=1)
