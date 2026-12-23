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

The trainer replays the games and drops positions in check, positions whose best move is a capture or promotion, and
scores beyond ±3000. One game in 64 is held out for validation, as whole games.

## Training

`bin/train` is a dependency-free CPU trainer: Adam, cosine schedule, loss
`(sigmoid(out) - ((1-w) * sigmoid(score/400) + w * result))²`. Every run writes a JSON log with parameters, data
statistics and the loss history to `nets/logs/`.

## Generations

```
python3 training/pipeline.py run --generations 3 --minutes 60 --nodes 5000 --test-nodes 10000
python3 training/pipeline.py status
```

Self-play, train, build, SPRT against the champion, then promote or reject. All outcomes, rejected ones too, are recorded
in `nets/registry.json`. The champion is `nets/omniscient.nnue` and is embedded in the binary at build time.
