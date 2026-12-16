# Validating the menu without the game

`gta6master_ui_preview` draws the real menu (`src/app.cpp`) with a fake game behind it, saves every page as a PNG, and checks the layout. It needs no game, no injection and no GPU, and it never touches your own favorites, hotkeys, scripts or saved locations. It covers the in-game ImGui menu, not the Win32 loader window.

This file is about checking a change. What a good change looks like, where controls belong and how to review someone else's change are in [ui-design.md](ui-design.md).

## Workflow for every menu change

1. **Before editing**, save the current look: `tools/ui-check.ps1 -Before`
2. Make the change.
3. **Render and compare**: `tools/ui-check.ps1` (add `-Pages player` to limit it). Each page prints `same`, `new` or `N% changed`. A page you did not mean to change should say `same`.
4. **Look at the images** of every changed page and go through the review list below. Passing checks do not mean it looks good.
5. **Run the gate**: `tools/ui-check.ps1 -Check`. It must report 0 new issues.
6. Fix and repeat from 3. Show the before/after image of each changed page when reporting the work.

## Images

They are in `build/ui/after` (and `build/ui/before`); `index.html` shows them all.

| File | Content |
| --- | --- |
| `player-en.png` | The page as it opens, at its real size |
| `player-en.part1.png`, ... | The whole page, cut into readable slices |
| `player-en.issues1.png`, ... | The same slices with the issues outlined in red |
| `player-en.before-after1.png`, ... | Old on the left, new on the right |

Options: `-Langs en,de,fr` or `-Langs all`, `-Scales 1,1.5,2`, `-States live,loading` (`loading` is the menu before the game is ready), `-Click "Category"` (clicks the control with that label first, to see an open list), `-Search "paint"` (text for the search page). Pages are the ten categories (`favorites`, `player`, `vehicle`, `weapons`, `ingamecheats`, `teleport`, `world`, `progress`, `scripts`, `settings`) plus `search` and `recent`; `teleport` and `progress` were `map` and `attributes`, and Session and Logs now live on `settings`.

## What the checks find

Issues fail `-Check` and the `ui_layout_has_no_new_issues` test, unless they are listed in `tests/ui/known_issues.txt`:

| Rule | Meaning |
| --- | --- |
| `clipped` | Cut off at the right edge, often only in a longer language |
| `label-cut-off`, `combo-text-cut-off`, `table-header-cut-off` | The text does not fit its control or column |
| `overlap` | Two items are drawn on top of each other |
| `duplicate-id` | Two controls share an ImGui id, so one does not react |
| `text-off-centre` | Text beside a control is not on its centre line; call `ImGui::AlignTextToFramePadding()` first |
| `raw-id` | A `##` or `###` widget id is visible as text |
| `empty-section`, `repeated-section` | A header with nothing under it, or used twice on a page |
| `footer-scrolls` | The status footer is too small for its text |
| `heading-gap` | A section heading is not 24 px below the item above it, or its first item is not 12 px below the heading's line (4 px under the text). Items in a table count from the table's top edge. Tolerance 2 px scaled |
| `cell-padding` | Content in a table cell is closer than 6 px to the table's outer left or right edge (use `ImGuiTableFlags_PadOuterX`; `CellPadding` is (10, 5) globally) |
| `left-edge` | The first item of a row on a page is neither on the content edge nor one frame in (where a plain checkbox lines up with the boxes of option rows): a stray indent |

Notes are printed but never fail: `mixed-widths`, `long-page`, `tab-off-screen` and the controls that are greyed out.

Fix new issues instead of accepting them. `-Check -Accept` rewrites the known list; use it only to drop fixed entries or when the user agrees to an exception.

## Review list

The checks cannot judge these. Answer each one from the images:

- Is the most used control near the top, and is everything under the header it belongs to?
- Do destructive buttons (kill, explode, destroy, delete) use the danger style and sit in the last section of their page?
- Do related controls share a row or sit together, instead of one button per line down the page?
- Do sliders, inputs and combos line up and share one width?
- Is each "set value" slider clearly tied to its Apply button?
- Are labels short, in plain words, without internal names such as `AMMO_PISTOL` or `SET_ENTITY_INVINCIBLE`?
- Is help text short, dimmed, and next to what it explains?
- Can you tell on from off, and enabled from disabled, at a glance?
- Does the new part look like the rest of the menu (spacing, colours, button style)?
- Does every gap come from the spacing scale (4, 8, 12, 16, 24 px in `ui_style.hpp`) and the layout helpers of `Menu` (`section`, `group_gap`, `help`, `readout`, `flow_button`, `option_grid`, `value_slot` with `value_button`), with no `Spacing()`, `Dummy()` or pixel offsets in page code?
- Is a long help text a dimmed "(?)" with a tooltip (`hint`), while short hints, warnings and anything about losing progress stay visible?

## Adding features

A new option normally appears by itself. If it is greyed out in the `live` state, its `available()` reads game memory instead of only Native handlers: add that function to `tests/ui/shims.hpp`. Do the same for a new live value such as health or speed. The preview checks layout, not behaviour: queued game actions are dropped.

Images depend on the Windows fonts and version, so compare them only on one machine. They are not committed.
