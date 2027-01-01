# AGENTS.md

Instructions for AI coding agents (Codex, Copilot, Cursor and others) are kept in [CLAUDE.md](CLAUDE.md). Read it before changing code: it covers the build commands, the architecture, the threading rules for game Natives, i18n, and how to add menu options. Mocks and designs of the UI live only in the maintainer's OpenPencil file `design/trainer-ui.fig`, outside this repository in the folder that holds the checkout (`../design/` from the repository root or any worktree); its `README.md` there describes the workflow.

**Before your first edit, create a branch in its own worktree from local `main` and work there, never in the main checkout.** Commit on that branch, test with the worktree's own build (`tools\loader.ps1 use` loads it in the game), and merge it into `main` locally. The steps are in CLAUDE.md under "Start every change in a worktree" and "Finish the change".
