# Flora Regrowth Enhanced

Trees, bushes and plants you've cleared slowly grow back, so the world doesn't stay a wasteland after you've chainsawed it. Anything close to your buildings stays cleared, so your factory never gets overgrown.

## How it works

1. **Every 30 seconds** by default (adjustable from 15 seconds to 5 minutes), the mod checks the area **within 300 m of each player** for flora you've cut down.
2. Each cleared spot gets a **regrowth timer** (set by the slider, in in-game hours). Spots are skipped until their timer runs out.
3. Before a spot regrows, the mod checks the **distance to your buildings**. If any building is closer than your buffer distance, the spot stays cleared.
4. Up to **300 plants regrow per check** by default (adjustable from 1 to 5,000), closest to you first, so the areas you're looking at fill in before distant ones. Nothing regrows within 15 m of a player, so a tree never pops up on top of you.
5. Regrown flora **appears right away**, with no reload needed, and is **saved with your game**.

### What counts as a building?

Everything you can build: foundations, walls, ramps, beams, machines, conveyors, pipes, railways, power poles and so on. The distance is measured **horizontally** from the edge of the building. A spot directly under a conveyor or above a foundation counts as "near a building" and stays cleared.

### What about flora I cut before installing the mod?

Everything that was already cleared starts its timer **when you first load the save with the mod**. With the default 24 in-game hours, old clearings start coming back one in-game day after you install it. If you set the timer to 0, they start coming back right away.

### What about areas far from me?

Areas more than 300 m from every player are left alone until someone goes near them, which keeps each check very cheap. Each check takes about 2 ms, even on a save with over a million cleared plants and 55,000 buildings.

## Settings (Mods menu)

Open **Mods** in the main menu or the pause menu and pick **Flora Regrowth Enhanced**.

| Setting | Range | Default | What it does |
|---|---|---|---|
| **Enabled** | on / off | on | Pauses regrowth without uninstalling the mod. Anything you clear while it's off starts its timer when you turn it back on. |
| **Distance from buildings** | 0 – 50 m | 6 m (~20 ft) | Flora never regrows closer than this to any building. |
| **Regrowth time** | 0 – 168 in-game hours | 24 h | How long a cleared spot waits before it can regrow. All the way left = immediately; all the way right = 7 in-game days. |
| **Regrowths per check** | 1 – 5,000 | 300 | The most plants that can regrow in one check. Higher numbers fill in big clearings faster. Very high numbers can cause a short stutter each time a large batch appears. |
| **Seconds between checks** | 15 – 300 s | 30 s | How often the mod checks for plants that are ready to regrow. Shorter = regrowth keeps up with you better; longer = fewer checks. |

- One in-game day is one full day/night cycle.
- Timers count **play time only**: they don't advance while the game is closed.
- Changes apply at the next check, with no restart needed.

## Good to know

- **Regrown flora can look slightly different at first.** Freshly regrown plants appear in exactly the right spot, but their rotation and size are estimated. After you reload the save, they look exactly like the originals.
- **Planning to build somewhere you've cleared?** The clearing can grow back before you build. Raise the distance, set a longer regrowth time, or untick Enabled while you plan.
- **Dismantling** a building lets the flora that used to be there grow back once the timer allows it.
- **Uninstalling** is safe: flora that already regrew stays, and nothing else in your save changes.
- **Back up your save** before trying any new mod, this one included.

## Multiplayer and servers

- The regrowth logic runs on the **host**.
- Works in multiplayer and on **Windows dedicated servers**. Other players see flora grow back without rejoining. Linux servers aren't supported yet.

## Changelog

- **1.2.0:** Multiplayer and Windows dedicated servers. The host now sends regrown plants to every player, so nobody has to rejoin to see them. Regrown plants are also added to the game's plant lists more carefully.
- **1.1.1:** The settings are now a list instead of one wide row that ran off the screen.
- **1.1.0:** New "Regrowths per check" slider (1 – 5,000, default 300) and "Seconds between checks" slider (15 – 300 s, default 30). Regrown plants are now added to the world in batches, which makes large batches much cheaper.
- **1.0.0:** First release.

Found a bug or have an idea? Open an issue on this repository.

## Building from source

1. Set up the Satisfactory modding environment as described in the [SML modding docs](https://docs.ficsit.app/satisfactory-modding/latest/Development/BeginnersGuide/index.html). This includes the starter project, Unreal Engine CSS, and Wwise.
2. Clone this repository into the starter project's `Mods` folder as `Mods/FloraRegrowthEnhanced`.
3. Open `FactoryGame.uproject`, then package the mod with Alpakit.

The C++ code is in `Source/FloraRegrowthEnhanced`. The mod uses SML native hooks, so it only works in the packaged game, not in the editor. `Config/AccessTransformers.ini` gives the mod read and write access to the game's foliage removal data.

## License

[MIT](LICENSE)
