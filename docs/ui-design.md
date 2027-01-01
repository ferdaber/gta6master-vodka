# Designing and reviewing the menu

How to decide what a menu change should look like, and how to review one. For agents and people working on the in-game menu (`src/app.cpp`).

- **This file:** the principles and their reasons, where things go, how to review.
- [ui-validation.md](ui-validation.md): how to render the menu without the game, and what the automatic checks mean.
- [CLAUDE.md](../CLAUDE.md), "The menu": the layout helpers and how to register an option.
- `design/trainer-ui.fig`, outside this repository in the folder that holds the checkout: the canonical mocks and designs of every screen (its `README.md` beside it). Sketch a change there before building it, and keep its pages matching the menu.

## Who it is for

A player who opened the menu over a running game, wants one thing, and wants to get back. They scan headings, they do not read. Judge every choice by how fast that player finds the control and knows what it did.

## Principles

**Settled decisions** come from the maintainer. Do not reverse them without asking.

1. **Navigation is a left sidebar with top-level categories only.** The old row of tabs did not fit the window. No tree, sections or sub-items in the sidebar.
2. **Little scrolling to reach a section.** Prefer two columns, wrapped button rows and "(?)" tooltips to a longer page. The search (Ctrl+F) is a shortcut, not an excuse for a long page.
3. **Spacing is consistent and generous enough to read.** Headings need clear room below them, and table cells need the same padding left and right.

**Rules that follow from the UX review of the menu:**

4. **Headings tell the truth.** Everything under a heading belongs to it. The search shows the heading as the location of a result, so a misfiled control is wrong in two places. No empty headings, and no heading twice on a page.
5. **Order by use, then by risk.** Status, common actions, switches, tuning values, and destructive actions last.
6. **Rank by looks.** Headings are larger and in the accent colour, explanations are dimmed, destructive buttons are red. If everything looks the same, nothing can be found.
7. **One way to do each thing.** Same gap, control width, button style and wording for the same job on every page. Use the helpers; if none fits, extend a helper instead of placing pixels by hand.
8. **Keep cause and effect together.** A Set button is on the row of its value, an explanation is right under its control, a status is in the section it describes.
9. **Colour has a meaning.** Teal: headings and things that are on. Amber: favorites only. Red: destructive or error. Never rely on colour alone. Control edges need at least 3:1 contrast against the page and text 4.5:1, except dimmed and disabled text.
10. **Plain words.** Say what the player gets, not which Native runs. No internal names.
11. **Every language is the real menu.** Never size anything to the English label. Two columns fall back to one, rows wrap, and rows that belong together change layout together.

## Where a new control goes

Ask what the player is thinking about, not which source file implements it.

| Category | Holds |
| --- | --- |
| Favorites | Only what the player starred, plus its startup switch. Never put a new control here by hand. |
| Player | The character right now: health, wanted level, movement, abilities, companions |
| Vehicle | The current vehicle, and spawning and painting vehicles |
| Weapons | Weapons, ammo and how weapons behave |
| In-Game Cheats | The game's own cheats in one place: its cheat buttons, stackable switches, screen filters and vehicle spawns. An option that also has a home on another page is drawn on both with the same option id. |
| Teleport | Moving to a place |
| World | Everything around the player: time, weather, speed, traffic, nearby area, screen and audio |
| Progress | What the story or the save remembers: ranks, profile, fitness, relationship, cash |
| Scripts | Lua scripts and the tabs they add |
| Settings | The trainer itself: build, hotkeys, display, about, log |

- **Use an existing section** when its heading still describes everything in it afterwards.
- **Add a section** when a group has its own purpose and several controls. Do not name a section after its only control.
- **Add a category** only with the maintainer's agreement. Ten is already a full sidebar.
- **Moving something** that players know is a visible change: mention it in the commit message, and check whether a recent commit put it there on purpose.

## Which control to use

