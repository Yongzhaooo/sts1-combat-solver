# STS1 Combat Solver: all four characters

> **本 fork 的四职业性能优化** · [项目进度与复现](docs/performance/README.md) · [百倍目标与路线图](docs/performance/roadmap.md) · [回归标准](docs/performance/validation.md)

[简体中文](README.zh-CN.md)

A local combat solver for the Ironclad, the Defect, the Silent and the Watcher in *Slay the Spire 1*. It searches card and potion lines for the whole fight and can run them step by step or fight every combat automatically; the Ironclad can also climb on full autopilot. If you find it useful, please star the repository. QQ group: **232459269**.

![Ironclad dreaming of the Spire front line](assets/ironclad-hospital-meme.jpg)

## Install

[Subscribe on Steam Workshop](https://steamcommunity.com/sharedfiles/filedetails/?id=3814773843) together with ModTheSpire and BaseMod, choose **Play with Mods** and enable BaseMod and the solver. Packages are also on [Releases](https://github.com/Yongzhaooo/sts1-combat-solver/releases). Windows 10/11 x64 and Apple Silicon Macs (macOS 11+); no separate Python is needed. See [Windows installation](WINDOWS_INSTALL.md), [Mac installation](MACOS_INSTALL.md) and [building from source](BUILDING.md).

## Use

![Combat panel](docs/images/panel-en.png)

Pick a mode when a run starts and switch it on the panel at any time: **Standby** waits for you to press Solve and Play; **Combat auto** fights every combat, potions included; **AI autopilot** also makes the outside decisions (Ironclad only). Search effort follows act and room; Settings offer **High speed** (1/20 search) and **Streak** (full search in acts 1-3). Potion swaps follow the [potion policy](POTION_POLICY.zh-CN.md).

| Key | Action |
| --- | --- |
| `F10` | Play or pause this fight, solving it first if needed |
| `Enter` | Confirm a potion-plan number, or resume this fight's automation |
| `F9` / `F8` / `F7` | Stop and return to Standby / fold the panel / save the map and route as a PNG |
| `F6` | Export a diagnostic archive |

To report a problem, press `F6` and send the file in the QQ group or [Issues](https://github.com/Yongzhaooo/sts1-combat-solver/issues). Data stays on your computer and nothing uploads automatically; read [Privacy](PRIVACY.md) before sharing.

## Full autopilot (early, Ironclad only)

A small network scores the outside decisions, reviewed rules choose the route, and the solver fights. It wins 73.1% of 2,442 A20 three-key Heart runs in training. Known weaknesses: it upgrades too rarely, its deckbuilding lacks a plan, and it walks into early elites at full HP.

To let an AI agent play, send this to Claude Code, Codex or a similar agent:

> Read https://github.com/Yongzhaooo/sts1-combat-solver/blob/agent-play/AGENT_PLAY.md, follow it to check and configure my Slay the Spire mods, then climb the Spire with the solver.

## Limits

- Search is finite and does not guarantee optimal play; it still trails top players on lines such as Burning Pact ordering, Snecko Oil and some small loops.
- Mods that change combat rules or RNG, such as `SaveStateMod` and Undo, are not compatible; Settings warns when one is loaded.
- Seeded foresight and Glowing Eye (off by default) show random outcomes normal play does not reveal.

## Contributing

Fixes for divergences, tests and outside-combat autopilot for other characters are welcome: read [Contributing](CONTRIBUTING.md), the [multi-character scope](docs/multi-character.md) (Chinese) and [Architecture](docs/architecture.md). Contact: yongzhao.derek@gmail.com.

## Thanks

Thanks to 七月流火（猫火） for long-term testing and feedback; to [有事问春风](https://github.com/yang6688866) for building and maintaining the Defect engine and the Watcher stance engine; and to @vey-1, @IgnotusJee, @lifuxiaojiedegou and @Maryi79 for fixes and reports.

Thanks to [gamerpuppy/sts_lightspeed](https://github.com/gamerpuppy/sts_lightspeed) for the C++ combat simulator and search, [destire-mio/sts-ironclad-agent](https://github.com/destire-mio/sts-ironclad-agent) for `combat4r` and its Python bindings and to sts-silent-gpu for the Silent reference traces, and [ForgottenArbiter/CommunicationMod](https://github.com/ForgottenArbiter/CommunicationMod) for the communication bridge; versions and licenses are in [Third-party notices](THIRD_PARTY_NOTICES.md). The *Slay the Spire 2* projects [StS2.RandomForeseer](https://github.com/hotwords123/StS2.RandomForeseer) and [CombatSolver](https://github.com/Torch1230/CombatSolver) informed the design; their code is not included here.
