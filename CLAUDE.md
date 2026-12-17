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

## Start every change in a worktree

Several agents work on this repository at the same time. **Before the first edit, create a branch in its own worktree, and do all the work there.** This covers every change: features, fixes, refactors, docs and tooling. Reading and investigating in the main checkout (`gta6master-vodka/`) is fine; editing, building and switching branches there is not.

1. **Create the worktree** from the latest `main`, next to the main checkout. If your session already started in its own worktree, use that one. To continue an open PR, use that branch's worktree (`git worktree list`).

   ```powershell
   git fetch origin
   git worktree add --no-track ../wt-<topic> -b feat/<topic> origin/main
   ```

   Use the `feat/`, `fix/`, `docs/` or `ci/` prefix. Then run every command from `../wt-<topic>`.
2. **Build and test in the worktree.** Each worktree has its own ignored `build/` folder, so its output is enough to test a change: run `build/ci/bin/Release/gta6master.exe` from the worktree. The loader injects the `gta6master.dll` beside it. Never copy builds into the main checkout or another worktree. When you report work that needs checking in the game, give the full path of that `gta6master.exe`.
3. **Commit as you go**, on the branch. Never end a turn with your changes uncommitted; commit unfinished work with a `WIP:` subject. You do not need to ask before committing or pushing your own branch.
4. **Open a PR and merge it yourself** when the change is finished: see "Pull requests" below.
5. **Clean up after the merge**, from the main checkout: `git worktree remove ../wt-<topic>`, then `git branch -D feat/<topic>` and `git push origin --delete feat/<topic>`.

Shared between worktrees, so take care:

- **Other people's work.** Uncommitted changes, branches and worktrees you did not create belong to someone else, including any in the main checkout. Do not commit, stash, revert or delete them. If your task needs them, ask.
- **The stash** is one list for all worktrees. Use a `WIP:` commit instead.
- **The running game and the test host.** A game process can hold only one `gta6master.dll`, so unload one build before injecting another. The smoke tests open real windows; do not run `ctest` in two worktrees at once.
- **User data.** Every build reads and writes the same `HKCU\Software\gta6master` and `%LOCALAPPDATA%\gta6master`.

## Build and test

Run these from the root of your worktree. A new worktree has no `build/` folder, so configure it once; after that only the build commands are needed.

```powershell
# Release build, for trying the change in the game
cmake -S . -B build/ci -A x64 -DBUILD_TESTING=OFF
cmake --build build/ci --config Release

# Test build
cmake -S . -B build/test -A x64 -DBUILD_TESTING=ON
cmake --build build/test --config Release
ctest --test-dir build/test -C Release --output-on-failure
```

If cmake is not on PATH, it is usually `C:\Program Files\CMake\bin\cmake.exe`. CMake picks the newest installed Visual Studio (or Build Tools) by itself.