| Need | Use |
| --- | --- |
| A game option that stays on | `option_checkbox` through `option_grid({cell(...)})`, so it can be a favorite |
| A menu preference | A plain checkbox (`check_cell` in a grid) |
| An action | `flow_button`; red (`danger`) when it kills, destroys, removes or deletes |
| Many equal actions in one section | `button_grid`: one width, lined up in columns |
| A state the game does not report | `onoff_pairs`. A checkbox would claim to know the state. |
| A value with its own Set button | `value_slot()`, the control, `value_button()` |
| Several values applied together | The controls, then one `flow_button` with its full label under them |
| A named choice | A combo, never a slider over index numbers |
| An approximate value | A slider with its unit in the format string |
| An exact value or a huge range | An input field |
| A short explanation | `help`: one dimmed line |
| A long explanation | `hint`: "(?)" with a tooltip. Warnings and anything about losing progress stay visible. |

**Why values keep a Set button:** `game_features::queue_action` holds one action at a time and rejects new ones while it is busy. Applying when a slider is released could lose the change without the player noticing. Do not replace Set with apply-on-release unless the action goes through something that keeps the last value. Values that are only stored and reapplied every tick can change live.

## Making a change

1. Say in one sentence what the player can now do or find faster.
2. Choose the category, section, position and control from the tables above.
3. Save the current look (`tools/ui-check.ps1 -Before`), then build the change from the layout helpers.
4. Never change option ids, registry names or the text after `###`. They hold favorites, settings and widget state. Reordering and regrouping is free.
5. Follow the workflow in [ui-validation.md](ui-validation.md), then review your own images with the procedure below.
6. After a large regrouping, compare the labels, options and feature calls before and after. A dropped control does not break the build.

## Reviewing a change

Review the rendered pages, not only the diff. A reviewer who did not write the change sees more.

1. **Render it:** `tools/ui-check.ps1 -Before` on the base, `tools/ui-check.ps1` on the change. Open the images of every changed page at full size. Also look at pages that should not have changed.
2. **Squint first.** Without reading, can you see the sections, what matters most and what is dangerous?
3. **Walk the edges.** Follow the left edge, the right edge and the column of labels down the page. Each break needs a reason.
4. **Check the rhythm.** Compare the same gap in several places: under headings, between groups, between rows, inside tables and lists, around the header and footer.
5. **Measure what looks off.** Read the pixel positions in the PNG (`System.Drawing.Bitmap.GetPixel` in PowerShell is enough) and compare them with the scale of 4, 8, 12, 16 and 24 px. Do not report a distance you only estimated, or only read in code.
6. **Look at other languages and states.** `-Langs de,fr,ja,ar` finds long labels, other fonts and other scripts. `-States live,loading` shows the menu before the game is ready. `-Scales 1.5` shows rounding. Use `-Click` for an open list and `-Search` for the results.
7. **Try three tasks,** one common, one rare and one dangerous. Count the clicks and scrolls for each, and note what could be pressed by mistake.
8. **Go through the review list** in [ui-validation.md](ui-validation.md).

### Reporting

For each finding give the page and image, what is wrong, why it hurts the player, and a concrete fix. Sort by effect:

| Level | Meaning |
| --- | --- |
| High | The player cannot find or use something, is misled, or can trigger something destructive by accident |
| Medium | It works, but costs time or attention, or differs from the rest of the menu |
| Low | Polish |

Say what you saw in an image, what you read in code, and what you could not check. When someone names one spacing problem, treat it as an example: look for the same fault on every page, fix the shared helper, and add a check if one could have caught it.

## Lessons

- **Passing checks did not mean it looked right.** The layout check was clean while headings were cramped, table cells were unevenly padded and Set buttons zigzagged down the page.
- **A new check needs proof.** Break the layout on purpose, see the rule report it, then restore the file.
- **English hid problems.** French showed a full-width apostrophe from the Chinese font, and a pair of rows of which only one wrapped.
- **Pages outside `app.cpp` are easy to miss.** The Scripts page is drawn in `src/lua_scripts.cpp` and kept its old spacing until someone looked at it.

## What images cannot show

Hover and tooltips, wheel scrolling (especially over a list inside a page), keyboard focus, clicking a search result, and how the menu reads over a bright game scene. List what was not tried in the game in the commit message.

## Known gaps

The menu does not follow every rule yet. Do not copy these, and fix them when you work on that part:

- Disabled controls do not say why they are disabled.
- Some sliders still choose by index number (Vital index, Extra ID) or cover a huge range (coordinates, maximum health).
- Some labels still use internal terms ("Ped model key (hex)", `AMMO_PISTOL`).
- Some options sound alike without explaining the difference (the infinite ammo options, No gravity and No entity gravity).
