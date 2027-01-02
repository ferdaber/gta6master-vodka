# GTAVI Master for vodka

A single-player trainer for GTA VI `1.0.2.1` running under the [vodka](https://github.com/skuza-oss/vodka) (larp) runner on Windows x64. It is a personal project, for single-player only, and is not distributed as a download.

## Build

You need Visual Studio (or the Build Tools) with the C++ desktop workload, and CMake 3.24 or later.

```powershell
cmake -S . -B build/ci -A x64 -DBUILD_TESTING=OFF
cmake --build build/ci --config Release
```

## Install

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\loader.ps1 install
```

This copies the loader into vodka's `mods` folder (`-ModsFolder <path>` names it). Then start the game: the loader starts the trainer once the game window is up.

## Open the menu

- **Keyboard:** press **Insert** or **Home**. Press **Esc** or click **X** to close it. You can change the menu keys in **Settings**.
- **Controller:** hold **RT (R2)** and press **D-pad Left** to open or close the menu. The D-pad or either stick moves through it, **LB / RB** change the page, and **B** goes back. Left from a page goes to the sidebar, Right goes back, and Up from the top goes to the search box.

## Load a new build

Build, then run one of these. `use` selects this checkout's build and reloads the running game; `reload` reloads the selected build.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\loader.ps1 use
powershell -NoProfile -ExecutionPolicy Bypass -File tools\loader.ps1 reload
```

## Lua scripts

Put `.lua` files in `%LOCALAPPDATA%\gta6master\scripts` and click **Reload scripts** on the **Scripts** tab. See the [Lua scripting reference](docs/lua-scripting.md) and the [examples](examples/).

## Credits and licenses

- The code started from [oakboat/gta6master](https://github.com/oakboat/gta6master), by way of `dliedke/gta6master-vodka` (now `dliedke/gta6trainer`), at upstream commit `28c77c0`, and has been developed independently since. MIT, see [LICENSE](LICENSE).
- Code ported from [Kerosene](https://github.com/ACDevkit/Kerosene): MIT, see [LICENSE-Kerosene.txt](LICENSE-Kerosene.txt).
- [Lua](https://www.lua.org/): MIT, see [LICENSE-Lua-5.4.txt](LICENSE-Lua-5.4.txt).
- [Dear ImGui](https://github.com/ocornut/imgui) (MIT) and [MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause) are fetched at build time.
