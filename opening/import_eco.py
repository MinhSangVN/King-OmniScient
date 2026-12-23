#!/usr/bin/env python3
"""Convert the CC0 lichess-org/chess-openings TSV files into OmniScient opening lines.

usage: import_eco.py <directory with a.tsv .. e.tsv>
Writes opening/lines.tsv (eco, name, UCI moves) and opening/lines.epd (final positions).
Requires python-chess.
"""
import io, os, sys, glob
import chess, chess.pgn

here = os.path.dirname(os.path.abspath(__file__))
rows, seen = [], set()
for path in sorted(glob.glob(os.path.join(sys.argv[1], "[a-e].tsv"))):
    for line in open(path, encoding="utf-8").read().splitlines()[1:]:
        eco, name, pgn = line.split("\t")[:3]
        game = chess.pgn.read_game(io.StringIO(pgn))
        board = game.end().board()
        moves = " ".join(m.uci() for m in game.mainline_moves())
        rows.append((eco, name, moves, board))
with open(os.path.join(here, "lines.tsv"), "w", encoding="utf-8") as t, open(os.path.join(here, "lines.epd"), "w", encoding="utf-8") as e:
    t.write("eco\tname\tuci\n")
    for eco, name, moves, board in rows:
        t.write(f"{eco}\t{name}\t{moves}\n")
        key = board.epd()
        if key in seen or len(moves.split()) < 4:
            continue
        seen.add(key)
        e.write(f"{board.fen()} ; {eco} {name}\n")
print(f"{len(rows)} lines, {len(seen)} distinct positions")
