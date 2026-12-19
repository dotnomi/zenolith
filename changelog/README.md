# Changelog

Every user-visible change gets **its own small file**, in the same commit as the change. There are
no conflicts in a shared file, and the entries feed both **Help → What's New** in the app and the
release notes on GitHub.

```
changelog/
  unreleased/                      not released yet
    2026-12-18-01-crash-recovery.md
  2026.12.137/                      moved here on release (version YEAR.MONTH.NUMBER)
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

- `type`: `new`, `improved`, `fixed` or `removed`.
- `ids`: optional, feature IDs (e.g. `FX-BLUR-03`), separated by commas.
- Internal changes without visible effect (tests, refactoring, CI) need no entry.

## Tool

```bash
python3 tools/scripts/changelog.py check                 # validate (also runs in ctest)
python3 tools/scripts/changelog.py notes unreleased      # preview the release notes
python3 tools/scripts/changelog.py release               # on release: unreleased/ → next version
```

## Releasing

1. Start from an up-to-date `main` and run `changelog.py release`. It moves the entries to the
   folder of the next version.
2. Commit that on `release/<version>` and open a pull request. Merge it before any other pull
   request, or the version number no longer fits.
3. Start the Release workflow (Actions → Release → Run workflow).

## Versions and badges

The version is `YEAR.MONTH.NUMBER`, for example `2026.12.137`: the month of the commit and the
count of commits on `main` (`tools/scripts/version.py`). The number keeps rising, and every
checkout gives the same version.

In **Help → What's New** every entry carries a badge: the version it was released with, or, if it
is not released yet, `nightly-2eef3d2` with the id of the commit on `main` that added the entry
(for a pull request its merge commit) or just `Nightly` while the entry is not committed yet.

Nightly builds are a state of `main`, not a step towards a version. Their tag and file names
carry only the commit (`nightly-2eef3d2`), so the badge of a change names the first nightly build
that has it. Program and package show the full version `<last release>+nightly.<commits since
it>.<commit>`, for example `2026.12.24+nightly.7.2eef3d2` (`0` before the first release): for apt
it sorts after that release and before the next one. Nightly builds are published in their own
repository, `dotnomi/zenolith-nightly`, one release per build, and are never deleted.

On release, `changelog.py release` moves all entries of
`unreleased/` to the folder of the next version; commit that right away, so the release commit
gets exactly that version, then start the release workflow.

The release workflow (`.github/workflows/release.yml`) uses the notes as the description of the
GitHub release.
