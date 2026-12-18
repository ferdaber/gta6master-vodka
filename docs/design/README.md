# UI designs and mocks

`trainer-ui.fig` is the canonical place for mocks and designs of the trainer's UI. Open it in OpenPencil. Agents that have the OpenPencil MCP tools edit it with `render` and the other design tools, following "Design-first workflow" below.

- **Put every mock and design here.** New screens, redesigns, layout experiments and review sketches all go in this file, as pages or frames. Do not add mockups anywhere else in the repository (HTML, PNG exports, other design files), and do not leave them only in a chat or PR description.
- **The code decides what ships.** `src/app.cpp`, `src/loader_gui.cpp` and `src/ui_style.hpp` define the real UI, and [ui-design.md](../ui-design.md) holds the rules a design must follow. The preview renders from `tools/ui-check.ps1` show what the code actually draws. When the file and the code disagree, the code is right and the file is out of date.
- **Keep it in step.** When a PR changes how a screen looks, update its page in the same PR so the file keeps matching `main`.
- **Design first.** Any change to the menu's look goes through the file before any code: mock, review, then code. The steps are below.

## Design-first workflow

The design file is edited **in the feature worktree, never in the main checkout**. Its copy at `wt-<topic>/docs/design/trainer-ui.fig` belongs to the branch, is committed on it, and ships in the same PR as the code. The main checkout's copy is only changed by merges into `main`.

1. **Create the worktree first**, as for any change (CLAUDE.md, "Start every change in a worktree"). The design edit is the first commit on the branch.
2. **Get the worktree's copy open in OpenPencil.** The MCP can only open and save files inside its root, which is the main checkout, so `open_document` refuses a worktree path ("forbidden path"). Call `list_documents` and look for a document whose `path` is exactly `<your worktree>\docs\design\trainer-ui.fig`. If there is none, stop and ask the user to open it, giving the full path, for example:

   > Please open `<full path of wt-<topic>>\docs\design\trainer-ui.fig` in OpenPencil (File › Open) and tell me when it is open.

   When they confirm, call `list_documents` again and check the path.
3. **Edit only that document.** Several copies of the file can be open at once, and they all have the name `trainer-ui`. Pass that document's `document_id` (with `page_id` where needed) on every read and edit call. A call without a `document_id` works on whichever document was used last or is active, which may be the main checkout's copy or another agent's. Never edit a copy whose path is not your worktree's.
4. **Draft the design** on the page of the screen it changes, following [ui-design.md](../ui-design.md) and "Matching the real menu" below. Put alternatives side by side as separate frames on that page.
5. **Save and check where it went.** Call `save_document` with the `document_id` and **no `path`**, so it writes back to the file it was opened from. A `path` must be inside the MCP root, which would put it in the main checkout. If the save is refused, ask the user to save it in the app (Ctrl+S). Then run `git -C <your worktree> status` and confirm `docs/design/trainer-ui.fig` shows as modified there, and not in the main checkout.
6. **Commit the design** on the branch (for example `Design: <change>`) and push it.
7. **Show it to the user for review**: name the page and frames, and export a PNG of the frames (`export_image`) to the session's scratch folder to send them, not into the repository. Wait for their approval. Make requested changes on the same document, then save, check and commit again.
8. **Implement the code** only after approval, in the same worktree. Validate it with `tools/ui-check.ps1` ([ui-validation.md](../ui-validation.md)). Where the shipped UI ended up differing from the mock, update the design to match the code before opening the PR.
9. **When finished**, ask the user to close the worktree's copy in OpenPencil before the worktree is removed, or close it with `close_document` once everything is saved and committed.

**Conflicts.** The `.fig` is binary, so git cannot merge two branches that both changed it. Before designing, `git fetch origin` and merge `origin/main` into your branch if `main` changed the file since your branch started. If `main` changes it while your PR is open, merge `origin/main`, resolve the conflict by taking `main`'s copy (`git checkout origin/main -- docs/design/trainer-ui.fig`), redo your design changes on it the same way (the user reopens the file in OpenPencil), and commit the merge.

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
