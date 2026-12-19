<div align="center">

# Contributing to Zenolith

Thank you for your interest! Bug reports, ideas and translations are very welcome.
For code changes, please open an issue first and wait for a go-ahead.

[Report a bug](https://github.com/dotnomi/zenolith/issues) · [Suggest an idea](https://github.com/dotnomi/zenolith/issues) · [Roadmap](https://github.com/dotnomi/zenolith/wiki/Roadmap) · [README](README.md)

</div>

## Contents

- [Ways to help](#ways-to-help)
- [Your own work only](#your-own-work-only)
- [Building and testing](#building-and-testing)
- [Pull requests](#pull-requests)
- [Code style](#code-style)
- [Translations](#translations)
- [Packages](#packages)
- [Code of conduct](#code-of-conduct)

## Ways to help

| You want to | Do this |
|---|---|
| Report a bug | Open an [issue](https://github.com/dotnomi/zenolith/issues) with your version, distribution and the steps to reproduce it |
| Suggest an idea | Open an [issue](https://github.com/dotnomi/zenolith/issues) and describe what you want to do with it |
| Translate | Open an issue for your language, then send the `.ts` file (see [Translations](#translations)) |
| Change code | Open an issue first, so that nobody does work that does not fit the project |

## Your own work only

Only contribute your own work. Please don't submit code, artwork or text taken from other software,
and don't use decompiled or disassembled proprietary programs as a reference. Algorithms from
textbooks, papers or open source projects under a compatible license are fine; name the source in a
comment.

> [!NOTE]
> AI tools are welcome. Zenolith itself is built with generative AI (see the
> [disclaimer](README.md#disclaimer)). The same rules apply as for code you type yourself: you have
> read and understood every line, you have tested the change, and you are responsible for it.
> Please mention in the pull request what you used AI for.

Every commit is signed off with `git commit -s` ([Developer Certificate of Origin](https://developercertificate.org/)).
With it you confirm that you may contribute the change under the project's license.

## Building and testing

```bash
cmake --preset dev && cmake --build --preset dev
```

```bash
ctest --preset dev
```

Before a pull request, also run the sanitizer build (`asan` preset) and make sure the code is
formatted with `clang-format`. CI builds with GCC and Clang (`-Werror`) and runs all tests.

## Pull requests

1. Branch from `main`, e.g. `brush-hardness` or `gradient-dither-fix`.
2. Keep pull requests small and focused. For UI changes, attach screenshots in the light and dark
   theme.
3. Write commit messages in English. The first line is a short sentence in the imperative mood
   ("Add …", "Fix …", "Keep …"), without a type prefix and without a full stop. After a blank
   line, explain what changed and why, if that is not obvious:

   ```
   Add a hardness option to the paintbrush

   Hardness 0–100 %, default 75 %. Edge falloff with smoothstep.

   Signed-off-by: Your Name <you@example.org>
   ```

4. Every user-visible change gets a small file in `changelog/unreleased/` in the same commit
   (format: [changelog/README.md](changelog/README.md)). It feeds **Help → What's New** and the
   release pages.

## Code style

<details><summary>Rules for C++ code, files and icons</summary>

- **C++20**, formatted with `clang-format` (configuration in the repository: LLVM based, 4 spaces,
  120 columns).
- Everything in the repository is English: identifiers, comments, commit messages.
- Names: `PascalCase` for types, `camelCase` for functions and variables, `m_` for members,
  `kConstant` for constants, namespaces `zen::<module>`.
- No raw `new`/`delete`; use `std::unique_ptr`/`std::shared_ptr` and `std::span` instead of
  pointer plus length.
- The core modules (`core`, `effects`, `io`) do not depend on Qt Widgets.
- No color or size values in UI code: use the design tokens from `src/ui/tokens.json`.
<!-- REUSE-IgnoreStart -->
- Every file starts with `// SPDX-License-Identifier: GPL-3.0-or-later` (or the comment syntax
  of its language).
<!-- REUSE-IgnoreEnd -->
- New functionality comes with tests; for pixel results, compare against reference images.
- New icons are SVGs on a 16 px grid with monochrome 1.5 px lines and `currentColor`, licensed
  under CC BY-SA 4.0.

</details>

## Translations

The UI texts are English in the code. Translations live in `i18n/zenolith_<language>.ts` and can be
edited with Qt Linguist or any text editor. To improve the German translation or add a new
language, please open an issue first; then send a pull request with the `.ts` file.

<details><summary>For developers</summary>

- Write visible texts in English and translate them with `tx("…")` (`zen/ui/Translate.h`) in the
  UI, or `zen::core::tr("…")` in the Qt-free core. Texts in tables (tools, effects, options) are
  translated with `tx()` when shown. Never translate user data such as renamed layers.
- If one English text needs different translations in different places, pass a context:
  `tx("Overlay", "blend mode")`. The translation file then has an entry with that `<comment>`.
- `python3 tools/scripts/update_translations.py` collects new texts into `i18n/*.ts`; `--check`
  lists untranslated texts (test `translations_complete`).
- `ZEN_LANGUAGE=de` starts with a language regardless of the settings, `ZEN_TR_MISSING=1` reports
  texts without a translation at runtime.

</details>

## Packages

Every nightly build goes to the [nightly downloads](https://github.com/dotnomi/zenolith-nightly/releases),
the nightly PPA on Launchpad and `zenolith-git` on the AUR; every published release goes to the
release PPA and `zenolith` on the AUR. The CI builds and checks all of them first
(`.github/workflows/distro-packages.yml`, which also runs for pull requests that change packaging).
Uploads start once these repository settings exist (*Settings → Secrets and variables → Actions*):

| Name | Kind | Content |
|---|---|---|
| `PPA_GPG_PRIVATE_KEY` | secret | GPG key without passphrase, used only for Zenolith and registered on Launchpad |
| `AUR_SSH_PRIVATE_KEY` | secret | SSH key used only for Zenolith and registered on the AUR |
| `PPA_NIGHTLY`, `PPA_RELEASE` | variables | the PPAs, e.g. `dotnomi/zenolith-nightly` and `dotnomi/zenolith` |
| `PACKAGER_NAME`, `PACKAGER_EMAIL` | variables | name and email of the GPG key, shown in the package changelog and the PKGBUILD |

<details><summary>Setting it up once (maintainers)</summary>

1. **Launchpad:** create an account, then two PPAs on your profile page (*Create a new PPA*):
   `zenolith-nightly` and `zenolith`.
2. **GPG key** with the name and email you want to appear in the packages (both are public):

   ```bash
   gpg --batch --passphrase '' --quick-gen-key "Your Name <you@example.org>" rsa4096 cert,sign 2y
   ```

   ```bash
   gpg --batch --passphrase '' --quick-add-key <fingerprint> rsa4096 encr 2y
   ```

   ```bash
   gpg --keyserver keyserver.ubuntu.com --send-keys <fingerprint>
   ```

   On Launchpad, *OpenPGP keys* → import the fingerprint and confirm it with the encrypted email
   Launchpad sends you.
3. **AUR:** create an account on aur.archlinux.org, make an SSH key and add the `.pub` file under
   *My Account → SSH Public Key*:

   ```bash
   ssh-keygen -t ed25519 -N '' -C zenolith-aur -f ~/.ssh/zenolith-aur
   ```

4. **Repository settings:**

   ```bash
   gpg --armor --export-secret-keys <fingerprint> | gh secret set PPA_GPG_PRIVATE_KEY
   ```

   ```bash
   gh secret set AUR_SSH_PRIVATE_KEY < ~/.ssh/zenolith-aur
   ```

   ```bash
   gh variable set PPA_NIGHTLY --body <launchpad-name>/zenolith-nightly
   ```

   ```bash
   gh variable set PPA_RELEASE --body <launchpad-name>/zenolith
   ```

   ```bash
   gh variable set PACKAGER_NAME --body "Your Name"
   ```

   ```bash
   gh variable set PACKAGER_EMAIL --body you@example.org
   ```

The next nightly build then uploads to the nightly PPA and creates `zenolith-git` on the AUR.

</details>

## Code of conduct

We follow the [Contributor Covenant 2.1](https://www.contributor-covenant.org/version/2/1/code_of_conduct/).
