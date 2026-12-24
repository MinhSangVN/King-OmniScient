#!/usr/bin/env python3
"""OmniScient automated improvement pipeline.

One generation:  self-play -> data set -> train NNUE -> (SPSA) -> build -> SPRT vs champion
                 -> promote or reject -> record everything in nets/registry.json

  training/pipeline.py run --generations 3 --minutes 60 --nodes 5000
  training/pipeline.py train --name gen2-h384 --data data/gen1.osg,data/gen2.osg --hidden 384
  training/pipeline.py test  --name gen2-h384 --hidden 384 --tc 5+0.05 --sprt 0,5
  training/pipeline.py status

A network is promoted only when the SPRT accepts H1. Validation loss is recorded, never used
to decide. The champion is nets/omniscient.nnue, which `make` embeds.
"""
import argparse, hashlib, json, os, shutil, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)
REG, CHAMP = "nets/registry.json", "nets/omniscient.nnue"


def sh(cmd):
    print("$ " + " ".join(cmd), flush=True)
    return subprocess.run(cmd).returncode


def must(cmd):
    if sh(cmd):
        sys.exit("command failed: " + " ".join(cmd))


def load():
    return json.load(open(REG)) if os.path.exists(REG) else {"champion": None, "networks": []}


def save(r):
    os.makedirs("nets", exist_ok=True)
    json.dump(r, open(REG + ".tmp", "w"), indent=2)
    os.replace(REG + ".tmp", REG)


def entry(r, name):
    for n in r["networks"]:
        if n["name"] == name:
            return n
    n = {"name": name, "status": "candidate"}
    r["networks"].append(n)
    return n


def sha(path):
    return hashlib.sha256(open(path, "rb").read()).hexdigest()


def arch(a):
    return [f"HIDDEN={a.hidden}", f"KING_BUCKETS={a.king_buckets}"]


def champion_arch(r):
    for n in r["networks"]:
        if n["name"] == r["champion"]:
            return [f"HIDDEN={n['hidden']}", f"KING_BUCKETS={n['king_buckets']}"]
    return []


def selfplay(a, gen):
    r = load()
    os.makedirs(a.data_dir, exist_ok=True)
    out = f"{a.data_dir}/gen{gen}{f'-s{a.shard}' if a.shard else ''}.osg"
    must(["make", "-s", "-B", "bin/selfplay", *champion_arch(r)])
    must(["bin/selfplay", "--out", out, "--positions", str(a.positions), "--minutes", str(a.minutes), "--nodes", str(a.nodes),
          "--threads", str(a.threads), "--generation", str(gen), "--seed", str(1000 + gen + 100000 * a.shard), "--openings", "opening/lines.epd"])
    return out


def train(a, name, data):
    net, log = f"{a.data_dir}/{name}.nnue", f"nets/logs/{name}.json"
    os.makedirs("nets/logs", exist_ok=True)
    must(["make", "-s", "-B", "bin/train", *arch(a)])
    cmd = ["bin/train", "--data", data, "--out", net, "--epochs", str(a.epochs), "--wdl", str(a.wdl), "--lr", str(a.lr),
           "--threads", str(a.threads), "--log", log, "--version", name]
    if a.init:
        cmd += ["--init", a.init]
    must(cmd)
    t = json.load(open(log))
    r = load()
    e = entry(r, name)
    e.update({"created": time.strftime("%Y-%m-%d %H:%M UTC", time.gmtime()), "sha256": sha(net), "hidden": a.hidden, "king_buckets": a.king_buckets,
              "architecture": t["architecture"], "train_positions": t["train_positions"], "validation_loss": t["final_validation_loss"],
              "epochs": t["epochs"], "wdl_weight": t["wdl_weight"], "initialised_from": os.path.basename(a.init or ""), "log": log, "data": [os.path.basename(x) for x in data.split(",")]})
    save(r)
    return net


