// SPDX-License-Identifier: GPL-3.0-or-later
// .zenplugin packages: a zip archive with manifest.json at the top, lib/<architecture>/<library>,
// and optionally translations/ and icons/. Installing unpacks it into a plugin folder.
#pragma once

#include <QString>

namespace zen::plugins {

struct PackageInfo {
    QString id;
    QString name;
    QString version;
    QString author;
    QString license;
    QString error; ///< why it cannot be installed (translated); empty = fine
};

/// Reads the manifest of a package and checks that it can run here (API, architecture).
[[nodiscard]] PackageInfo inspectPackage(const QString& file);

/// Unpacks a package into `root`/<id>, replacing a plugin folder of the same ID.
/// Returns false with a translated message in `error`.
bool installPackage(const QString& file, const QString& root, QString* error);

/// Removes a plugin folder (to the trash if there is one). false with a message in `error`.
bool removePluginFolder(const QString& directory, QString* error);

} // namespace zen::plugins
