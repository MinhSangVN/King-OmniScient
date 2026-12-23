# Openings

- `lines.tsv`: 3,865 named lines imported from lichess-org/chess-openings by `import_eco.py`; `lines.epd` holds the 3,596 distinct end positions.
- `omniscient.osb`: the playing book. `bin/makebook book` searches every edge of the graph of named lines, backs the scores up and turns
  them into sampling weights. Weak moves get no weight, so the book follows OmniScient's own judgement, not popularity.
- `suite.epd`: 2,543 balanced positions for engine matches, selected by `bin/makebook suite`.

The engine does not need the book; it is off by default and off in all benchmarks. Game results can be fed back with
`bin/makebook book --games file.pgn`, which shifts weight towards lines that scored well.
