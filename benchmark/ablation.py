#!/usr/bin/env python3
"""Measure what each search technique is worth by switching it off.

usage: benchmark/ablation.py [--games 400] [--nodes 20000 | --tc 3+0.03] [--only 0,1,2] [--out benchmark/results/ablation.json]

Plays "engine without technique X" against the complete engine. A negative Elo means that the
technique helps. Needs `make tune bin/match`. Feature numbers follow enum Feature in params.h.
"""
import argparse, json, os, re, subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)
src = open("src/params.h").read()
names = re.findall(r'"([^"]+)"', src[src.index("FeatureName[F_NB]"):src.index("inline bool on")])
p = argparse.ArgumentParser()
p.add_argument("--games", type=int, default=400)
p.add_argument("--nodes", type=int, default=0)
p.add_argument("--tc", default="3+0.03")
p.add_argument("--only")
p.add_argument("--concurrency", type=int, default=os.cpu_count())
p.add_argument("--out", default="benchmark/results/ablation.json")
a = p.parse_args()
lim = f"nodes={a.nodes}" if a.nodes else f"tc={a.tc}"
rows = json.load(open(a.out))["rows"] if os.path.exists(a.out) else []
for i in ([int(x) for x in a.only.split(",")] if a.only else range(len(names))):
    if any(r["feature"] == names[i] and r["limit"] == lim for r in rows):
        continue
    tmp = "/tmp/ablation.json"
    subprocess.run(["bin/match", "--a", f"cmd=bin/omniscient-tune name=without {lim} option.Hash=16 option.DisableFeatures={1 << i}", "--b",
                    f"cmd=bin/omniscient-tune name=full {lim} option.Hash=16", "--openings", "opening/suite.epd", "--games", str(a.games),
                    "--concurrency", str(a.concurrency), "--json", tmp, "--seed", str(100 + i)], check=True, stdout=subprocess.DEVNULL)
    r = json.load(open(tmp))["results"][0]
    rows.append({"feature": names[i], "limit": lim, "games": r["games"], "elo_without": r["elo"], "error95": r["error95"],
                 "wdl": [r["wins"], r["draws"], r["losses"]]})
    print(f"{names[i]:<45} without: {r['elo']:+7.1f} +/- {r['error95']:.1f}  ({r['games']} games, {lim})", flush=True)
    json.dump({"note": "Elo of the engine with one technique disabled, against the complete engine", "rows": rows}, open(a.out, "w"), indent=1)
