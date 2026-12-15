# Versionary

[![CI](https://github.com/Spuk1/versionary-qt/actions/workflows/ci.yml/badge.svg)](https://github.com/Spuk1/versionary-qt/actions/workflows/ci.yml)
[![Latest release](https://img.shields.io/github/v/release/Spuk1/versionary-qt)](https://github.com/Spuk1/versionary-qt/releases)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)
[![Support on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/L3L71NX36P)

A fast, native Git GUI client built with C++ and Qt 6. Free and
open-source (GPL-3.0-or-later), with no Chromium runtime: fast startup,
low memory use, and a native look and feel on Linux, Windows, and macOS.

## Download

Get the latest build for your platform from the
[Releases page](https://github.com/Spuk1/versionary-qt/releases):

| Platform | File | How to run |
|----------|------|------------|
| Linux | `Versionary-<ver>-Linux-x86_64.AppImage` | `chmod +x *.AppImage && ./Versionary-*.AppImage` (Qt bundled, no install needed) |
| Windows | `Versionary-<ver>-Windows-x86_64.zip` | Unzip and run `bin/Versionary.exe` (Qt DLLs included) |
| macOS (Apple Silicon) | `Versionary-<ver>-macOS-arm64.dmg` | Open the DMG, drag to Applications. First launch: right-click → Open (unsigned build) |

Requires `git` on PATH.

## Features

- Multi-repository tabs with drag-reorder, rename, close, and workspaces
- Fetch / pull / push (with set-upstream prompt), clone with account,
  protocol selection, and repository search
- Branches: create, checkout, rename (local + remote), delete, merge,
  fast-forward, ahead/behind, pull-request links (GitHub/Bitbucket)
- Worktrees: create linked checkouts of the same repository as extra repo tabs,
  merge a branch back into the main repo, and remove them with a dirty-worktree
  guard; tab-bar status shows ahead/behind, dirty, detached, and locked state
- Staging: stage/unstage/discard per file or all, partial line-level
  stage/discard/unstage via clickable diff margin, commit, delete
  untracked files from disk (to the system trash)
- History: paginated searchable log, commit details, per-file diffs,
  tags, detached-HEAD checkout, blame, file history
- Stash: push with file checklist, apply/pop/drop/rename, stash viewer
- Submodules: list, reset to recorded commit, auto sync on fetch/pull/clone
- OAuth login for GitHub, Bitbucket, and GitLab (works out of the box in
  official builds), global + per-repo SSH keys, ssh-agent detection
- Git identity management, system/light/dark themes, onboarding wizard,
  quick-open (`Ctrl+P`), layout persistence

## Worktrees

Versionary can keep several checkouts of the same repository open at once with
[Git worktrees](https://git-scm.com/docs/git-worktree). Each worktree is a
first-class repository tab: stage, commit, push, pull, branch, browse history,
and rebase in it exactly as in the main checkout, while the main checkout stays
as it was. Worktrees are isolated, so a half-finished experiment in one tab
cannot dirty the files you are editing in another.

Open the **Worktrees** panel with the **Worktrees** button in the action toolbar
(or `Ctrl+Shift+W`). It lists the main checkout and every linked worktree, with
the branch (or `HEAD at <short oid>` when detached) and a status summary. The
list refreshes after git operations and when you switch tabs.

### Create a worktree

1. In the panel, click **New Worktree…** (or right-click a repository tab and
   choose **New Worktree from Here…**).
2. Choose the source: the current branch, an existing branch, a new branch, or
   a commit. For a new branch, enter its name; it is created from the current
   HEAD.
3. Choose the destination folder. The default is a sibling of the main checkout
   (for example `../versionary-feature-x`). Pick a folder that does not exist
   yet.
4. Leave **Checkout after creating** enabled to open the new worktree as a tab
   immediately, or clear it if you only want the worktree registered.

The destination is checked before git runs; an existing folder, or a branch/commit
git cannot resolve, shows an inline error in the dialog.

### Switch / open a worktree

Click the worktree's repository tab (or double-click its entry in the panel) to
make it the active repo. The Changes, History, and Branches views follow that
worktree, and the tab-bar status refreshes. Switching never modifies the main
checkout.

### Merge back

1. Select the worktree tab (or its entry in the panel) and choose
   **Merge Back…**.
2. Pick the target branch in the **main** repository (the worktree's upstream,
   or `main`/`master` as the default) and the strategy: **Fast-forward only**
   (default), **Merge commit (`--no-ff`)**, or **Squash**.
3. Optionally check **Delete worktree after merge** to tear the worktree down
   once the merge lands.
4. Confirm. The main repository must be clean; if it has uncommitted changes the
   merge is refused with a message to commit or stash them first. On conflict,
   Git leaves a recoverable merge state and the existing conflict dialog lets you
   resolve and continue.

### Remove a worktree (dirty guard)

Right-click the worktree tab (or its panel entry) and choose **Remove Worktree…**.
What happens next depends on the worktree's state:

| Worktree state | What you get |
|---|---|
| Clean and in sync with its upstream | Normal removal (`git worktree remove`). |
| Clean, but with unpushed commits | A confirmation that warns the commits will not exist after removal; choose **Force** to proceed. |
| Dirty (staged, unstaged, or untracked changes) | A three-way choice: **Stash & Remove** (stash the worktree's changes, then remove), **Force** (discard them), or **Cancel**. |
| Locked by another tool | Refused with a message to unlock it first (`git worktree unlock`). |

A dirty worktree is never removed silently: plain removal is refused, and the
only ways forward keep the changes (stash) or explicitly discard them (force).
After a successful removal the tab closes and the main checkout (or another tab)
becomes active.

### Tab-bar status

Repository tabs show a compact suffix for the active worktree's state:

| State | Suffix |
|---|---|
| Clean, in sync | (none) |
| Ahead / behind upstream | `↑N` / `↓N` / `↑N ↓M` |
| Dirty | `●` (and `●↑N` when it is also ahead) |
| Detached HEAD | `@<short-oid>` |
| Locked | `🔒` |

The tooltip gives the full path, branch or detached OID, ahead/behind count, and
dirty state.

### Example workflow

Create a second worktree so a hotfix does not disturb the checkout you are
working in:

1. Open **Worktrees** (`Ctrl+Shift+W`) → **New Worktree…**
2. Source **New branch**, name `hotfix/CI-FIX` (from the current HEAD), destination
   `../versionary-hotfix`, and keep **Checkout after creating** enabled. A new tab
   opens on the worktree.
3. Fix and commit the hotfix in that tab and push it there; the main checkout
   stays untouched.
4. Back in the worktree tab, choose **Merge Back…**, target `main`,
   strategy **Fast-forward only**, and check **Delete worktree after merge**.
   If `main` has local changes, commit or stash them first; if the merge
   conflicts, resolve it in the conflict dialog and continue.
5. Remove any leftover worktrees from the panel with **Remove Worktree…**; dirty
   ones offer **Stash & Remove**, **Force**, or **Cancel**.

Requires a git with `git worktree` support (git 2.5 or newer).

## Build from source

Prerequisites: CMake 3.21+, Qt 6.4+ (Widgets, Network, Concurrent, Test),
a C++17 compiler, and `git` on PATH.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure
./build/Versionary
```

### API keys for local builds

Official builds ship with OAuth API keys baked in. For self-compiled
builds, logins stay disabled until you provide your own — either via
environment variables, a `.env` file next to the binary (or at
`~/.Versionary/.env`), or build-time defines:

```bash
cmake -S . -B build -DVERSIONARY_GITHUB_CLIENT_ID=… \
  -DVERSIONARY_GITHUB_CLIENT_SECRET=… […]
```

### Install on Linux

```bash
sudo scripts/install.sh          # installs to /usr/local
sudo scripts/install.sh /usr     # installs to /usr
```

This installs the binary, desktop entry, icons, and AppStream metadata.
A `PKGBUILD` (`packaging/`) and Flatpak manifest
(`packaging/io.github.spuk1.Versionary.yml`) are included for distro
packaging.

## Project layout

- `src/core` — process runner, JSON stores, identity, app config
- `src/git` — git operations, auth planning, diff/patch helpers
- `src/net` — OAuth + REST API clients
- `src/models` — commit data types and paginated log model
- `src/ui` — main window, panels, dialogs, theme
- `tests` — QtTest unit tests
- `packaging` — desktop entry, icons, AppStream metadata, PKGBUILD,
  Flatpak manifest
- `scripts` — build and install helpers

## Contributing

Bug reports and pull requests are welcome — please open an issue first to
discuss substantial changes. By contributing you agree your work is
released under the same license (GPL-3.0-or-later).

## Support

Versionary is free software maintained in spare time. If it saves you
time, consider supporting development:

[![Support on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/L3L71NX36P)

## License

[GPL-3.0-or-later](LICENSE).
