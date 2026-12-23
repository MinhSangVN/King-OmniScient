#!/usr/bin/env python3
"""Maximum-likelihood rating of the first engine of a gauntlet against anchors of known rating.

usage: rating.py gauntlet.pgn name anchor=rating [anchor=rating ...]
Logistic Elo model; the 95% interval covers sampling error of our games only, found by a
bootstrap over openings (both colours of an opening stay together).
"""
import collections, json, math, random, re, sys

pgn, me, anchors = sys.argv[1], sys.argv[2], {k: float(v) for k, v in (x.split("=") for x in sys.argv[3:])}
pairs = collections.defaultdict(list)
for g in open(pgn).read().split("[Event ")[1:]:
    h = dict(re.findall(r'\[(\w+) "(.*?)"\]', g))
    w = h["White"] == me
    s = {"1-0": 1, "0-1": 0}.get(h["Result"], 0.5)
    opp = h["Black"] if w else h["White"]
    pairs[opp, h.get("FEN")].append((anchors[opp], s if w else 1 - s))


def fit(ps):
    games = [x for p in ps for x in p]
    lo, hi = 0.0, 6000.0
    while hi - lo > 0.01:
        m = (lo + hi) / 2
        if sum(1 / (1 + 10 ** ((a - m) / 400)) for a, _ in games) < sum(s for _, s in games):
            lo = m
        else:
            hi = m
    return lo


ps = list(pairs.values())
rnd = random.Random(1)
b = sorted(fit(rnd.choices(ps, k=len(ps))) for _ in range(600))
r = {"rating": round(fit(ps)), "low95": round(b[14]), "high95": round(b[584]), "games": sum(map(len, ps)), "anchors": anchors}
for a in anchors:
    q = [p for p in ps if p[0][0] == anchors[a]]
    sc = [s for p in q for _, s in p]
    r[a] = {"games": len(sc), "win": sc.count(1), "draw": sc.count(0.5), "loss": sc.count(0), "performance": round(fit(q))}
print(json.dumps(r, indent=1))
