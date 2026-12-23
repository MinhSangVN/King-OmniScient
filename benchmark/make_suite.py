#!/usr/bin/env python3
"""Mine tactical and positional test suites from OmniScient self-play games.

usage: make_suite.py --pgn games.pgn --reference path/to/stockfish [--tactical 600] [--positional 300]

Candidates are positions whose best move clearly beats the second best. The reference engine is
used only to verify the solution (same best move, same kind of gap); it is never used for
training. Every tactical position is labelled with the motifs of its solution.
Requires python-chess.
"""
import argparse, collections, os, random, sys
import chess, chess.engine, chess.pgn
from concurrent.futures import ThreadPoolExecutor

VAL = {chess.PAWN: 1, chess.KNIGHT: 3, chess.BISHOP: 3, chess.ROOK: 5, chess.QUEEN: 9, chess.KING: 100}
HERE = os.path.dirname(os.path.abspath(__file__))


def motifs(b, m, score):
    out, us, them = [], b.turn, not b.turn
    piece, victim = b.piece_type_at(m.from_square), b.piece_type_at(m.to_square)
    n = b.copy()
    n.push(m)
    if score.is_mate() and score.mate() > 0:
        out.append("mating_attack")
    gain = VAL.get(victim, 0) if victim else 0
    if n.is_attacked_by(them, m.to_square) and VAL[piece] > gain + 1 and piece != chess.KING:
        out.append("sacrifice")
        if piece == chess.ROOK and victim in (chess.KNIGHT, chess.BISHOP):
            out.append("exchange_sacrifice")
    p = n.piece_type_at(m.to_square)
    hit = [s for s in n.attacks(m.to_square) if n.color_at(s) == them and (VAL[n.piece_type_at(s)] > VAL[p] or not n.is_attacked_by(them, s))]
    if len(hit) >= 2:
        out.append("fork")
    if n.is_check() and any(s != m.to_square for s in n.checkers()):
        out.append("discovered_attack")
    if p in (chess.BISHOP, chess.ROOK, chess.QUEEN):
        for s in chess.SquareSet(chess.BB_ALL):
            if n.color_at(s) == them and n.piece_type_at(s) != chess.PAWN and n.is_pinned(them, s) and not b.is_pinned(them, s):
                out.append("pin")
                break
        for s in n.attacks(m.to_square):
            if n.color_at(s) == them and VAL[n.piece_type_at(s)] >= 5:
                ray = n.copy(stack=False)
                ray.remove_piece_at(s)
                if any(n.color_at(t) == them and VAL[n.piece_type_at(t)] < VAL[n.piece_type_at(s)] and t not in n.attacks(m.to_square) for t in ray.attacks(m.to_square)):
                    out.append("skewer")
                    break
    if piece == chess.PAWN and not victim and not m.promotion:
        out.append("pawn_break")
    if m.promotion:
        out.append("promotion")
    k = b.king(them)
    if chess.square_distance(m.to_square, k) <= 2 and "mating_attack" not in out:
        out.append("king_attack")
    return out or ["quiet_tactic"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pgn", required=True)
    ap.add_argument("--reference", required=True)
    ap.add_argument("--tactical", type=int, default=600)
    ap.add_argument("--positional", type=int, default=300)
    ap.add_argument("--nodes", type=int, default=400000)
    ap.add_argument("--threads", type=int, default=2)
    a = ap.parse_args()
    rnd = random.Random(5)
    cand, seen = [], set()
    with open(a.pgn) as f:
        while g := chess.pgn.read_game(f):
            b = g.board()
            for mv in g.mainline_moves():
                b.push(mv)
                if b.ply() > 14 and rnd.random() < 0.25 and len(b.piece_map()) > 6 and not b.is_game_over() and b.legal_moves.count() > 5:
                    if b.epd() not in seen:
                        seen.add(b.epd())
                        cand.append(b.copy(stack=1))
    rnd.shuffle(cand)
    print(len(cand), "candidates", flush=True)
    tac, pos = [], []

    def work(chunk):
        e = chess.engine.SimpleEngine.popen_uci(a.reference)
        e.configure({"Hash": 32})
        for b in chunk:
            if len(tac) >= a.tactical and len(pos) >= a.positional:
                break
            quick = e.analyse(b, chess.engine.Limit(nodes=20000), multipv=2)
            if len(quick) < 2 or quick[0]["score"].relative.score(mate_score=3000) - quick[1]["score"].relative.score(mate_score=3000) < 35:
                continue
            i = e.analyse(b, chess.engine.Limit(nodes=a.nodes), multipv=2)
            s1, s2 = (x["score"].relative for x in i[:2])
            v1, v2, m = s1.score(mate_score=3000), s2.score(mate_score=3000), i[0]["pv"][0]
            obvious = b.is_capture(m) and VAL.get(b.piece_type_at(m.to_square), 1) >= VAL[b.piece_type_at(m.from_square)]
            if obvious or b.is_check():
                continue
            if v1 - v2 >= 150 and v1 >= 80 and v2 <= 400 and len(tac) < a.tactical:
                tac.append(f'{b.epd()} bm {b.san(m)}; c0 "{",".join(motifs(b, m, s1))}";')
            elif 40 <= v1 - v2 < 130 and abs(v1) < 200 and not b.is_capture(m) and not b.gives_check(m) and i[0]["pv"][0] == quick[0]["pv"][0] and len(pos) < a.positional:
                pos.append(f'{b.epd()} bm {b.san(m)}; c0 "positional";')
        e.quit()

    with ThreadPoolExecutor(a.threads) as ex:
        list(ex.map(work, [cand[i::a.threads] for i in range(a.threads)]))
    for name, rows in (("tactical", tac), ("positional", pos)):
        open(os.path.join(HERE, name + ".epd"), "w").write("\n".join(sorted(rows)) + "\n")
        c = collections.Counter(x for r in rows for x in r.split('"')[1].split(","))
        print(name, len(rows), dict(c))


main()
