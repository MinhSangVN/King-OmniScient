# Research notes

What was read before and during development, and what it means for OmniScient. Sources were studied for ideas; no engine
code was copied. All Elo numbers here come from the cited projects, not from OmniScient.

## Where the top is (December 2026)

CCRL 40/15, list dated 18 December 2026 (4 CPU where noted, i7-4770K-equivalent hardware):

| Engine | Elo |
|---|---|
| Stockfish 18 4CPU | 3649 ± 12 |
| Triumviratus 8.0 | 3646 |
| Reckless 0.9.0 | 3644 |
| PlentyChess 7.0.0, pawnocchio 2.0.1 | 3641 |
| Obsidian 16.0 | 3635 |
| Alexandria 9.0.0, Stormphrax 8.0.0 | 3634 |

**The project target of more than 3650 Elo is therefore not "a strong engine": it is first place on that list.**
Triumviratus reports training one of its networks on about 472 *billion* positions. That is the scale that
separates the entries above from the engines around 3300 to 3500 with near-identical search code.

## What gives strength

| Technique | Assessment | In OmniScient |
|---|---|---|
| NNUE evaluation | Largest single factor; depends on data volume and label quality more than on layer tricks | Yes, own network and trainer |
| Late move reductions, PVS | Essential; the gain is in the adjustment terms | Yes, fractional (1/1024 ply) |
| History family (butterfly, capture, continuation, pawn) | Essential for ordering, and through it for LMR | Yes |
| Null move, reverse futility, futility, SEE and late move pruning | Essential, cheap | Yes |
| Singular extensions with multi-cut and negative extensions | Large at longer time controls, small at short ones | Yes |
| Correction history | A more recent consistent gain; used by every top engine read | Yes, pawn, non-pawn, minor, continuation |
| ProbCut, razoring, hindsight reductions | Small gains each | Yes, measured by ablation |
| Finny tables (accumulator refresh cache) | Speed gain when king moves force refreshes | Yes |
| Threat inputs, layer stacks, multi-layer heads | Real gain with tens of billions of positions; not trainable with this data volume | No |
| Material-routed input experts (Triumviratus) | +10.3 ± 4.3 reported, at a very large data volume | No |
| Killer and countermove slots | Mostly subsumed by continuation history in current engines | Kept as options, see the ablation |
| General check extension | Known to be weak in modern engines; restricted here to low-depth PV nodes | See the ablation |
| Hand-written contempt or "aggression" terms | Changes style, costs strength (Patricia gets its style mainly from data selection) | No |

## Engines read

| Engine | Licence | Notes taken |
|---|---|---|
| Stockfish 19 (`sf_19`, 5 September 2026) | GPL-3.0 | Search structure, correction history scaling, `opponentWorsening`, time management |
| Triumviratus 8.1 / 9.0 | GPL-3.0 | Own measurements: 8.1 scored +0.3 ± 3.3 against Stockfish 19 at 60+0.6. `NOVELTIES.md` separates measured gains from ideas |
| Reckless 0.9 | AGPL-3.0 | Fractional LMR, node-based time management, cutoff counts |
| Patricia | MIT | Aggression through data filtering |
| Stash | GPL-3.0 | Not studied for ideas; its rated versions are the Elo anchors of our benchmark |

## Conclusions that shaped the design

1. A small, fast network is the right choice when data is measured in millions, not billions. Bigger layers only overfit.
2. The search is worth writing in full from the start: it does not depend on data volume.
3. All labels come from OmniScient self-play, so every generation of the network also improves the next data set.
4. Every claim needs a match. Validation loss is recorded and never decides.
