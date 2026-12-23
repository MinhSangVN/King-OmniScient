# Architecture

```
src/        rules, search, classical evaluation, UCI            nnue/       network inference (AVX-512/AVX2/scalar)
training/   trainer, data format, generation pipeline           selfplay/   data generator
tuning/     SPSA                                                benchmark/  match runner, SPRT, suites, scaling, ablation
opening/    book format, book builder, named lines, test suite  gui/        browser interface
tests/      perft, rules, NNUE and UCI tests                    third_party/fathom  Syzygy probing (MIT)
```

## Board

`Position` is a copy-make value type: 8 bitboards, a mailbox, incremental Zobrist keys (full, pawn, minor, non-pawn per
colour) and precomputed pins, checkers and threat maps. The generator produces strictly legal moves, so the search never
has to test and undo. Sliding attacks use PEXT when BMI2 is available and magic multiplication otherwise.

## Evaluation

The network when one is loaded, a tapered hand-written evaluation otherwise. Both are followed by material scaling,
correction history and damping towards zero as the fifty-move counter grows. See [nnue.md](nnue.md).

## Threads

Lazy SMP: all workers search the same root and share only the transposition table. Each has its own history, correction
tables and accumulator stack. The final move is chosen by a vote weighted by depth and score.

## Instruction sets

| `ARCH` | Needs |
|---|---|
| `x86-64-v2` | SSE4.2, POPCNT |
| `x86-64-v3` | AVX2, BMI2 |
| `x86-64-v4` | AVX-512 F/BW/VL/DQ |
| `x86-64-vnni512` | AVX-512 with VNNI |
| `native` (default) | whatever the build machine has |

There is one binary per level; `scripts/build-release.sh` builds them all and writes a launcher that selects the best
one from the CPU flags. All levels produce the same `bench` node count, which the script checks.
