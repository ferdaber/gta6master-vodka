# CLAUDE.md

Guidance for AI coding agents working in this repository. Read this before changing code.

## What this is

gta6master-vodka is a GTA VI single-player trainer for Windows x64. It is ferdaber's fork of dliedke/gta6master-vodka, which adapted oakboat/gta6master for the vodka (larp) runner. How this repository relates to upstream, how to sync it, and how releases reach users are described in [docs/fork-maintenance.md](docs/fork-maintenance.md); read it before touching the updater, the version, the workflow or an upstream merge. It targets only the Scarlett `1.0.2.1` game image, which the runner maps into its own process (`vodka.exe`, `larp.exe` or `victory.exe`).

There are three binaries:

| Binary | Source | Role |
| --- | --- | --- |
| `gta6master.exe` | `src/loader_gui.cpp` | Win32 loader GUI. Lists runner windows, auto-injects into vodka.exe, and shells out to the CLI for inject and unload. On close it unloads the DLL from every PID it injected (`injected_pids`). Also runs the auto-updater (`src/updater.cpp`). |
| `gta6master-cli.exe` | `src/loader.cpp` | Does the real work. `list`, `attach [PID]`, `detach PID`. Injects with `CreateRemoteThread(LoadLibraryW)`. |
| `gta6master.dll` | `src/app.cpp` plus most of `src/` | Injected module. Draws an ImGui/D3D11 menu in its own popup window owned by the game window, and runs game Natives on the script thread. |

## Build and test

cmake is not on PATH. Run it through vcvars from PowerShell:

```powershell
cmd /c '"C:\Program Files\Microsoft Visual Studio\18\Enterprise\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul && cmake --build build/ci --config Release 2>&1'
```

- `build/ci` is the Release tree used for releases. It is configured with `-DBUILD_TESTING=OFF` and the "Visual Studio 18 2026" generator. Outputs go to `build/ci/bin/Release/`.
- For tests, configure a separate tree with `-DBUILD_TESTING=ON` (for example `build/test`) and run `ctest --test-dir build/test -C Release --output-on-failure`. `BUILD_TESTING` defines `GTA6MASTER_TESTING`, which compiles test-only hooks into the DLL. Never ship a testing DLL.
- Tests: unit tests (`tests/native_context.cpp`, `tests/hotkeys.cpp` (hotkey defaults, None, conflicts), `tests/focus_lock.cpp`, `tests/game_speed_hook.cpp`, `tests/fault_guard.cpp`, `tests/menu_search.cpp` (headless ImGui: text folding, recent searches, widget indexing and jumps), `tests/updater.cpp`, which is offline and covers tag ordering, release JSON parsing, install, rollback and backup cleanup), plus `tests/smoke.ps1` (CLI injects into `tests/host.cpp` and runs `tests/*.lua`) and `tests/gui_smoke.ps1` (drives the loader GUI). There is no game in CI, so game behaviour is only verified by playing.
- Linux cross-check: `tools/mingw-check.sh [--smoke]` (MinGW-w64 and Wine).
- CI (`.github/workflows/build.yml`) builds Release with VS 2022 and checks the exact ZIP file list. If you add a file to `install()`, update the workflow's `$packageFiles` too.
- Dependencies come from FetchContent (Dear ImGui 1.92.6, MinHook 1.3.4, Lua 5.4.8, all statically linked, static CRT `/MT`).
- Sources are compiled with `/utf-8`. Files use LF line endings and UTF-8.

## Loader to DLL handshake

1. The CLI creates named objects `Local\gta6master.v1.<pid>.state` (a file mapping holding `Session`), `.ready` and `.stop` (`src/ipc.hpp`). Then it injects the DLL.
2. `DllMain` only starts `session_thread`. All work happens outside the loader lock.
3. `run_session` (end of `src/app.cpp`) creates the `Menu`, starts Lua, installs `host_input`, reports `Startup::Ready`, then retries `native_invoker::initialize()` on a background thread (up to 60 tries, 3 s apart, because auto-inject can run before the game image is ready).
4. `Menu::run` is the message loop. It exits when `.stop` is signalled (CLI `detach`) or the game window dies. The thread then restores temporary settings, unhooks, and calls `FreeLibraryAndExitThread`. If unhooking fails, the DLL pins itself.

## DLL architecture

