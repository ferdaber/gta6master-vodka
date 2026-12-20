# GTAVI Master for vodka

**English** | [简体中文](docs/README.zh-CN.md) | [Deutsch](docs/README.de.md) | [Français](docs/README.fr.md) | [Español](docs/README.es.md) | [Italiano](docs/README.it.md) | [Português (Brasil)](docs/README.pt-BR.md) | [Nederlands](docs/README.nl.md) | [日本語](docs/README.ja.md) | [العربية](docs/README.ar.md)

A single-player GTA VI trainer for Windows x64 that runs with the [vodka](https://github.com/skuza-oss/vodka) (larp) and [VIctory](https://github.com/Marvisak/VIctory) runners. It targets the Scarlett `1.0.2.1` build. This is a fork of [oakboat/gta6master](https://github.com/oakboat/gta6master), adapted for vodka.

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ If the trainer made your game more fun, consider buying me a coffee. It keeps the updates coming. Thank you so much for the support! ❤️</p>

<p align="center">
  <img src="docs/images/menu-favorites.png" alt="Favorites" width="49%">
  <img src="docs/images/menu-vehicle.png" alt="Vehicle" width="49%">
</p>

## Quick start

1. Start `vodka.exe` and load Story Mode.
2. Run `gta6master.exe`. Keep `gta6master.dll` and `gta6master-cli.exe` in the same folder.
3. The trainer injects itself into `vodka.exe` automatically. To pick a window yourself, turn off **Options > Auto-inject into vodka.exe**, select the window, and click **Inject DLL**.
4. In the game, press **Insert** or **Home** to open the menu. Press **Esc** or click **X** to close it.
5. To remove the trainer without closing the game, click **Unload DLL** or just close `gta6master.exe`. Closing the loader unloads the trainer from every game it injected.

Inject into `vodka.exe`, not `vodka-launcher.exe`. While the menu is open, the game stops reading your keyboard and mouse.

## What's new in this fork

- **Search.** Type in the **Search (Ctrl+F)** box at the top of the menu to find any option on any tab. Checkboxes can be switched right in the results; other results open their tab and highlight the control. Click the empty box to see your recent searches.
- **Favorites.** Click the ☆ star next to an option to add it to favorites. A **Favorites** tab appears once you have at least one. Drag a favorite by its handle, or use its arrows, to change the order.
- **Turn on favorites at startup.** In the Favorites tab, check **Turn on favorite options automatically when the trainer starts**. After the game is ready, your favorite options switch on one at a time. They start in the order of the list; switch off a favorite's ▶ button to keep it off at startup.
- **Auto-inject.** The loader injects into `vodka.exe` as soon as it finds it. It waits until the game has been running for about 15 seconds. If you unload the trainer manually, it is not injected again into the same game window.
- **Pause while the menu is open.** Turn on **Options > Pause the game (Esc) before showing the trainer** in the loader. Opening the trainer with its hotkey presses Esc in the game first, and closing the menu presses Esc again to resume. Use it only when the game is not already paused, or the Esc resumes it.
- **Out of the way after injecting.** The loader hides in the notification area (the icons by the clock) once the trainer is injected. Click its icon to bring it back, or right-click it to close the loader. Turn this off with **Options > Minimize the loader after injecting**.
- **Start from vodka's mods folder.** Turn on **Options > Keep a copy in vodka's mods folder** in the loader, and the trainer starts with the game, without `gta6master.exe`. The loader finds a running vodka by itself, or asks for its folder. It updates the copy each time it starts, so open it now and then to get new versions. A trainer you disabled in vodka stays disabled. Turn the option off to remove the copy.
- **Controller.** Hold **RT (R2)** and press **D-pad Left** to open or close the menu. The D-pad moves through the menu, **A (×)** selects, **B (○)** goes back or closes it, **LB / RB (L1 / R1)** switch tabs, and **Y (△)** adds or removes the highlighted item from favorites. On a slider, D-pad Left / Right change the value. Turn the shortcut off in **Settings**.
- **Automatic updates.** The loader checks GitHub for a new release when it starts. If one is available it shows what's new and asks before installing. It checks the download, unloads the trainer, replaces its files and restarts. Turn this off with **Options > Check for updates at startup**, or check by hand with **Options > Check for updates now**. If you decline a version, it is not offered again at startup.
- **More languages.** English, Simplified Chinese, German, French, Spanish, Italian, Brazilian Portuguese, Dutch, Japanese and Arabic.
- **Unload on close.** Closing `gta6master.exe` unloads the trainer from the games it injected.
- **Trainer icon.** The programs use the GTA VI icon with a red "T" badge.
- The menu keys avoid vodka's F5–F10 hotkeys: **Insert**/**Home** open the menu and **End** teleports to the waypoint. You can change them in **Settings**.
- **God mode** checkbox on the Player tab, and **Infinite ammo (all weapons)** on the Weapons tab.

## Features

| Tab | Highlights |
| --- | --- |
| Player | God mode, health and armour, unlimited stamina, wanted level and never wanted, fast run, invisibility, no ragdoll, one-shot kill, teleport gun |
| Vehicle | Spawn from 329 models by category, with favorites and recent, paint (primary and secondary colour), repair and auto-repair, boost, nitro, bulletproof tyres, infinite fuel, doors, lights, extras |
| Weapons | Get and equip weapons, weapon collections, ammo refill and infinite ammo |
| In-Game Cheats | The game's own cheats, combinable: no fall damage, incendiary ammo, explosive shotgun, screen filters, cash, armour, parachute, time and weather, cheat vehicle spawns |
| Teleport | Waypoint teleport and auto-teleport, saved locations, coordinates, undo teleport |
| World | Time and weather control, game speed (0.1x-2x), traffic and pedestrian density, blackout, nearby-area actions |
| Progress | Character ranks, criminal profile and score, relationship (both can be locked), cash and BuckMe bank deposits |
| Scripts | Your own Lua tabs and automations |
| Settings | Language, menu keys and the waypoint key, speedometer overlay and speed unit, the log |

Noclip is not included: in the vodka runner it crashed the game ([#9](https://github.com/dliedke/gta6master-vodka/issues/9)). Use the noclip of the [Kerosene](https://github.com/ACDevkit/Kerosene) mod instead.

The interface is available in English, Simplified Chinese, German, French, Spanish, Italian, Brazilian Portuguese, Dutch, Japanese and Arabic. By default it follows your Windows display language and falls back to English. To pick another one, use **Language** in the loader. Your choice, favorites and settings are saved for your Windows account.

## Lua scripts

Put `.lua` files in `%LOCALAPPDATA%\gta6master\scripts` and click **Reload scripts** on the **Scripts** tab. Scripts can add tabs, switch trainer options, call game Natives and read memory. See the [Lua scripting reference](docs/lua-scripting.md) and the [examples](examples/).

## Command line

```powershell
.\gta6master-cli.exe list
.\gta6master-cli.exe attach <PID>
.\gta6master-cli.exe detach <PID>
```

## Troubleshooting

- Logs are in `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. The **Log** section of the **Settings** tab shows the latest messages.
- If options stay greyed out, the game is still loading. Wait a moment. The trainer keeps retrying for a few minutes after injection.
- Many features have not been fully tested in game. Please report anything that misbehaves.

## Building

You need Visual Studio with the C++ desktop workload and CMake 3.24 or later.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The programs are written to `build\bin\Release`. GitHub Actions also builds a Release ZIP for every push to `main`.

## Credits

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)** by oakboat and contributors is the original trainer. Almost everything here comes from that project. Please star and support it.
- **[vodka](https://github.com/skuza-oss/vodka)** and **[VIctory](https://github.com/Marvisak/VIctory)** are the runners the trainer works with.
- **[Dear ImGui](https://github.com/ocornut/imgui)**, **[MinHook](https://github.com/TsudaKageyu/minhook)** and **[Lua](https://www.lua.org/)** are used under their own licenses, which are included in the release ZIP.

## Tip: the happy ending

GTA VI has a happy ending, **Two Years Later**, where Jason and Lucia survive and stay together with their son. Spoilers for the end of the story below.

<details>
<summary>How to get the <b>Two Years Later</b> ending</summary>

**1. Before the last mission**

| Requirement | Needed | In the trainer |
| --- | --- | --- |
| Relationship | 🔥 Highest level (4/4) | **Progress** tab: set **Relationship points** to 100, click **Set**, then turn on **Lock relationship** |
| Jason's criminal profile | Professional | **Progress** tab, **Jason**: pick **Professional** in **Jason's profile**, then turn on **Lock Jason's profile** |
| Lucia's criminal profile | Professional | **Progress** tab, **Lucia**: pick **Professional** in **Lucia's profile**, then turn on **Lock Lucia's profile** |
| BuckMe family savings | $2,000,000 | **Progress** tab, **Money and perks**: deposit the money, then move it to the family savings in the game |

The money must be in the family savings. Money in the personal accounts does not count.

**2. Choices in the final mission**

1. Shoot Méndez and refuse his deal.
2. On the bridge, choose **Swim for It**.
3. When **Exit** appears, get out of the car with Lucia before the timer runs out.
4. Jason must get out unarmed.

**3. What happens in the happy ending?**

Jason is arrested and Lucia gets away. Two years later she uses the money to buy his freedom, and the two leave together with their son.

If you have already finished the story, you don't necessarily have to start over. After the credits you can still improve the criminal profiles and save up money. The relationship level stays fixed, though, so you may need an earlier save.

</details>
