#!/usr/bin/env python3
"""OmniScient GUI server (Python standard library only).

usage: gui/server.py [--engine bin/omniscient] [--port 8000] [--host 0.0.0.0] [--threads 1] [--hash 64]

The browser holds the game; the server is a thin JSON bridge to UCI engine processes:
  POST /api/state  {fen, moves}                     -> legal moves, SAN list, game result
  POST /api/go     {fen, moves, movetime, elo, sid} -> newline-delimited JSON search updates
  POST /api/stop   {sid}
"""
import argparse, collections, json, mimetypes, os, re, subprocess, sys, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.abspath(__file__))
STATIC = os.path.join(ROOT, "static")
MAX_SESSIONS = 4
FEN_RE = re.compile(r"^[1-8pnbrqkPNBRQK/]{15,80} [wb] (-|[KQkq]{1,4}) (-|[a-h][36])( \d{1,3} \d{1,4})?$")
MOVE_RE = re.compile(r"^[a-h][1-8][a-h][1-8][nbrq]?$")
START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"


class Engine:
    def __init__(self, exe, options=()):
        self.p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        self.lock = threading.Lock()
        self.wlock = threading.Lock()
        self.name = "OmniScient"
        self.send("uci")
        for line in self.lines("uciok"):
            if line.startswith("id name "):
                self.name = line[8:]
        for k, v in options:
            self.send(f"setoption name {k} value {v}")

    def send(self, s):
        with self.wlock:
            self.p.stdin.write(s + "\n")
            self.p.stdin.flush()

    def lines(self, until):
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise RuntimeError("engine exited")
            line = line.rstrip()
            yield line
            if line.startswith(until):
                return

    def close(self):
        try:
            self.send("quit")
            self.p.wait(2)
        except Exception:
            self.p.kill()


class Pool:
    """One engine per browser session, least recently used sessions are closed."""

    def __init__(self, exe, options):
        self.exe, self.options = exe, options
        self.items, self.lock = collections.OrderedDict(), threading.Lock()

    def get(self, sid):
        with self.lock:
            if sid not in self.items or self.items[sid].p.poll() is not None:
                self.items[sid] = Engine(self.exe, self.options)
                if len(self.items) > MAX_SESSIONS:
                    self.items.popitem(last=False)[1].close()
            self.items.move_to_end(sid)
            return self.items[sid]

    def peek(self, sid):
        with self.lock:
            return self.items.get(sid)


def position_command(body):
    fen, moves = body.get("fen") or START, body.get("moves") or []
    if not isinstance(fen, str) or not FEN_RE.match(fen) or not isinstance(moves, list) or len(moves) > 1200:
        raise ValueError("invalid position")
    if not all(isinstance(m, str) and MOVE_RE.match(m) for m in moves):
        raise ValueError("invalid move list")
    return "position fen " + fen + (" moves " + " ".join(moves) if moves else "")


def parse_info(line):
    t, out, i = line.split(), {}, 1
    while i < len(t):
        k = t[i]
        if k == "score":
            out["score"] = {"type": t[i + 1], "value": int(t[i + 2])}
            i += 3
        elif k == "wdl":
            out["wdl"] = [int(x) for x in t[i + 1:i + 4]]
            i += 4
        elif k == "pv":
            out["pv"] = t[i + 1:]
            break
        elif i + 1 < len(t):
            try:
                out[k] = int(t[i + 1])
            except ValueError:
                pass
            i += 2
        else:
            break
    return out


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def log_message(self, *a):
        pass

    def reply(self, code, data, ctype="application/json"):
        if not isinstance(data, bytes):
            data = json.dumps(data).encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        path = self.path.split("?")[0].lstrip("/") or "index.html"
        full = os.path.realpath(os.path.join(STATIC, path))
        if not full.startswith(os.path.realpath(STATIC) + os.sep) or not os.path.isfile(full):
            return self.reply(404, {"error": "not found"})
        with open(full, "rb") as f:
            self.reply(200, f.read(), mimetypes.guess_type(full)[0] or "application/octet-stream")

    def do_POST(self):
        try:
            n = int(self.headers.get("Content-Length") or 0)
            if n > 100000:
                raise ValueError("request too large")
            body = json.loads(self.rfile.read(n) or b"{}")
            sid = str(body.get("sid", "default"))[:64]
            if self.path == "/api/state":
                with RULES.lock:
                    RULES.send(position_command(body))
                    RULES.send("state")
                    bad = False
                    for line in RULES.lines("state "):
                        bad |= "invalid fen" in line or "illegal move" in line
                if bad:
                    raise ValueError("illegal position or move")
                state = json.loads(line[6:])
                state["engine"] = RULES.name
                self.reply(200, state)
            elif self.path == "/api/stop":
                e = POOL.peek(sid)
                if e:
                    e.send("stop")
                self.reply(200, {"ok": True})
            elif self.path == "/api/go":
                self.go(body, POOL.get(sid))
            else:
                self.reply(404, {"error": "not found"})
        except ValueError as ex:
            self.reply(400, {"error": str(ex)})
        except (BrokenPipeError, ConnectionResetError):
            pass

    def go(self, body, e):
        cmd = position_command(body)
        movetime = min(max(int(body.get("movetime") or 1000), 50), 120000)
        elo = int(body.get("elo") or 0)
        e.send("stop")  # end a previous search of this session
        with e.lock:
            e.send(f"setoption name UCI_LimitStrength value {'true' if elo else 'false'}")
            if elo:
                e.send(f"setoption name UCI_Elo value {min(max(elo, 1000), 3000)}")
            e.send("setoption name UCI_ShowWDL value true")
            e.send(cmd)
            e.send(f"go movetime {movetime}")
            self.send_response(200)
            self.send_header("Content-Type", "application/x-ndjson")
            self.send_header("Cache-Control", "no-cache, no-transform")
            self.send_header("X-Accel-Buffering", "no")
            self.end_headers()
            gone = False
            for line in e.lines("bestmove"):
                if line.startswith("info") and " pv " in line:
                    msg = parse_info(line)
                    with RULES.lock:
                        RULES.send(cmd)
                        RULES.send("san " + " ".join(msg["pv"][:24]))
                        for s in RULES.lines("san"):
                            pass
                    msg["san"] = s.split()[1:]
                elif line.startswith("bestmove"):
                    msg = {"bestmove": line.split()[1]}
                else:
                    continue
                if not gone:
                    try:
                        self.wfile.write(json.dumps(msg).encode() + b"\n")
                        self.wfile.flush()
                    except OSError:
                        gone = True
                        e.send("stop")


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(ROOT, "..", "bin", "omniscient"))
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument("--port", type=int, default=8000)
    ap.add_argument("--threads", type=int, default=1)
    ap.add_argument("--hash", type=int, default=64)
    a = ap.parse_args()
    if not os.path.exists(a.engine):
        sys.exit(f"engine not found: {a.engine} (run 'make' first)")
    RULES = Engine(a.engine)
    POOL = Pool(a.engine, [("Threads", a.threads), ("Hash", a.hash)])
    print(f"{RULES.name} GUI on http://localhost:{a.port}", flush=True)
    ThreadingHTTPServer((a.host, a.port), Handler).serve_forever()
