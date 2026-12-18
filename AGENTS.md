# AGENTS.md

Instructions for AI coding agents (Codex, Copilot, Cursor and others) are kept in [CLAUDE.md](CLAUDE.md). Read it before changing code: it covers the build commands, the architecture, the threading rules for game Natives, i18n, and how to add menu options. The fork's lineage, upstream sync procedure and release pipeline are in [docs/fork-maintenance.md](docs/fork-maintenance.md). Mocks and designs of the UI live only in [docs/design/trainer-ui.fig](docs/design/trainer-ui.fig); see [docs/design/README.md](docs/design/README.md).

**Before your first edit, create a branch in its own worktree and work there, never in the main checkout.** Commit on that branch, test with the worktree's own build output, open a PR, and merge it yourself once its checks succeed. The steps are in CLAUDE.md under "Start every change in a worktree" and "Pull requests".
