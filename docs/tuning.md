# SPSA tuning

```
make tune tools
bin/spsa --nodes 8000 --iterations 2000 --params LmrQuietBase,LmrQuietDiv,LmrCut --state tuning/lmr.json
```

Each iteration moves all selected parameters at once by a random sign times their step, plays the two versions against each
other with colours reversed, and follows the result. State is saved, so an interrupted run continues.

The output is a proposal. It becomes a default only after an SPRT of the tuned engine against the current one:

```
bin/match --a "cmd=bin/omniscient-tune name=tuned nodes=10000 option.LmrCut=1820" \
          --b "cmd=bin/omniscient-tune name=base nodes=10000" --openings opening/suite.epd --games 20000 --sprt 0,5
```

Time-management parameters (`Tm*`) only have meaning with a clock: use `--tc`, not `--nodes`.