- `build/ci` is the Release tree. Outputs go to `build/ci/bin/Release/`.
- `build/test` is the separate tree for tests. `BUILD_TESTING` defines `GTA6MASTER_TESTING`, which compiles test-only hooks into the DLL. Never ship a testing DLL.
- Tests: unit tests (`tests/native_context.cpp`, `tests/hotkeys.cpp` (hotkey defaults, None, conflicts), `tests/focus_lock.cpp`, `tests/fitness_features.cpp`, `tests/saved_locations.cpp` (reordering in memory and through a temporary locations file), `tests/game_speed_hook.cpp`, `tests/fault_guard.cpp`, `tests/menu_search.cpp` (headless ImGui: text folding, recent searches, widget indexing and jumps), `tests/updater.cpp`, which is offline and covers tag ordering, release JSON parsing, install, rollback and backup cleanup, and `tests/mods_copy.cpp` (the DLL copy in a fake vodka mods folder)), plus `tests/smoke.ps1` (CLI injects into `tests/host.cpp` and runs `tests/*.lua`), `tests/gui_smoke.ps1` (drives the loader GUI) and `tests/mod_smoke.ps1` (the test host loads the DLL itself, as vodka's mods folder does, with and without a window). There is no game in CI, so game behaviour is only verified by playing.
- **Any change to the menu's look must be validated with `tools/ui-check.ps1`** (no game needed): run it with `-Before` before editing, run it again after, open the PNGs of the changed pages and go through the review list, then `-Check` must report 0 new issues. A green build or passing checks alone do not validate the UI. Workflow, rules and review list: [docs/ui-validation.md](docs/ui-validation.md). **Before designing or reviewing a menu change**, read [docs/ui-design.md](docs/ui-design.md): the principles and settled decisions, which category and control to use, and the review procedure. `tests/ui/preview.cpp` compiles the real `app.cpp` against a fake `native_invoker`; live values come from `tests/ui/shims.hpp`.
- Linux cross-check: `tools/mingw-check.sh [--smoke]` (MinGW-w64 and Wine).
- CI (`.github/workflows/build.yml`) builds Release with VS 2022 and checks the exact ZIP file list. If you add a file to `install()`, update the workflow's `$packageFiles` too.
- Dependencies come from FetchContent (Dear ImGui 1.92.6, MinHook 1.3.4, Lua 5.4.8, all statically linked, static CRT `/MT`).
- Sources are compiled with `/utf-8`. Files use LF line endings and UTF-8.

## Loader to DLL handshake

1. The CLI creates named objects `Local\gta6master.v1.<pid>.state` (a file mapping holding `Session`), `.ready` and `.stop` (`src/ipc.hpp`). Then it injects the DLL.
2. `DllMain` only starts `session_thread`. All work happens outside the loader lock.
3. `run_session` (end of `src/app.cpp`) creates the `Menu`, starts Lua, installs `host_input`, reports `Startup::Ready`, then retries `native_invoker::initialize()` on a background thread (up to 60 tries, 3 s apart, because auto-inject can run before the game image is ready).
4. `Menu::run` is the message loop. It exits when `.stop` is signalled (CLI `detach`) or the game window dies. The thread then restores temporary settings, unhooks, and calls `FreeLibraryAndExitThread`. If unhooking fails, the DLL pins itself.

**Without the loader (vodka's mods folder):** vodka loads every `.dll` in its `mods` folder before the game starts. When none of the three named objects exist, `run_session` hands over to `run_mod_session`: it pins the DLL, creates the event `Local\gta6master.v1.<pid>.mod` (a second copy sees it and stays idle; `loaded_as_mod()` lets the loader and CLI recognise the session and refuse to unload it), then waits without a time limit for a game window that has been stable for 3 s, at least 15 s after loading, and runs the same `run_menu`. vodka also runs `vodka.exe` with no window to prepare shaders, so the process may exit while the DLL is still waiting: global `std::thread` objects must never be destroyed (hold them as `std::thread& x = *new std::thread;`), or the exit becomes a crash.

## DLL architecture

- `native_invoker`: finds the game image (module list, or a memory scan when the runner maps it manually), validates signatures, resolves Native handlers from the PE exception directory, and MinHooks the script update function. `native_invoker::queue(fn)` runs `fn` on the game script thread. **Every Native call must run on that thread.** Use `invoke<Return>(hash, args...)` only from queued callbacks.
- `fault_guard`: wraps game calls so that an access violation becomes a failed call instead of a crash. Destructors do not run on a fault, so put cleanup after the guarded call.
- `game_features` (the largest file): player, vehicle, weapon and progress features. `queue_action(status, fn)` is **single-slot**: only one player action can be pending, and new requests are rejected while busy. `queue_busy()` reports this. `tick()` runs the periodic reapply work.
- `trainer_features`: player and wanted switches ported from the reference trainers (god mode, noclip, never wanted, ignore flags and so on). `available()` only means the Native handlers exist. `enabled()` reports the desired state.
- `vehicle_paint`: paint is a mod item, as in the mod shop. The first paint job walks the mod item catalog (base+`0x0AB83EB8`) for paint candidates, then resolves their colour and slot with Natives a few hundred per tick, and fits the paint closest to the chosen RGB (remove the slot's item, fit the new one, verify after 0.5 s, up to 3 tries). It remembers the last painted vehicle's original items for Restore. `vehicle_spawn` calls `vehicle_spawned()` when a spawn is detected.
- `world_features`: clock, weather, density and area actions. `vehicle_spawn`, `player_progress` (cash, attributes), `saved_locations` (`%LOCALAPPDATA%\gta6master\locations.txt`).
- `focus_lock`: hook for the Focus meter. Its hook belongs to the menu thread, so it is applied from `Menu::run` via `apply_request()`.
- `fitness_features`: Fitness cheats for Strength, Cardio and Focus (Progress tab). Resolves the script VM's GC heaps (`P_YOUNG_SPACE`/`P_OLD_SPACE`) and `script_call` via `.text` byte patterns, MinHooks `GetSkillTuning` (`0x55413AD8FBD994C2`, menu-thread owned via `apply_hook_request()`) for `1x`–`16x` gain multipliers, calls the controller's live `Add*Points` vtable slots for `+1 level`, and maintains decay, hunger, tiredness and cooldown timers for both Lucia and Jason on the script thread.
- `game_speed_hook`: game speeds above 1x. The game caps `SET_TIME_SCALE` at 1, so this patches the entry of the frame timer update (RVA `0x2226040`) to multiply the scale passed to the four game timers. Those calls go through a second trampoline that also raises the game's 1/15 s step limit by the factor; otherwise the speed collapses at low FPS. MinHook cannot relocate that entry (its third instruction is VEX encoded), so it writes its own patch and trampoline with all other threads suspended. `world_features::sync_time_scale_hook()` sets the factor from `Menu::run`; `native_invoker::shutdown` restores the code.
- `host_input`: stops the runner reading keyboard and mouse while the menu has focus.
- `lua_scripts`: Lua 5.4 host. Scripts are in `%LOCALAPPDATA%\gta6master\scripts`. The API is documented in `docs/lua-scripting.md`. `gta6master.trainer` option and action names are defined here and are separate from the favorites ids.
- `logger` (`gta6master_log::write`): async log at `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. Log every meaningful outcome; users send these logs as bug reports.
- `analysis/`: reverse-engineering notes and Native/handler tables for the supported build. Check them before guessing a Native hash or signature.

### The menu (`src/app.cpp`, class `Menu`)

- Categories are drawn by `draw_*_tab()` methods, in this order: Favorites, Player, Vehicle, Weapons, Teleport (was Map), World, Progress (was Attributes), Scripts, Settings (`MenuTab`, `menu_tab_labels`, `searchable_tabs`; Session and Logs no longer exist, their content is in Settings). Each tab function is only a short list of calls, one `draw_<tab>_<section>()` per section (`draw_player_health()`, `draw_vehicle_damage()` and so on), so the page order reads straight off it. Pages follow one order: status and most used first, tuning next, destructive actions in a last section (Player Danger, Vehicle Damage, Weapons Remove) drawn with `ui_style::danger_button`; use it for any new button that kills, explodes, destroys or deletes. Settings holds Hotkeys, Display (speedometer overlay, speed unit), About (runtime status, runner PID, QQ group, log path) and Log (fills the rest of the page; it is skipped while the search index is built, so log lines are not searchable). Navigation is a left sidebar (`draw_sidebar()`, called near the end of `draw()`) with one row per `MenuTab` and nothing else (no sections or sub-items); `current_tab_` holds the open one and `select_tab_` (search jumps, the preview tool) switches it. Its width follows the widest label, clamped to 120-180 px; longer labels get an ellipsis and a tooltip. Each category's page is a child `MenuPages###<tab>`, so each keeps its scroll position, and the page contents share one item width (`PushItemWidth`, 300 px): do not add per-control `SetNextItemWidth` for ordinary sliders. Clicking a category while the search view shows closes the search. The Favorites category is first and only shown when `favorites_` or `vehicle_favorites_` is not empty (`favorites_tab_visible()`). It starts with one spawn button per favorite vehicle (`draw_favorite_vehicles`), then the favorite options, then a Startup section with the autostart checkbox. Nothing persisted stores a `MenuTab` value, so categories can be reordered freely.
- **Layout helpers (pages are built from these; no `Spacing()`, `Dummy()` or literal pixel offsets in page code):** the spacing scale is `ui_style::kSpaceXS/S/M/L/XL` = 4, 8, 12, 16, 24 px (scaled by `dpi_scale_` through `px()`). `section(label)` draws a heading with 24 px above it, 4 px to its line and 12 px to the first item. Order inside a section: readouts, action buttons, on/off options, values, with `group_gap()` (12 px) between groups; a control that belongs to another stays under it. A status line is `readout(fmt, ...)` (consecutive lines 4 px apart, `readouts_end()` closes the block); an explanation under a control is `help(text)` (4 px under it), and an explanation longer than about two lines that is not a warning is `hint(text)`, a dimmed "(?)" with a wrapped tooltip that also shows on keyboard focus. **Adding a button:** `flow_begin()` once, then `if (flow_button(label, enabled, danger)) ...` for each button of the run; they wrap by measured width (it handles `BeginDisabled` itself; `danger` uses `ui_style::danger_button`). A larger set of equal actions (Current vehicle) uses `button_grid({{Text::X, enabled, action}, ...}, max_columns)`: one width, lined up in columns, fewer columns when they do not fit. **Adding an on/off option:** register it as in "Adding a new on/off option", then add `cell(Option::X)` to an `option_grid({...})` (two columns when the widest star+box+label fits half the page, else one); a plain checkbox joins the grid with `check_cell(label, &value, on_change, enabled, tooltip)`, and an empty cell `{}` leaves the second column free so the next cell starts a row. **Adding a value with its own Apply:** call `value_slot()`, draw the slider/combo/input, then `if (value_button(text(Text::ApplyX), enabled)) ...` puts a short "Set" (`Text::ApplyShort`, full label as tooltip) between the control and its label, so buttons and labels line up down the page; the search indexes it under the full label (`menu_search::set_alias`). Without `value_slot()`, pass `false` as the last argument to show the full label after the control (Save, Add, Toggle). One button that applies several sliders uses `flow_button` with the full label directly under them. States the game cannot report (engine, handbrake, doors) use `onoff_pairs({...})`. Rows of a list pane (vehicle browser, saved locations, search results) use `list_row`; nested panes get 8 px window padding. Tables: `ImGuiTableFlags_PadOuterX`, header row as tall as a body row (`CellPadding` is (10, 5) globally).
- Preferences are stored in `HKCU\Software\gta6master`: `Language`, the hotkeys (REG_DWORD virtual-key codes, 0 = None: `MenuHotkeyPrimary`, `MenuHotkeySecondary`, `WaypointHotkey`, `GameSpeedHotkey`, `ClearWantedHotkey`, `BringSecondCharacterHotkey`, `CopyCoordinatesHotkey`, `GoToCoordinatesHotkey`; the list, defaults and conflict rules are `hotkey_specs` in `src/hotkeys.hpp`), `VehicleSpeedUnit`, `VehicleSpeedometerOverlay` (both the Settings tab's Display section), `TeleportDisableWaterAvoidance` and `TeleportDisableStreetFinding` (REG_DWORD 0/1, the Teleport tab switches that skip the waypoint teleport's dry-land and street-level searches in `trainer_features::teleport_tick`), `GameSpeed` (REG_DWORD percent, 10-200, the World tab's game speed slider), `FitnessStrengthMultiplier`, `FitnessCardioMultiplier` and `FitnessFocusMultiplier` (REG_DWORD, one of 1, 2, 4, 8, 16, the Progress tab's Fitness gain multipliers), `Favorites` (REG_SZ, comma-separated option ids), `FavoritesAutostart`, `AutoAttachVodka`, `AutoPauseGame` and `AutoMinimizeLoader` (all set from the loader's Options menu; `AutoMinimizeLoader`, default on, minimizes the loader to the taskbar after a successful injection; the DLL reads `AutoPauseGame` each time the menu opens, sends Esc to the game first, and sends Esc again when the menu closes), `RecentSearches` (REG_MULTI_SZ, the menu search's recent queries, newest first, at most 8), `VehicleFavorites` and `RecentVehicles` (REG_SZ, comma-separated hex model keys for the Vehicle tab's spawn browser; recent is newest first, at most 12), `PaintPrimary` and `PaintSecondary` (REG_DWORD `0xRRGGBB`), `PaintSecondaryEnabled` and `PaintSpawnedVehicles` (the Vehicle tab's Paint section), `AutoUpdateCheck` (loader, default on) and `SkippedUpdate` (REG_SZ, the release tag the user declined; automatic checks skip it, manual checks still offer it).
- **Favorites registry:** `enum class Option` plus `option_specs[]` (built with the `TRAINER_TOGGLE`, `POLICY_TOGGLE` and `RANDOM_WORLD_TOGGLE` macros) list every on/off option that can be a favorite. Each entry has a stable string id (persisted, so never rename it), a label, and `available` / `enabled` / `set` function pointers. A `static_assert` checks that the array order matches the enum.
- **Adding a new on/off option:** add an `Option` value before `Count`, add a matching `option_specs` row in the same position, and draw it with `option_checkbox(Option::X)`. That one call gives you the favorite star, the disabled state and autostart support. Only use a plain `ImGui::Checkbox` for menu settings that are not game options.
- **Global search (`src/menu_search.*`, header box, Ctrl+F):** the DLL is built with `IMGUI_ENABLE_TEST_ENGINE` so ImGui's item hooks report every widget. `rebuild_search_index()` draws every searchable tab once in an off-screen window (not alpha 0: ImGui skips the contents of a transparent window) under `ImGui::LogToBuffer`, which also reports clipped widgets, and records each visible label with its tab and section. New widgets are therefore indexed automatically, but section names come from the `section(label)` helper: use it instead of `ImGui::SeparatorText`. On/off options show as live `option_checkbox` rows in the results (labels are mapped back to `Option` with `option_from_label`); other results jump: the tab is selected, the item's page is scrolled to it (never the root window) and it flashes. Matching folds case, accents and full-width forms, requires every word in any order, and also matches the English label. Arabic is matched in logical order from `i18n::wide`.
- **Hotkeys (`src/hotkeys.*`, Settings tab):** every hotkey is a `hotkey_specs` row (registry name, default key, whether it is required). Only menu key 1 is required; the others can be None. `Menu::run` polls the bound keys and, while the game is in front and the menu is closed, runs `run_hotkey_action`. Adding a hotkey: a `HotkeyAction` value, a `hotkey_specs` row, a `hotkey_labels` entry in `app.cpp` (named "<option name> key") and a `run_hotkey_action` case.
- Autostart (`apply_autostart`, called every loop iteration) waits for `native_invoker::ready()` and a player in the world (`player_health()`), plus 3 s. It switches on one pending favorite per pass, skips passes while `game_features::queue_busy()` is true, retries each option up to 5 times, and gives up 180 s after the player first appears. Favorites listed in `autostart_excluded_options` (currently only game speed) are never queued: they stay in the Favorites tab but are only switched by hand.

## Conventions

- **i18n:** every user-visible string is a `MESSAGE(Key, "English", "简体中文")` line in `src/translations.inc`. It becomes `i18n::Text::Key`. Both the DLL and the loader have a `text(Text::Key)` helper: the DLL's returns UTF-8 for ImGui, and the loader's returns a wide string. Text after `###` is the ImGui ID: keep it identical in both languages and never change it, because it keeps widget state stable. Keep format placeholders consistent. Append new entries at the end.
- **Other languages:** German, French, Spanish, Italian, Brazilian Portuguese, Dutch, Japanese and Arabic live in `src/lang/<tag>.inc` as `TRANSLATION(Key, "text")` lines. Missing keys fall back to English. Generate them from a `Key<TAB>text` TSV with `python tools/translations.py build <tag> <file.tsv>`, list untranslated keys with `missing <tag>`, and validate placeholders with `check` (set `PYTHONIOENCODING=utf-8`). A TSV cannot contain `\n`, so build multi-line messages in code. The `System` preference (default) picks the language from `GetUserDefaultUILanguage`. The DLL loads Japanese and Arabic fonts when present and falls back to English when the script's font is missing; Arabic is shaped and reordered for ImGui in `i18n.cpp`.
- **Auto-update (`src/updater.*`):** the loader queries `https://api.github.com/repos/ferdaber/gta6master-vodka/releases/latest` over WinHTTP, compares the date tag with `updater::current_version`, shows the release notes' "What's new" bullets in the update prompt (`updater::highlights`: bold lead or first sentence, at most 6 lines, English only), downloads `gta6master-vodka-x64.zip` only from this repo's release URL, checks its size and the asset's SHA-256 digest, extracts it with Windows PowerShell 5.1 `[IO.Compression.ZipFile]` (tar.exe cannot read the Chinese file name), unloads every injected game, renames the old files to `*.gta6update-<tick>.old`, moves the new ones in (rolling back on failure), and restarts with `--updated <tag>`. The new loader deletes the `.old` backups. `GTA6MASTER_NO_UPDATE_CHECK=1` disables the startup check (used by `tests/gui_smoke.ps1`).
- **Mods folder copy (`src/mods_copy.*`, loader Options menu):** keeps a real copy of the DLL in vodka's `mods` folder, because vodka's launcher rejects links. It is refreshed when the loader starts, which is also right after an update, so a problem there can never fail an update. Switching a mod off in vodka's launcher renames it to `gta6master.dll.disabled`; the copy is then updated under that name. Never create `gta6master.dll` beside it: that switches the mod back on, and the launcher reports duplicates. Both names present: nothing is changed. Neither: the option turns itself off. Preferences: `ModsCopy` (REG_DWORD 0/1), `ModsCopyFolder` and `ModsCopyOwner` (REG_SZ; the owner is the folder of the loader that keeps the copy, and a loader in any other folder, such as a worktree build, ignores the setting).
- Wrap game work in `native_invoker::queue` or `game_features::queue_action`. Never call Natives from the menu thread.
- Temporary switches must restore what they changed when disabled, when the character or vehicle changes, and on unload (`game_features::shutdown`).
- Report outcomes with `game_features::report_status(Text::...)` (the menu footer) and the log.
- The loader GUI uses plain Win32 and comctl32, with no windowsx.h macros. Use `SendMessageW` with `BM_SETCHECK` and similar messages. Scale every pixel value with `scale()` (per-monitor DPI).
- The icon (`assets/gta6master.ico`, resource id 1 from `src/app_icon.rc`) is generated by `tools/make_trainer_icon.py <source.ico>`, which needs Pillow.
- Keep the README short and user-focused. Put the developer and API detail in `docs/` and here. The root `README.md` is English only; translations live in `docs/README.<tag>.md` (zh-CN, de, fr, es, it, pt-BR, nl, ja, ar) with a language bar at the top of each. When you change the README, update every translation and keep the UI labels identical to `src/lang/<tag>.inc`. They are packaged in the ZIP's `docs/` folder together with the Lua references.

## Pull requests

Agents merge their own PRs. Once you have opened a PR, you do not need the maintainer's approval to merge it: merge it as soon as its checks succeed.

1. Before opening it, run the tests in your worktree (and `tools/ui-check.ps1` for menu changes). CI only builds the code, so passing checks do not show that the tests pass.
2. Push the branch and open the PR against this repository. Always pass `--repo`, because `gh` can otherwise pick the upstream repository:

   ```powershell
   git push -u origin HEAD
   gh pr create --repo ferdaber/gta6master-vodka --base main --title "<title>" --body-file <file>
   ```

   Merging publishes a release to users, so fill in `## What's new`, or put `[skip release]` in the title for docs-only and chore-only PRs.
3. Wait for the checks, then merge. `main` is not protected and GitHub's auto-merge is off, so nothing stops a merge before the checks finish: you have to wait for the result yourself.

   ```powershell
   gh pr checks <number> --repo ferdaber/gta6master-vodka --watch --fail-fast
   gh pr merge <number> --repo ferdaber/gta6master-vodka --squash
   ```

   "Windows x64 Release" must pass; the two release jobs show as skipped on a PR. "No checks reported" means they have not started yet, not that they passed. Use `--merge` instead of `--squash` for upstream syncs.
4. If a check fails, fix it on the branch and wait again. If `main` has moved and the PR conflicts, merge `origin/main` into the branch, rebuild, run the tests, push and wait for the new checks.

Do not merge when a check fails, when the maintainer asked you to hold the PR, or when the PR is not yours. Never push to `main` directly.

## Release workflow

Releases are published automatically by CI (`.github/workflows/build.yml`) on every push/merge to `main` unless `[skip release]` is present in the commit message or the merged PR's title/body (use `[skip release]` for docs-only or chore-only PRs). Fill in the PR body's `## What's new` section (`.github/pull_request_template.md`): top-level bullets, each starting with a short **bold** summary (optionally followed by a parenthesis such as `(World tab)`), because the loader's update prompt shows those bold leads. When the PR merges to `main`, the `version` job (`tools/release-version.ps1`) computes the next date tag (`YYYY-MM-DD`, or `YYYY-MM-DD.N` if today already has a release), the `build` job passes `-DGTA6MASTER_VERSION=<tag>` to CMake (injecting `updater::current_version` at compile time without editing `src/updater.hpp`) and packages `gta6master-vodka-x64.zip`, and the `release` job publishes it with notes from `tools/release-notes.ps1` (the PR's `## What's new`, or the commit subjects since the previous release). To retry a failed release or force a release on a `[skip release]` commit, re-run the workflow on `main` with `workflow_dispatch` (optionally setting `ignore_skip`).

Manual fallback: pass `-DGTA6MASTER_VERSION=<tag>` when configuring `build/ci`, build `build/ci`, `cmake --install build/ci --config Release --prefix build/install`, zip the CI package file list into `build/gta6master-vodka-x64.zip`, and `gh release create <tag> --target <full SHA>` with the same notes format. Make a manual release only when the user asks.