- `native_invoker`: finds the game image (module list, or a memory scan when the runner maps it manually), validates signatures, resolves Native handlers from the PE exception directory, and MinHooks the script update function. `native_invoker::queue(fn)` runs `fn` on the game script thread. **Every Native call must run on that thread.** Use `invoke<Return>(hash, args...)` only from queued callbacks.
- `fault_guard`: wraps game calls so that an access violation becomes a failed call instead of a crash. Destructors do not run on a fault, so put cleanup after the guarded call.
- `game_features` (the largest file): player, vehicle, weapon and progress features. `queue_action(status, fn)` is **single-slot**: only one player action can be pending, and new requests are rejected while busy. `queue_busy()` reports this. `tick()` runs the periodic reapply work.
- `trainer_features`: player and wanted switches ported from the reference trainers (god mode, noclip, never wanted, ignore flags and so on). `available()` only means the Native handlers exist. `enabled()` reports the desired state.
- `world_features`: clock, weather, density and area actions. `vehicle_spawn`, `player_progress` (cash, attributes), `saved_locations` (`%LOCALAPPDATA%\gta6master\locations.txt`).
- `focus_lock`: hook for the Focus meter. Its hook belongs to the menu thread, so it is applied from `Menu::run` via `apply_request()`.
- `game_speed_hook`: game speeds above 1x. The game caps `SET_TIME_SCALE` at 1, so this patches the entry of the frame timer update (RVA `0x2226040`) to multiply the scale passed to the four game timers. Those calls go through a second trampoline that also raises the game's 1/15 s step limit by the factor; otherwise the speed collapses at low FPS. MinHook cannot relocate that entry (its third instruction is VEX encoded), so it writes its own patch and trampoline with all other threads suspended. `world_features::sync_time_scale_hook()` sets the factor from `Menu::run`; `native_invoker::shutdown` restores the code.
- `host_input`: stops the runner reading keyboard and mouse while the menu has focus.
- `lua_scripts`: Lua 5.4 host. Scripts are in `%LOCALAPPDATA%\gta6master\scripts`. The API is documented in `docs/lua-scripting.md`. `gta6master.trainer` option and action names are defined here and are separate from the favorites ids.
- `logger` (`gta6master_log::write`): async log at `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. Log every meaningful outcome; users send these logs as bug reports.
- `analysis/`: reverse-engineering notes and Native/handler tables for the supported build. Check them before guessing a Native hash or signature.

### The menu (`src/app.cpp`, class `Menu`)

- Tabs are drawn by `draw_*_tab()` methods. The tab bar is near the end of `draw()`. The Favorites tab is first and only shown when `favorites_` is not empty.
- Preferences are stored in `HKCU\Software\gta6master`: `Language`, the hotkeys (REG_DWORD virtual-key codes, 0 = None: `MenuHotkeyPrimary`, `MenuHotkeySecondary`, `WaypointHotkey`, `GameSpeedHotkey`, `ClearWantedHotkey`, `BringSecondCharacterHotkey`; the list, defaults and conflict rules are `hotkey_specs` in `src/hotkeys.hpp`), `VehicleSpeedUnit`, `VehicleSpeedometerOverlay`, `TeleportDisableWaterAvoidance` and `TeleportDisableStreetFinding` (REG_DWORD 0/1, the Map tab switches that skip the waypoint teleport's dry-land and street-level searches in `trainer_features::teleport_tick`), `GameSpeed` (REG_DWORD percent, 10-200, the World tab's game speed slider), `Favorites` (REG_SZ, comma-separated option ids), `FavoritesAutostart`, `AutoAttachVodka` and `AutoPauseGame` (both set from the loader's Options menu; the DLL reads `AutoPauseGame` each time the menu opens, sends Esc to the game first, and sends Esc again when the menu closes), `RecentSearches` (REG_MULTI_SZ, the menu search's recent queries, newest first, at most 8), `AutoUpdateCheck` (loader, default on) and `SkippedUpdate` (REG_SZ, the release tag the user declined; automatic checks skip it, manual checks still offer it).
- **Favorites registry:** `enum class Option` plus `option_specs[]` (built with the `TRAINER_TOGGLE`, `POLICY_TOGGLE` and `RANDOM_WORLD_TOGGLE` macros) list every on/off option that can be a favorite. Each entry has a stable string id (persisted, so never rename it), a label, and `available` / `enabled` / `set` function pointers. A `static_assert` checks that the array order matches the enum.
- **Adding a new on/off option:** add an `Option` value before `Count`, add a matching `option_specs` row in the same position, and draw it with `option_checkbox(Option::X)`. That one call gives you the favorite star, the disabled state and autostart support. Only use a plain `ImGui::Checkbox` for menu settings that are not game options.
- **Global search (`src/menu_search.*`, header box, Ctrl+F):** the DLL is built with `IMGUI_ENABLE_TEST_ENGINE` so ImGui's item hooks report every widget. `rebuild_search_index()` draws every searchable tab once in an off-screen window (not alpha 0: ImGui skips the contents of a transparent window) under `ImGui::LogToBuffer`, which also reports clipped widgets, and records each visible label with its tab and section. New widgets are therefore indexed automatically, but section names come from the `section(label)` helper: use it instead of `ImGui::SeparatorText`. On/off options show as live `option_checkbox` rows in the results (labels are mapped back to `Option` with `option_from_label`); other results jump: the tab is selected, the item's page is scrolled to it (never the root window) and it flashes. Matching folds case, accents and full-width forms, requires every word in any order, and also matches the English label. Arabic is matched in logical order from `i18n::wide`.
- **Hotkeys (`src/hotkeys.*`, Settings tab):** every hotkey is a `hotkey_specs` row (registry name, default key, whether it is required). Only menu key 1 is required; the others can be None. `Menu::run` polls the bound keys and, while the game is in front and the menu is closed, runs `run_hotkey_action`. Adding a hotkey: a `HotkeyAction` value, a `hotkey_specs` row, a `hotkey_labels` entry in `app.cpp` (named "<option name> key") and a `run_hotkey_action` case.
- Autostart (`apply_autostart`, called every loop iteration) waits for `native_invoker::ready()` plus 3 s. It switches on one pending favorite per pass, skips passes while `game_features::queue_busy()` is true, retries each option up to 5 times, and gives up 180 s after the game is ready. Favorites listed in `autostart_excluded_options` (currently only game speed) are never queued: they stay in the Favorites tab but are only switched by hand.

## Conventions

- **i18n:** every user-visible string is a `MESSAGE(Key, "English", "简体中文")` line in `src/translations.inc`. It becomes `i18n::Text::Key`. Both the DLL and the loader have a `text(Text::Key)` helper: the DLL's returns UTF-8 for ImGui, and the loader's returns a wide string. Text after `###` is the ImGui ID: keep it identical in both languages and never change it, because it keeps widget state stable. Keep format placeholders consistent. Append new entries at the end.
- **Other languages:** German, French, Spanish, Italian, Brazilian Portuguese, Dutch, Japanese and Arabic live in `src/lang/<tag>.inc` as `TRANSLATION(Key, "text")` lines. Missing keys fall back to English. Generate them from a `Key<TAB>text` TSV with `python tools/translations.py build <tag> <file.tsv>`, list untranslated keys with `missing <tag>`, and validate placeholders with `check` (set `PYTHONIOENCODING=utf-8`). A TSV cannot contain `\n`, so build multi-line messages in code. The `System` preference (default) picks the language from `GetUserDefaultUILanguage`. The DLL loads Japanese and Arabic fonts when present and falls back to English when the script's font is missing; Arabic is shaped and reordered for ImGui in `i18n.cpp`.
- **Auto-update (`src/updater.*`):** the loader queries `https://api.github.com/repos/ferdaber/gta6master-vodka/releases/latest` over WinHTTP, compares the date tag with `updater::current_version`, shows the release notes' "What's new" bullets in the update prompt (`updater::highlights`: bold lead or first sentence, at most 6 lines, English only), downloads `gta6master-vodka-x64.zip` only from this repo's release URL, checks its size and the asset's SHA-256 digest, extracts it with Windows PowerShell 5.1 `[IO.Compression.ZipFile]` (tar.exe cannot read the Chinese file name), unloads every injected game, renames the old files to `*.gta6update-<tick>.old`, moves the new ones in (rolling back on failure), and restarts with `--updated <tag>`. The new loader deletes the `.old` backups. `GTA6MASTER_NO_UPDATE_CHECK=1` disables the startup check (used by `tests/gui_smoke.ps1`).
- Wrap game work in `native_invoker::queue` or `game_features::queue_action`. Never call Natives from the menu thread.
- Temporary switches must restore what they changed when disabled, when the character or vehicle changes, and on unload (`game_features::shutdown`).
- Report outcomes with `game_features::report_status(Text::...)` (the menu footer) and the log.
- The loader GUI uses plain Win32 and comctl32, with no windowsx.h macros. Use `SendMessageW` with `BM_SETCHECK` and similar messages. Scale every pixel value with `scale()` (per-monitor DPI).
- The icon (`assets/gta6master.ico`, resource id 1 from `src/app_icon.rc`) is generated by `tools/make_trainer_icon.py <source.ico>`, which needs Pillow.
- Keep the README short and user-focused. Put the developer and API detail in `docs/` and here. The root `README.md` is English only; translations live in `docs/README.<tag>.md` (zh-CN, de, fr, es, it, pt-BR, nl, ja, ar) with a language bar at the top of each. When you change the README, update every translation and keep the UI labels identical to `src/lang/<tag>.inc`. They are packaged in the ZIP's `docs/` folder together with the Lua references.

## Release workflow

Releases are published by CI (`.github/workflows/build.yml`, job `release`). To release, bump `updater::current_version` in `src/updater.hpp` in a PR and fill in the PR body's `## What's new` section (`.github/pull_request_template.md`): top-level bullets, each starting with a short **bold** summary (optionally followed by a parenthesis such as `(World tab)`), because the loader's update prompt shows those bold leads. When the PR merges to `main`, the build job packages `gta6master-vodka-x64.zip`, and the release job (`tools/release-version.ps1`) publishes it as a release tagged with that version, with notes from `tools/release-notes.ps1` (the PR's `## What's new`, or the commit subjects since the previous release). Merges that leave the version alone find the release already there and publish nothing. The job fails if the version is not in the updater's format or not newer than the latest release. Tags are dates (`2026-12-09`, with `.2` for a second release the same day); if an upstream sync brings a version that already has a release here, bump the counter in the sync PR. To retry a failed release, re-run the workflow on `main` with `workflow_dispatch`.

Manual fallback: set the version, build `build/ci`, `cmake --install build/ci --config Release --prefix build/install`, zip the CI package file list into `build/gta6master-vodka-x64.zip`, and `gh release create <tag> --target <full SHA>` with the same notes format. Only commit, push or release when the user asks.
