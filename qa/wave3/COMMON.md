# Moonbow wave 3: rules for helper agents (2026-12-10)

Moonbow (called Lumen until 2026-10-25) is a Windows media player: C++20, Win32, Direct2D/DirectWrite,
DirectComposition, libmpv (`vo=gpu-next`). You work in a git worktree of the main checkout
(`C:\Users\wheny\Desktop\CODE\lumen-player`) on your own branch. The lead merges branches. Do not merge, push,
rebase onto other branches or delete worktrees.

Read first: `ARCHITECTURE.md`, `STATUS.md` sections 7 and 8, `design/DESIGN.md` (monochrome, quiet, plain words)
and the files named in your task.

## Setup in the worktree

- The third-party libraries are git-ignored, so a new worktree has none. Create the folder `third_party` if it is
  missing and make three junctions to the main checkout:
  `cmd /c mklink /J <worktree>\third_party\mpv C:\Users\wheny\Desktop\CODE\lumen-player\third_party\mpv`, the same
  for `libtorrent` and `boost`. Never delete anything through a junction (the lead removes worktrees).
- Build (warning-free at /W4 is required), at low priority so the owner's PC stays usable:
  `cmd /d /c "start /low /wait cmd /d /c "set MOONBOW_OUT=<worktree>\build&& <worktree>\build.bat""`. The first
  build compiles everything (several minutes): run it with `run_in_background`, then poll. Any other shell
  command stays under about 90 s.
- Tests: `<worktree>\tests\build-tests.bat`. Put your tests in a NEW file `tests/<feature>_tests.inc` and include it
  from `tests/core_tests.cpp` with one line next to the existing `#include "display_color_tests.inc"` (a one-line
  change merges cleanly between branches).
- Checks, from the worktree root: `python tools/dev/check-icons.py`, `python tools/dev/check-settings.py`,
  `python qa/i18n_check.py`, `python tools/dev/check-colors.py`.

## Code rules

- Match the surrounding code: comments say why, not what; same naming and idioms. Settings are declared in
  `src/core/SettingsSchema.cpp` with English and Russian labels; `.Basic(icon, en, ru)` only for what an ordinary
  person needs; `.Hidden();  // not implemented yet` marks a stub, and implementing it means removing `.Hidden()`.
  UI strings: `Tr(L"English")` with the Russian in `src/app/strings/<area>.inc` as `{L"English", L"Русский"},`.
  Icons only from names in `src/gfx/IconData.inc`. Colours and sizes from `src/ui/Theme.*`; no hard-coded opaque
  colours over pictures.
- Performance is part of the product: no work on the UI thread, nothing per frame, no wake-ups or CPU while idle or
  paused, no video frames copied to RAM. Heavy work goes to `App::RunInBackground` or a worker thread at
  background priority and stops when the app quits.
- Everything online is off until the person turns it on (`src/net/Online.cpp` and the Privacy settings are the
  pattern); no telemetry, no keys in the code, no accounts.
- Basenames of `.cpp` files must be unique across `src/` (build.bat compiles them into one object folder).
- Smallest complete change: no options, layers or abstractions nobody needs, and a test for every non-trivial branch.
  The owner judges design harshly and likes plain, standard, quiet solutions.

## Verification (the owner works on this PC)

- Test ONLY with invisible instances:
  `powershell -File tools\dev\launch.ps1 -Exe <worktree>\build\Moonbow.exe -DataDir $env:TEMP\mb-w3-<yourname> -Fresh [-Settings '{"key":value}'] -Library <your test folder> [files]`.
  They run with `--automation`: windows are cloaked, take no focus, show no taskbar button and open no native
  dialogs. Look with `tools\dev\capture.ps1`, drive with `input.ps1`, `command.ps1`, `dump-tree.ps1`. Always pass
  `-Library` with your own folder (the default onboarding folder is the owner's real Videos folder).
- Automation instances switch system integration off. Do not weaken that guard: add a test-only override read from
  an environment variable only when `ui::Host::Automation()` is true, the way `MOONBOW_TEST_POWER` works in
  `src/app/App.cpp`.
- Make test media yourself with ffmpeg (`C:\ProgramData\chocolatey\bin\ffmpeg.exe`) into
  `$env:TEMP\mb-w3-<yourname>-media`; `bash qa/make-media.sh <short path>` makes a standard set.
- HARD RULES: never touch the real mouse, keyboard or focus; never open native dialogs, Explorer or pickers; kill
  only the PIDs you started (never `taskkill /IM Moonbow.exe`); no registry or system-settings changes; never touch
  the owner's media or `%APPDATA%\Moonbow`; startup volume stays 0 (launch.ps1 does it); do not put the PC to
  sleep; nothing audible (use silent or near-silent test files); do not download or run anything from the
  internet unless your task says so.

## Commits

- Commit on your branch after every finished step. Message in a file without BOM, `git commit -F <file>`; the last
  line is `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>`. Stage only your own files or hunks. Keep temp
  files under the prefix `mb-w3-<yourname>`.
- Budget: about 120 tool calls.

## Final message (short)

What you built and how you checked each part (numbers, not "should work"); what you did not do and why; the branch
name and last commit; the lines you touched in files other branches also touch (`SettingsSchema.cpp`,
`strings/*.inc`, `App.cpp`, `tests/core_tests.cpp`); and a user-facing CHANGELOG entry in English, 2 to 4 lines,
plain words.
