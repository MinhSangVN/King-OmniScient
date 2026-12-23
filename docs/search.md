# Search

Iterative deepening with aspiration windows around a principal variation search in negamax form.

**Before the move loop:** upcoming-repetition detection, draw and mate-distance bounds, transposition table cutoff,
Syzygy WDL probe, static evaluation with correction history, hindsight depth adjustment, razoring, reverse futility
pruning, null move with verification from depth 14, internal iterative reduction, ProbCut.

**Move order:** TT move; captures by victim value and capture history that pass SEE; killer; countermove; quiet moves by
threat-aware butterfly, continuation (1, 2 and 4 plies back) and pawn-structure history, with bonuses for escaping
threats and giving safe checks; losing captures.

**In the move loop:** late move pruning, futility, history and SEE pruning; singular extension (single, double, triple),
multi-cut and negative extensions; reductions in 1/1024 ply adjusted by node type, TT-PV status, improving, check, history,
correction size, child cutoff count and number of alpha raises; deeper/shallower re-search.

**Quiescence:** stand pat, captures and promotions, futility and SEE filters, all evasions when in check.

**Time:** a soft limit scaled by the share of nodes spent on the best move, by best-move stability and by the score trend; a
hard limit that is never exceeded. `Move Overhead` is subtracted first.

Every constant is in `src/params.h`. A build made with `make tune` exposes each one as a UCI option, and every technique can
be switched off with `DisableFeatures`, which is how `benchmark/ablation.py` measures what each one is worth. Results are in
[benchmarks.md](benchmarks.md).
