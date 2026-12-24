#!/usr/bin/env python3
"""Turn an SPSA state file into engine options, or write it into src/params.h.

  tuning/apply.py tuning/run1.json            print the options for bin/match
  tuning/apply.py tuning/run1.json --write    replace the defaults (only after a passed SPRT)
"""
import json, os, re, sys

v = {k: round(p["value"]) for k, p in json.load(open(sys.argv[1]))["parameters"].items()}
if "--write" in sys.argv:
    path = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "src/params.h")
    s = open(path).read()
    for k, x in v.items():
        s, n = re.subn(rf"X\({k}, -?\d+,", f"X({k}, {x},", s)
        assert n == 1, k
    open(path, "w").write(s)
else:
    print(" ".join(f"option.{k}={x}" for k, x in v.items()))
