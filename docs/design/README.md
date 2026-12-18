# UI designs and mocks

`trainer-ui.fig` is the canonical place for mocks and designs of the trainer's UI. Open it in OpenPencil. Agents that have the OpenPencil MCP tools can open it with `open_document` and edit it with `render` and the other design tools.

- **Put every mock and design here.** New screens, redesigns, layout experiments and review sketches all go in this file, as pages or frames. Do not add mockups anywhere else in the repository (HTML, PNG exports, other design files), and do not leave them only in a chat or PR description.
- **The code decides what ships.** `src/app.cpp`, `src/loader_gui.cpp` and `src/ui_style.hpp` define the real UI, and [ui-design.md](../ui-design.md) holds the rules a design must follow. The preview renders from `tools/ui-check.ps1` show what the code actually draws. When the file and the code disagree, the code is right and the file is out of date.
- **Keep it in step.** When a PR changes how a screen looks, update its page in the same PR so the file keeps matching `main`. Draft a new design here before implementing it when the change is more than a small tweak.

## What is in it

| Page | Content |
| --- | --- |
| Components | The building blocks every screen uses: Button (Default, Danger, Disabled, Danger disabled), Option row (star None/Space/Off/On × box Off/On/Disabled), Slider (grab position, optional Set button), Combo, Input, Section heading, Hint "(?)", Sidebar item and Search result. Change a component here and every screen follows. |
| Loader | The Win32 loader window (`gta6master.exe`), plain and with its Options menu open. |
| Speedometer overlay | The overlay shown after the menu closes, with and without a vehicle. |
| Menu · Favorites … Menu · Settings | One page per sidebar category of the in-game menu, in sidebar order. |
| Menu · Search results, Menu · Recent searches | The two search states of the menu. |

Colours are the `Trainer` variable collection (Window, Page, Text, Text dim, Accent, Frame, Button, On, Danger, Favorite and so on). They copy the values in `ui_style.hpp` and the ImGui style in `app.cpp`; change both together.

## Matching the real menu

- **Font:** Segoe UI Regular, 13 px for body text and 14.5 px for section headings. The menu loads its fonts at ImGui size 16 (headings 18), which is about 13 px and 14.5 px in a design tool; these sizes give the same text widths as the preview renders. No bold anywhere: headings stand out by size and the accent colour.
- **Geometry:** window 840 px wide at 100% scale, 16 px padding, sidebar 120 px, page 680 px with 16 px padding, controls 26 px tall, sliders and combos 300 px wide, spacing from the 4/8/12/16/24 scale in `ui_style.hpp`.
- **Reference renders:** `tools/ui-check.ps1` (see [ui-validation.md](../ui-validation.md)) draws every page of the real menu to `build/ui/after`. Compare the file with those images, not with memory. The loader and the overlay are not in the preview tool; check them in the code or in the running program.
- **Sample data** (vehicle names, log lines, process list) is illustrative.
