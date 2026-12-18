// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

namespace zen::ui {

/// System integration of the portable builds (portable file, AppImage).
///
/// Installed packages (.deb, AUR) bring their own launcher, file associations and thumbnailers.
/// On request, the portable builds create the same files in the user profile
/// (~/.local/share: applications, mime, icons, thumbnailers) and point them to the file
/// they were started from. DEVIATION: addition, the original only knows the installer.

/// Path of the portable file or the AppImage; empty for an installed version.
/// Set by the portable launcher (ZEN_PORTABLE_FILE) or by the AppImage runtime (APPIMAGE).
[[nodiscard]] QString portableExecutable();

/// Whether this build is registered in the user profile.
[[nodiscard]] bool desktopIntegrated();

/// Creates launcher, file associations, icon and thumbnailer service for `executable`.
/// `dataHome` empty = default (~/.local/share). Returns a message on errors.
[[nodiscard]] QString integrateDesktop(const QString& executable, const QString& dataHome = {});

/// Removes the registration again (only its own files).
[[nodiscard]] QString removeDesktopIntegration(const QString& dataHome = {});

/// At startup: if the portable file was moved or replaced by a new version,
/// the existing registration points to the new location afterwards.
void refreshDesktopIntegration();

} // namespace zen::ui
