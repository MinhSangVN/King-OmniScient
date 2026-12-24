# NNUE and training pipeline

## Network

`(768 x KING_BUCKETS -> HIDDEN) x 2 -> 1 x 8`, squared clipped ReLU, eight output heads chosen by piece count.

- Inputs: piece colour, type and square from each side's own view, mirrored so that the own king is on files a to d.
- Quantization: int16 accumulators (QA = 255), output weights at QB = 64 kept inside int8 range, output scale 400.
- Updates are lazy and incremental; a refresh cache serves king moves that change the mirroring or bucket.
- Dimensions are compile-time options: `make HIDDEN=384 KING_BUCKETS=4 EVALFILE=my.nnue`.

`tests/test_nnue.cpp` compares the vectorised incremental path with a plain scalar evaluation from scratch.

## Data

`bin/selfplay` plays fixed-node games from four kinds of start: random moves, named opening lines, random endgames and
positions with an unbalanced exchange of material. Games are stored as a start position plus 4 bytes per move
(`training/format.h`). Labels are OmniScient's own search scores and game results. **No third-party network, score or game
is used in training.**

### Speed and node budget

Self-play speed is limited by search, not by input or output. Measured on 1 core / 2 threads (Xeon 2.6 GHz), gen5 network.
"Error" is the RMS difference to a 60,000-node search in win-probability space on 6,000 quiet positions, measured by
`bin/label-quality` with empty tables; the static evaluation has an error of 0.0746.

| Soft limit | Nodes per position | Positions/s | Error | Variance removed against static eval |
|---:|---:|---:|---:|---:|
| 50 | 87 | 45,046 | 0.0964 | -67% |
| 100 | 155 | 26,567 | 0.0958 | -65% |
| 250 | 454 | 8,985 | 0.0757 | -3% |
| 500 | 974 | 4,044 | 0.0664 | 21% |
| 1,000 | 1,854 | 2,087 | 0.0576 | 40% |
| 2,500 | not measured | about 915 | 0.0499 | 55% |

Below about 250 nodes the labels are no better than the network that is being trained, so such data is fast but useless.
The hash size (256 KB to 8 MB), huge pages, table prefetching, PGO and a vectorised move selection gave no speed gain.

Throughput therefore grows with cores and machines. Every thread plays independent games, and `--shard` gives every machine
its own seed and output file:

```
python3 training/pipeline.py selfplay --generation 6 --shard 1 --nodes 1000 --minutes 600     # machine 1
python3 training/pipeline.py selfplay --generation 6 --shard 2 --nodes 1000 --minutes 600     # machine 2
python3 training/pipeline.py train --name gen6 --data data/gen6-s1.osg,data/gen6-s2.osg --init nets/omniscient.nnue
```

The trainer replays the games and drops positions in check, positions whose best move is a capture or promotion, and
scores beyond ±3000. One game in 64 is held out for validation, as whole games.

## Training

`bin/train` is a dependency-free CPU trainer: Adam, cosine schedule, loss
`(sigmoid(out) - ((1-w) * sigmoid(score/400) + w * result))²`. Every run writes a JSON log with parameters, data
statistics and the loss history to `nets/logs/`. `--init net.nnue` continues from a finished network. With more than one king
bucket the inputs are factorised during training (shared base plus a delta per bucket) and merged on export.

## Generations

```
python3 training/pipeline.py run --generations 3 --minutes 60 --nodes 5000 --test-nodes 10000
python3 training/pipeline.py status
```

Self-play, train, build, SPRT against the champion, then promote or reject. All outcomes, rejected ones too, are recorded
in `nets/registry.json`. The champion is `nets/omniscient.nnue` and is embedded in the binary at build time.
