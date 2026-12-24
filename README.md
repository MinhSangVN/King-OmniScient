<p align="center"><img src="assets/omniscient-logo.png" alt="OmniScient" width="560"></p>

# OmniScient

A UCI chess engine written from scratch in C++20, with its own NNUE evaluation trained only on its own self-play games.

- **Own code.** Move generation, search, network, trainer, data generator, tuner and match runner were written for this project.
  The one third-party component is [Fathom](third_party/fathom), which reads Syzygy tablebases.
- **Own network.** No network, score or game from another engine is used in training.
- **Measured, not claimed.** Every network and tuned parameter set had to win a match before it was kept. Rejected experiments are
  documented as well.

## Strength

**The target has not been reached.** The current version (network `gen5-h512`) was measured over 360 games at 8+0.08 against engines with
official CCRL ratings:

| Scale | Estimate | 95% interval |
|---|---|---|
| CCRL Blitz anchors | **3548** | 3518 to 3575 |
| CCRL 40/15 anchors | **3480** | 3451 to 3507 |

| Opponent | + | = | − | Score |
|---|---|---|---|---|
| Patricia 5.0 | 35 | 56 | 29 | 52.5% |
| Patricia 4.0 | 46 | 39 | 35 | 54.6% |
| Stash 37.0 | 66 | 38 | 16 | 70.8% |

These are our own estimates on one small machine, not CCRL ratings. In a five-game showcase, Stockfish 19 won 2 games and 3 were
drawn.


The project target is more than 3650 Elo, which is above the current number one of the CCRL 40/15 list (3649, 18 December 2026). See [docs/benchmarks.md](docs/benchmarks.md) for the method, all results and their limits.

## Build

Linux on x86-64 with g++ 12 or newer and make.

```
make                      # bin/omniscient for this machine, network embedded
make test                 # perft, rules, NNUE and UCI tests (python3)
make tools tune           # self-play, trainer, match runner, SPSA, book builder, tunable engine
scripts/build-release.sh  # static binaries for x86-64-v2, v3, v4 and VNNI plus a launcher
```

Only Linux has been built and tested. The code uses no Linux-only calls in the engine itself, but the match runner and SPSA do.

## Play

Add `bin/omniscient` to any UCI interface, or use the included browser board, which needs only Python 3:

```
python3 gui/server.py --port 8000
```

It shows the board, evaluation bar, depth, nodes, speed, best move, principal variation and an evaluation graph, and offers
analysis, strength levels, FEN input and take-back.

## UCI

`uci`, `isready`, `ucinewgame`, `position`, `go` (`wtime btime winc binc movestogo movetime depth nodes mate infinite ponder searchmoves`),
`stop`, `ponderhit`, `setoption`, `quit`, and the extras `bench`, `d`, `eval`, `go perft N`.

| Option | Default | Purpose |
|---|---|---|
| `Hash` | 16 | Transposition table in MB |
| `Threads` | 1 | Lazy SMP search threads |
| `MultiPV` | 1 | Number of lines |
| `Move Overhead` | 20 | Milliseconds reserved per move |
| `Ponder` | false | Think on the opponent's time |
| `SyzygyPath`, `SyzygyProbeDepth` | empty, 1 | Endgame tablebases |
| `OwnBook`, `BookFile` | false, empty | Use `opening/omniscient.osb` |
| `Skill Level`, `UCI_LimitStrength`, `UCI_Elo` | full strength | Weaker play; `UCI_Elo` is not calibrated |
| `EvalFile` | embedded | Another network of the same dimensions |

## How it works

| Topic | Read |
|---|---|
| Structure, board, threads, CPU levels | [docs/architecture.md](docs/architecture.md) |
| Search and pruning | [docs/search.md](docs/search.md) |
| Network, self-play data, training, generations | [docs/nnue.md](docs/nnue.md) |
| SPSA tuning | [docs/tuning.md](docs/tuning.md) |
| Openings | [docs/openings.md](docs/openings.md) |
| All measurements | [docs/benchmarks.md](docs/benchmarks.md) |
| What was learned from other engines | [docs/research.md](docs/research.md) |

One command runs a whole generation, from self-play to the accept or reject decision:

```
python3 training/pipeline.py run --minutes 120 --nodes 2000 --test-nodes 10000 --hidden 512
```

## Credits

- [Fathom](https://github.com/jdart1/Fathom) (MIT) by Ronald de Man, basil00 and Jon Dart.
- Opening names from [lichess-org/chess-openings](https://github.com/lichess-org/chess-openings) (CC0).
- Ideas studied in Stockfish, Reckless, Triumviratus and Patricia, listed in [docs/research.md](docs/research.md).
- [Stash](https://github.com/mhouppin/stash-bot) versions serve as rated opponents.
- Fonts Libre Caslon Text and Source Sans 3 (SIL OFL). The piece set was drawn for this project.

## Licence

[GPL-3.0](LICENSE). Fathom keeps its MIT licence.
