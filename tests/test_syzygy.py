#!/usr/bin/env python3
"""Compare OmniScient's root Syzygy probing with python-chess. usage: test_syzygy.py engine tb_dir [positions]"""
import random, sys
import chess, chess.engine, chess.syzygy

engine, tb, n = sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 300
rnd = random.Random(1)
t = chess.syzygy.open_tablebase(tb)
e = chess.engine.SimpleEngine.popen_uci(engine)
e.configure({"SyzygyPath": tb})
bad = done = 0
while done < n:
    b = chess.Board(None)
    sq = rnd.sample(range(64), 4)
    b.set_piece_at(sq[0], chess.Piece(chess.KING, True))
    b.set_piece_at(sq[1], chess.Piece(chess.KING, False))
    for s in sq[2:]:
        b.set_piece_at(s, chess.Piece(rnd.choice([1, 2, 3, 4, 5]), rnd.random() < 0.5))
    b.turn = rnd.random() < 0.5
    if not b.is_valid() or b.is_game_over():
        continue
    done += 1
    want = t.probe_wdl(b)
    r = e.play(b, chess.engine.Limit(nodes=2000), info=chess.engine.INFO_ALL, game=object())
    b.push(r.move)
    got = 2 if b.is_checkmate() else 0 if b.is_stalemate() or b.is_insufficient_material() else -t.probe_wdl(b)
    cp = r.info["score"].pov(not b.turn).score(mate_score=100000)
    sign = (cp > 1000) - (cp < -1000)
    expect = (want == 2) - (want == -2)
    if (got > 0) - (got < 0) != (want > 0) - (want < 0) or (abs(want) == 2 and sign != expect):
        bad += 1
        b.pop()
        print("FAIL", b.fen(), "wdl", want, "after", r.move, got, "score", cp)
e.quit()
print(f"{done} positions, {bad} failures")
sys.exit(bad > 0)
