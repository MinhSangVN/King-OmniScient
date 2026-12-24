## Method

- **Machine:** Intel Xeon @ 2.60 GHz (virtual machine, 1 core / 2 hardware threads), 3.8 GB RAM, Linux 6.1, g++ 12.2, AVX-512 VNNI build.
  The speed of the host varies by about ±10% between runs.
- **Openings:** `opening/suite.epd`, 2,543 positions from named lines that OmniScient itself scores within ±80 centipawns. Every
  opening is played twice with colours reversed. No book and no tablebases during tests.
- **Settings:** 1 thread and 16 MB hash per engine, 2 games at a time, unless stated otherwise.
- **Internal tests** use a fixed node count, which is insensitive to load on the machine. Such gains shrink at longer
  thinking times, so **the internal numbers cannot be added up into a rating.**
- **Error bars** are 95% intervals from the pentanomial distribution of game pairs; SPRT uses α = β = 0.05.
- **Rating:** maximum-likelihood fit against released versions of Stash with known CCRL ratings (`benchmark/rating.py`). The interval
  covers only the sampling error of our games. It excludes the error of the anchor ratings, the difference between our very fast
  time control and CCRL's, and the use of a single engine family as anchor. It is an estimate, not a CCRL rating.
