# STS1 Combat Solver — All Four Characters

QQ community group: **232459269**. If you find it useful, please star the repository on [GitHub](https://github.com/Yongzhaooo/sts1-combat-solver).

v1.1.0: The Silent and the Watcher are now supported in combat: both characters' full reward pools (71 cards each), starters and class relics, including the Watcher's stances, Mantra, Scry, Retain and Wish. Full autopilot outside combat is still Ironclad only. Fixed Eviscerate's cost after it is played or discarded, Draw Reduction ending early after a Vault extra turn, Warped Tongs upgrading the wrong card alongside Pocketwatch, Gremlin Leader's Encourage block, Vigor on every Thunder Strike hit, Defect Loop triggering before the draw, the cost of a Force Field generated mid-combat, the stop at the opening Gambling Chip pick with Nuclear Battery, and gone monsters' intents disturbing autoplay. Search is faster with the same decisions, and with a revival such as Lizard Tail the progress reads "Revival unverified" until confirmed. Thanks to 有事问春风 for the Watcher stance engine, to destire-mio's sts-silent-gpu for the Silent reference traces, and to @vey-1, @IgnotusJee, @lifuxiaojiedegou and @Maryi79 for fixes and reports.

You build the deck and pick the path; it fights for the Ironclad, the Defect, the Silent and the Watcher: one step, one turn or the whole fight. It uses potions, swaps them after combat, and plans relic counters and kill timing. Search effort follows act and room; Settings offer High speed (1/20 search) and Streak (full search in acts 1-3).

![Combat panel](https://raw.githubusercontent.com/Yongzhaooo/sts1-combat-solver/main/docs/images/panel-en.png)

**Full autopilot (early, Ironclad only):** choose Standby, Combat auto or AI autopilot when a run starts; F9 returns to Standby. AI autopilot wins 73.1% of 2,442 A20 three-key Heart runs in training; treat it as a preview.

**Let an AI agent play:** send this to Claude Code, Codex or a similar agent: "Read https://github.com/Yongzhaooo/sts1-combat-solver/blob/agent-play/AGENT_PLAY.md, follow it to check and configure my Slay the Spire mods, then climb the Spire with the solver."

**Install and keys:** subscribe with ModTheSpire and BaseMod and choose Play with Mods. Windows x64 and Apple Silicon Macs. F10 plays or pauses this fight, F9 stops, F8 collapses, F7 saves the map, F6 exports a diagnostic log (local only).
Finite search does not guarantee optimal play. Mods that change combat or RNG, such as SaveStateMod and Undo, are not compatible. Glowing Eye (off by default) reveals hidden RNG.

Fixes for divergences and tests are welcome: see CONTRIBUTING.md on GitHub or write to yongzhao.derek@gmail.com.
