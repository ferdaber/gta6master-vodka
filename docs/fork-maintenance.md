# Fork maintenance

Notes for AI agents and maintainers on how this repository is run: where it comes from, how it stays in sync with upstream, and how builds and releases reach users. These are things the source code alone does not tell you. Code-level guidance (build commands, architecture, conventions) is in [CLAUDE.md](../CLAUDE.md); read that first.

This file is for contributors only. It is not packaged in the release ZIP (the ZIP takes an explicit file list from `install()` in `CMakeLists.txt` and the workflow's `$packageFiles`).

## Lineage

```
oakboat/gta6master            the original trainer
  └─ dliedke/gta6master-vodka   adapted for the vodka (larp) runner, from 2026-12-09
       └─ ferdaber/gta6master-vodka   this repository, a GitHub fork created 2026-12-15
```

- **oakboat/gta6master** is the original trainer for the GTA VI Scarlett `1.0.2.1` build. Almost all of the Native runtime, signatures and features come from it.
- **dliedke/gta6master-vodka** ("upstream" below) adapted it for vodka: menu keys moved off vodka's F5-F10, host input blocking, the loader's runner list, and later favorites, auto-inject, auto-update, eight more languages, global search and the game speed hook. The adaptation is described in the message of commit `8971a5f`. Upstream builds its release ZIPs by hand on the author's machine and bumps `updater::current_version` by hand; it has no release automation.
- **ferdaber/gta6master-vodka** (this repository) is maintained by its owner on top of upstream. It forked at upstream commit `28c77c0` (version `2026-12-14.2`).

The word "fork" is ambiguous in this repository. In `README.md`, its translations, and the earlier commit messages, "this fork" means upstream's changes relative to oakboat. `README.md` is upstream's user-facing text and still describes the project that way; that is intentional, so do not rewrite it to describe this repository unless asked (any README change also has to be made in all nine translations).

Commits up to `28c77c0` are upstream's (author `dliedke`). Later commits are this repository's own.

## What this repository changes from upstream

Keep this list current when you add fork-only changes, because it is the checklist for every upstream sync.

| Area | Files | Fork-only change |
| --- | --- | --- |
| Auto-updater source | `src/updater.cpp` (`latest_release_url`, `download_prefix`), `tests/updater.cpp` | Points at this repository's releases instead of upstream's. |
| Version | `src/updater.hpp` (`current_version`), `CMakeLists.txt` (`GTA6MASTER_VERSION`) | Has its own release history (first fork version `2026-12-15`). CI injects `GTA6MASTER_VERSION` at compile time. See "Version numbers" below. |
| Release automation | `.github/workflows/build.yml` (`version` & `release` jobs), `tools/release-version.ps1`, `tools/release-notes.ps1`, `.github/pull_request_template.md` | CI auto-computes the next date tag and publishes releases on merge to `main` (unless `[skip release]` is present). Upstream only builds and uploads an artifact. |
| Teleport tab (was Map) | `src/app.cpp`, `src/trainer_features.*`, `src/translations.inc`, `src/lang/*.inc` | "Disable water avoidance" and "Disable street-finding" switches for the waypoint teleport (registry `TeleportDisableWaterAvoidance` and `TeleportDisableStreetFinding`). |
| Hotkeys | `src/hotkeys.*`, `tests/hotkeys.cpp`, `src/app.cpp` (`run`, `run_hotkey_action`, `draw_settings_hotkeys`), `src/loader_gui.cpp` (`menu_hotkey_name`), `CMakeLists.txt`, `src/translations.inc`, `src/lang/*.inc` | Hotkey table with a None choice; optional keys for Change game speed, Clear wanted level, Bring the second character here, Copy current target coordinates and Go to coordinates (registry `GameSpeedHotkey`, `ClearWantedHotkey`, `BringSecondCharacterHotkey`, `CopyCoordinatesHotkey`, `GoToCoordinatesHotkey`); Page Up, Page Down and Numpad 0-9 added to the key list. |
| Favorites order and autostart | `src/favorites.hpp`, `tests/favorites.cpp`, `src/app.cpp` (`draw_favorite_options`, `load_favorites`, `move_favorite`, `set_favorite_starts`), `CMakeLists.txt`, `src/translations.inc`, `src/lang/*.inc`, `README.md`, `docs/README.*.md` | Favorite options can be reordered by drag and drop or with Move up / Move down, and each has a startup button that keeps it off at "Turn on favorite options on startup" (registry `FavoritesNoAutostart`). Autostart follows the list order. Replaces the fork's earlier hard-coded exclusion list (`autostart_excluded_options`). |
| Progress tab layout of upstream's criminal profile, relationship and BuckMe | `src/app.cpp` (`draw_progress_criminal`, `draw_progress_relationship`, `relationship_pips`, `draw_progress_cash`), `src/player_progress.hpp` (`relationship_grade_start`, `relationship_grade`), `README.md` and `docs/README.*.md` (Progress row, happy-ending tip) | Upstream draws its criminal profile list, score and locks for both characters on its Attributes tab, the relationship without pips, and BuckMe on its Player tab. Here the criminal profile shows only the character picked at the top of the Progress tab, the relationship keeps the grade pips (cut-offs shared with `player_progress`), and BuckMe sits under Cash in "Money and perks". The README's tab names and button labels follow this layout. Take upstream's `player_progress` logic as is and redo only the drawing. |
| Fitness cheats | `src/fitness_features.*`, `tests/fitness_features.cpp`, `src/native_invoker.*`, `src/game_features.cpp`, `src/app.cpp`, `src/lua_scripts.cpp`, `CMakeLists.txt`, `src/translations.inc`, `src/lang/*.inc`, `docs/lua-scripting*.md` | New Fitness section on the Progress tab (was Attributes): live Strength/Cardio/Focus level and pip readout, `+1 level` buttons calling the game's `Add*Points` methods via `script_call`, per-skill `1x`–`16x` gain multipliers via a `GetSkillTuning` hook (registry `FitnessStrengthMultiplier`, `FitnessCardioMultiplier`, `FitnessFocusMultiplier`), and six favoritable switches (`Disable Strength decay`, `Disable Cardio decay`, `Disable Hunger`, `Disable Tiredness`, `Disable Strength cooldown`, `Disable Cardio cooldown`) plus Lua trainer options and actions. |
| Focus depletion multiplier | `src/game_features.*`, `src/app.cpp` (`draw_player_focus`), `src/lua_scripts.cpp`, `src/translations.inc`, `src/lang/*.inc`, `docs/lua-scripting*.md` | "Focus multiplier" section on the Player tab (0-5x drain multiplier for slots 0 and 1, restored on reset and unload) and the Lua actions `set_focus_depletion` and `reset_focus_depletion`. |
| Better Scooter Bros delivery | `src/scooter_delivery.*`, `src/script_code.*` (moved out of `src/builtin_cheats.*`), `tests/scooter_delivery.cpp`, `src/app.cpp` (`draw_progress_cash`), `src/game_features.cpp`, `src/lua_scripts.cpp`, `CMakeLists.txt`, `src/translations.inc`, `src/lang/*.inc`, `docs/lua-scripting*.md` | Progress tab switch: a Scooter Bros delivery may appear in view of the camera, without the camera pan, and roadside spots and driving lanes compete equally with parking bays. Patches the delivery script in memory; nothing is saved. |
| Saved location order | `src/saved_locations.*`, `tests/saved_locations.cpp`, `src/app.cpp` (`draw_teleport_saved` saved locations list, `move_saved_location`), `CMakeLists.txt`, `src/translations.inc`, `src/lang/*.inc` | Saved locations on the Teleport tab can be reordered by drag and drop or with "Move up" and "Move down". The order is the line order of `locations.txt`; the file format is unchanged. |
| Mods folder copy | `src/mods_copy.*`, `tests/mods_copy.cpp`, `tests/gui_smoke.ps1`, `src/loader_gui.cpp` (`toggle_mods_copy`, `refresh_mods_copy`, `log_notices`), `CMakeLists.txt`, `src/translations.inc`, `src/lang/*.inc`, `README.md`, `docs/README.*.md` | Loader option "Keep a copy in vodka's mods folder": the loader keeps a copy of `gta6master.dll` there and updates it when it starts, also when the mod is disabled in vodka (registry `ModsCopy`, `ModsCopyFolder`, `ModsCopyOwner`). |
| Release tooling | (none; upstream's `tools/release.ps1`, `tools/repo-watcher/` and `docs/repo-watcher.md` are not taken) | Upstream releases by hand with `tools/release.ps1` and runs an unattended Claude watcher that commits, pushes and releases. Here CI publishes every release, so drop those files (and their `CLAUDE.md` text) in every sync merge. |
| Release tooling | (none; upstream's `tools/release.ps1`, `tools/repo-watcher/` and `docs/repo-watcher.md` are not taken) | Upstream releases by hand with `tools/release.ps1` and runs an unattended Claude watcher that commits, pushes and releases. Here CI publishes every release, so those files (and their `CLAUDE.md` text) are removed in every sync merge. |
| Agent docs | `CLAUDE.md`, `AGENTS.md`, this file | Release workflow section, pointers to this file. |

To see the full current difference, fetch upstream (see below) and run `git diff --stat upstream/main main`.

## Syncing with upstream

Upstream ships often (several releases a day at times), and most fixes land there first. Bring them in with a sync PR rather than cherry-picks, so the history keeps upstream's commits.

1. Add the remote once, and fetch it **without tags**:

   ```sh
   git remote add upstream https://github.com/dliedke/gta6master-vodka
   git config remote.upstream.tagOpt --no-tags
   git fetch upstream main
   ```

   Upstream's tags (`2026-12-14.2` and so on) are upstream's release versions. Never push them to this repository: `tools/release-version.ps1` fails when a tag named like the version exists without a release here, and a pushed upstream tag can also block a later fork version with the same name.

2. Merge `upstream/main` into a branch from `main` (a merge commit, not a rebase or squash, so later syncs find the merge base). GitHub's "Sync fork" button does the same merge directly on `main`; prefer a PR so CI builds the result first.

3. Resolve the usual conflicts:
   - `src/updater.cpp` and `tests/updater.cpp`: keep this repository's URLs (`ferdaber/gta6master-vodka`). Take any other upstream change to the updater.
   - `src/updater.hpp`: keep the `GTA6MASTER_VERSION` `#ifdef` block so CI can inject the release tag at compile time. Take upstream's fallback literal or leave ours; it is only used for local/PR builds.
   - `src/translations.inc` and `src/lang/*.inc`: both sides append new keys at the end. Keep both blocks. Run `python tools/translations.py check` afterwards.
   - `.github/workflows/build.yml`: keep the `version` and `release` jobs, their `permissions`, and the `-DGTA6MASTER_VERSION` configure step. If upstream added files to `$packageFiles`, take them.
   - `CLAUDE.md`: take upstream's code guidance and keep the fork's release section and pointers.
   - `src/app.cpp` hotkeys: upstream still has fixed menu and waypoint keys (`menu_hotkey_primary_` and so on); this repository uses the `hotkeys` table. Port upstream input changes into `Menu::run` and `draw_settings_hotkeys()` (as was done for the controller combo, `Controller` and `ControllerShortcut`), and keep the sectioned Settings page.
   - `tools/release.ps1`, `tools/repo-watcher/`, `docs/repo-watcher.md`: remove them again with `git rm` if upstream changed them.
   - `src/app.cpp` hotkeys: upstream still has fixed menu and waypoint keys (`menu_hotkey_primary_` and so on); this repository uses the `hotkeys` table. Port upstream input changes into `Menu::run` and `draw_settings_hotkeys()` (as done for the controller combo, `Controller` and `ControllerShortcut`), and keep the sectioned Settings page.
   - `tools/release.ps1`, `tools/repo-watcher/`, `docs/repo-watcher.md`: remove them again (`git rm`) if upstream changed them.

4. Build and run the tests (see CLAUDE.md), then open the PR. Merging to `main` will automatically compute the next date tag and publish a release with `## What's new` (or the commit subjects since the previous release). If the sync is non-functional and should not ship, add `[skip release]` to the PR title or body.

## Version numbers

Tags are dates, `YYYY-MM-DD` or `YYYY-MM-DD.N` for later releases on the same day. The loader parses that exact format (`updater` tag ordering, covered by `tests/updater.cpp`), so a fork suffix such as `2026-12-15-ferdaber` is not possible.

The versions of this repository and of upstream are independent: each loader only compares against releases of the repository it was built to check. On every release build on `main`, `tools/release-version.ps1` automatically computes the next tag from the UTC date and the repository's latest release:

- Uses today's UTC date (`YYYY-MM-DD`) if no release exists for today yet.
- If a release already exists for today (or if the latest release has a future date due to timezone differences), increments `.N`.

A user who installed upstream's ZIP keeps updating from upstream, and a user who installed this repository's ZIP keeps updating from here. Switching is a manual download of the other repository's ZIP once.

## Releases and CI

The mechanics are in CLAUDE.md under "Release workflow". The following is not visible from the code:

- **GitHub Actions had to be enabled by hand.** GitHub disables workflows on a new fork until the owner turns them on in the repository's Actions tab. If a push or PR shows no "Windows build" run, check that first.
- **One workflow, three jobs.** `version` runs on `main` for push and `workflow_dispatch` events, checks for `[skip release]` (in the commit message or merged PR title/body), and computes the next `YYYY-MM-DD[.N]` tag. `build` runs on every PR to `main`, on every push to `main` and on `workflow_dispatch` (passing `-DGTA6MASTER_VERSION=<tag>` to CMake when publishing). `release` runs only when `version` sets `publish=true`, after `build`, and downloads the ZIP artifact that `build` produced. PR runs are cancelled when a newer commit arrives; runs on `main` are never cancelled, because they may be publishing.
- **Releases are made by `github-actions[bot]`** with the workflow's `GITHUB_TOKEN` (`contents: write`). No personal token or secret is involved, and releases made this way do not start other workflows.
- **CI builds with Visual Studio 2022** on `windows-2022`, while local builds use whichever Visual Studio CMake finds. A change that only compiles with the local toolset fails CI.
- **PowerShell exit codes.** The Actions `pwsh` shell fails a step when the script's last `$LASTEXITCODE` is non-zero, even if the script handled the error. The release scripts call `gh api` and expect some lookups to answer 404, so they must end with `exit 0`. The first release run failed for exactly this reason.
- **Retrying a release.** Fix the cause, then re-run the workflow on `main` (Actions tab, "Run workflow"). Nothing is published twice: if the commit is already the latest release, `publish` is `false`. To force a release on a commit whose PR/message had `[skip release]`, run `workflow_dispatch` with `ignore_skip` enabled.
- **Binaries are not code-signed.** Windows SmartScreen and some antivirus products may warn about the ZIP's executables. Code signing has been considered but not set up.

## Repository settings

- `main` is the default branch and is not protected. Changes go through PRs so that CI builds them; agents work on their own branch in their own worktree, never push to `main` directly, and merge their own PRs once the checks succeed, without waiting for approval (see "Start every change in a worktree" and "Pull requests" in CLAUDE.md).
- Merge commits, squash and rebase merges are all allowed. Use a merge commit for upstream syncs (see above); use either merge or squash for this repository's own PRs.
- Issues are turned off. Bug reports come in as the trainer's log files (`%LOCALAPPDATA%\gta6master\logs`).

## How changes are planned

Feature work and fixes start from a plan (and a design mock when there is UI) that the maintainer approves before any code changes. Implement what the approved plan says; if the code shows the plan is wrong, report back instead of quietly changing course. There is no game in CI, so the maintainer verifies game behaviour by playing after a change is merged and released.
