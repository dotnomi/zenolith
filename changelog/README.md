# Changelog

Every user-visible change gets **its own small file**, in the same commit as the change. There are
no conflicts in a shared file, and the entries feed both **Help → What's New** in the app and the
release notes on GitHub.

```
changelog/
  unreleased/                      not released yet
    2026-12-18-01-crash-recovery.md
  0.3.0/                           moved here on release
    _version.md                    release date
    …
```

## Entry

File name: `YYYY-MM-DD-NN-short-name.md` (date of the change, running number of the day, short
name in lower case, in English, e.g. `crash-recovery`). Content:

```markdown
---
type: new
ids: SHELL-13
title: Crash recovery
title_de: Wiederherstellung nach Absturz
---
One to three sentences in English, from the user's point of view: what works now, what changed.

<!-- de -->
The same in German (shown in the German app).
```

- `type`: `new`, `improved` or `fixed`.
- `ids`: optional, feature IDs (e.g. `FX-BLUR-03`), separated by commas.
- Internal changes without visible effect (tests, refactoring, CI) need no entry.

## Tool

```bash
python3 tools/scripts/changelog.py check                 # validate (also runs in ctest)
python3 tools/scripts/changelog.py notes unreleased      # preview the release notes
python3 tools/scripts/changelog.py release 0.3.0         # on release: unreleased/ → 0.3.0/
```

The release workflow (`.github/workflows/release.yml`) uses the notes as the description of the
GitHub release.
