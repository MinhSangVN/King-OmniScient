#!/usr/bin/env python3
"""UCI protocol and tactical smoke tests. usage: test_uci.py path/to/engine"""
import subprocess, sys, time

exe = sys.argv[1] if len(sys.argv) > 1 else "bin/omniscient"
p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
fails = 0


def send(s):
    p.stdin.write(s + "\n")


def until(prefix):
    out = []
    while True:
        line = p.stdout.readline()
        if not line:
            raise SystemExit("engine died, last output:\n" + "\n".join(out[-5:]))
        out.append(line.strip())
        if line.startswith(prefix):
            return out


def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    fails += not cond


def best(cmd, go):
    send(cmd)
    send(go)
    return until("bestmove")


send("uci")
opts = "\n".join(until("uciok"))
for o in ["Hash", "Threads", "MultiPV", "Ponder", "SyzygyPath", "Move Overhead", "Skill Level", "UCI_LimitStrength", "UCI_Elo", "OwnBook"]:
    check(f"option name {o} type" in opts, f"option {o}")
send("isready"); until("readyok")

tests = [
    ("6k1/5ppp/8/8/8/8/8/3R2K1 w - - 0 1", "go depth 6", {"d1d8"}, "back-rank mate"),
    ("r1bqkb1r/pppp1ppp/2n2n2/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR w KQkq - 4 4", "go depth 6", {"h5f7"}, "scholar's mate"),
    ("8/8/8/8/8/5k2/6q1/7K w - - 0 1", "go depth 3", {"(none)"}, "checkmated root"),
    ("7k/5Q2/8/8/8/8/8/K7 b - - 0 1", "go depth 3", {"(none)"}, "stalemated root"),
    ("k7/8/1K6/8/8/8/8/7R w - - 0 1", "go depth 5", {"h1h8"}, "rook mate"),
    ("8/P7/1k6/8/8/8/8/7K w - - 0 1", "go depth 8", {"a7a8q", "a7a8r"}, "promotion"),
    ("r5rk/5p1p/5R2/4B3/8/8/7P/7K w - - 0 1", "go depth 10", {"f6a6"}, "mate in three (Ra6+)"),
]
for fen, go, want, name in tests:
    r = best("position fen " + fen, go)[-1].split()[1]
    check(r in want, f"{name}: {r}")

out = best("position startpos moves e2e4 e7e5", "go movetime 200")
check(any("score cp" in l for l in out), "movetime search reports a score")
t = time.time()
best("position startpos", "go wtime 1000 btime 1000 winc 0 binc 0")
check(time.time() - t < 0.5, "respects a short clock")
t = time.time()
best("position startpos", "go wtime 10 btime 10")
check(time.time() - t < 0.2, "survives 10 ms on the clock")
r = best("position startpos moves g1f3 g8f6 f3g1 f6g8 g1f3 g8f6 f3g1", "go depth 5")
check(r[-1].startswith("bestmove"), "repetition history accepted")
send("setoption name MultiPV value 3")
out = best("position startpos", "go depth 6")
check(any("multipv 3" in l for l in out), "MultiPV 3")
send("setoption name MultiPV value 1")
send("setoption name Threads value 2")
r = best("position startpos", "go movetime 300")
check(len(r[-1].split()[1]) == 4, "two threads")
send("setoption name Threads value 1")
send("position startpos"); send("go infinite"); time.sleep(0.2); send("stop")
check(until("bestmove")[-1].split()[1] != "(none)", "infinite + stop")
send("position startpos moves e2e4"); send("go ponder wtime 2000 btime 2000"); time.sleep(0.3); send("ponderhit")
t = time.time(); until("bestmove")
check(time.time() - t < 1.0, "ponder + ponderhit")
send("setoption name UCI_LimitStrength value true"); send("setoption name UCI_Elo value 1200")
t = time.time(); best("position startpos", "go movetime 1000")
check(time.time() - t < 0.5, "limited strength uses few nodes")
send("setoption name UCI_LimitStrength value false")
send("position fen not/a/fen w - - 0 1"); send("isready"); until("readyok")
check(True, "invalid FEN does not crash")
a = subprocess.run([exe, "bench 8"], capture_output=True, text=True).stdout.split()
b = subprocess.run([exe, "bench 8"], capture_output=True, text=True).stdout.split()
check(a[-4] == b[-4], f"bench is deterministic ({a[-4]} nodes)")
send("quit")
check(p.wait(5) == 0, "clean exit")
print("UCI TESTS FAILED" if fails else "all UCI tests passed")
sys.exit(fails != 0)