def test(a, name):
    r = load()
    e = entry(r, name)
    net = f"{a.data_dir}/{name}.nnue"
    must(["make", "-s", "-B", "engine", "OUT=bin/candidate", f"EVALFILE={net}", *arch(a)])
    base = r["champion"] or "classical"
    must(["make", "-s", "-B", "engine", "OUT=bin/champion", *(champion_arch(r) if r["champion"] else ["EVALFILE=none"])])
    out = f"benchmark/results/{name}-vs-{base}.json"
    lim = f"nodes={a.test_nodes}" if a.test_nodes else f"tc={a.tc}"
    rc = sh(["bin/match", "--a", f"cmd=bin/candidate name={name} {lim} option.Hash=16", "--b", f"cmd=bin/champion name={base} {lim} option.Hash=16",
             "--openings", "opening/suite.epd", "--games", str(a.games), "--concurrency", str(a.threads), "--sprt", a.sprt, "--json", out,
             "--event", "network test", "--seed", str(len(r["networks"]))])
    res = json.load(open(out))["results"][0]
    e["benchmark"] = {"opponent": base, "file": out, **{k: res[k] for k in ("limit", "games", "elo", "error95", "sprt")}}
    if rc == 0:
        for n in r["networks"]:
            if n["status"] == "champion":
                n["status"] = "superseded"
        e["status"] = "champion"
        r["champion"] = name
        shutil.copy(net, CHAMP)
        # Make the new dimensions the build default.
        mk = open("Makefile").read().splitlines()
        mk = [f"HIDDEN   ?= {e['hidden']}" if l.startswith("HIDDEN ") else f"KING_BUCKETS ?= {e['king_buckets']}" if l.startswith("KING_BUCKETS ") else l for l in mk]
        open("Makefile", "w").write("\n".join(mk) + "\n")
        print(f"PROMOTED {name}")
    else:
        e["status"] = "rejected"
        print(f"REJECTED {name}")
    save(r)
    return rc == 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("cmd", choices=["run", "selfplay", "train", "test", "status"])
    p.add_argument("--name")
    p.add_argument("--data")
    p.add_argument("--data-dir", default="data")
    p.add_argument("--generation", type=int)
    p.add_argument("--generations", type=int, default=1)
    p.add_argument("--window", type=int, default=3, help="train on the data of the last N generations")
    p.add_argument("--minutes", type=int, default=60)
    p.add_argument("--positions", type=int, default=10**9)
    p.add_argument("--nodes", type=int, default=5000)
    p.add_argument("--shard", type=int, default=0, help="number of this machine; every shard plays different games")
    p.add_argument("--threads", type=int, default=os.cpu_count())
    p.add_argument("--epochs", type=int, default=12)
    p.add_argument("--init", help="continue from this network instead of starting from random weights")
    p.add_argument("--wdl", type=float, default=0.0)
    p.add_argument("--lr", type=float, default=0.001)
    p.add_argument("--hidden", type=int, default=256)
    p.add_argument("--king-buckets", type=int, default=1)
    p.add_argument("--tc", default="5+0.05")
    p.add_argument("--test-nodes", type=int, default=0)
    p.add_argument("--sprt", default="0,5")
    p.add_argument("--games", type=int, default=4000)
    p.add_argument("--spsa-iterations", type=int, default=0, help="tune search parameters after each promotion (proposal only)")
    a = p.parse_args()
    if a.cmd == "status":
        r = load()
        print("champion:", r["champion"])
        for n in r["networks"]:
            b = n.get("benchmark", {})
            print(f"{n['name']:<22} {n['status']:<11} {n.get('train_positions', 0):>10} pos  val {n.get('validation_loss', 0):.5f}  "
                  f"{b.get('elo', 0):+7.1f} +/- {b.get('error95', 0):.1f} vs {b.get('opponent', '-')} ({b.get('games', 0)} games)")
    elif a.cmd == "selfplay":
        selfplay(a, a.generation)
    elif a.cmd == "train":
        train(a, a.name, a.data)
    elif a.cmd == "test":
        test(a, a.name)
    else:
        gen = a.generation if a.generation is not None else len(load()["networks"])
        for g in range(gen, gen + a.generations):
            selfplay(a, g)
            files = [f"{a.data_dir}/gen{k}.osg" for k in range(max(0, g - a.window + 1), g + 1)]
            name = f"gen{g}-h{a.hidden}"
            train(a, name, ",".join(f for f in files if os.path.exists(f)))
            if test(a, name) and a.spsa_iterations:
                must(["make", "-s", "tune", "bin/spsa"])
                must(["bin/spsa", "--iterations", str(a.spsa_iterations), "--state", f"tuning/{name}.json"])
                print("SPSA proposal written; apply it to src/params.h and SPRT it before keeping it.")


main()
