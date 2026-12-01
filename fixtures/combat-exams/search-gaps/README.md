# Search-gap combat exams

These exams preserve winning lines for open search issues. CI replays each
witness from its turn-1 snapshot. The 8000-simulation warm-stage search stays
manual while it can fall short of the replayed results. It also requires the
starting gold, potions and revival inventory to be preserved.

| Fixture | Issue | Manual search at 8000 simulations |
| --- | --- | --- |
| `heart-f56-deck-thinning.json` | [#160](https://github.com/Yongzhaooo/sts1-combat-solver/issues/160) | The baseline found no win. A win meeting the manual requirements is unverified. |
| `lizard-tail-f41-reptomancer.json` | [#164](https://github.com/Yongzhaooo/sts1-combat-solver/issues/164) | Fails the check because the winning line consumes Lizard Tail. |
| `lizard-tail-f50-awakened-one.json` | [#164](https://github.com/Yongzhaooo/sts1-combat-solver/issues/164) | Passes on the current reconstruction with 26 post-fight HP, Lizard Tail and both potions intact. Kept as a regression case. |
| `lizard-tail-f51-donu-and-deca.json` | [#164](https://github.com/Yongzhaooo/sts1-combat-solver/issues/164) | Fails the check because the winning line consumes Lizard Tail. |

The F56 witness follows the player's recorded win after thinning the deck on
turn 1 and uses Distilled Chaos and Gambler's Brew. The manual `--search` check
requires a win without using potions, with at least 5 combat HP, 17 post-fight
HP and 71 maximum HP. These thresholds come from the witness. Whether a line
meets them under the manual check's rules is unverified. A failure in this
mode alone cannot establish that #160 is still unfixed.

Build the runtime, then run these commands from the repository root.

```sh
python tools/check_combat_exam.py --fixtures fixtures/combat-exams/search-gaps
python tools/check_combat_exam.py --fixtures fixtures/combat-exams/search-gaps --search
```

The search check stops at the first failure. Pass an individual JSON file to
`--fixtures` to run another exam on its own.
