// SPDX-License-Identifier: GPL-3.0-or-later
// Reads which functions a plugin (a shared library) imports, without loading it: the undefined
// symbols of its dynamic symbol table. Used to find deprecated or removed API before dlopen().
#pragma once

#include <QString>

#include <string>
#include <vector>

namespace zen::plugins {

struct ElfInfo {
    std::vector<std::string> imports; ///< undefined dynamic symbols, without version
    QString architecture;             ///< "x86_64", "aarch64", … (e_machine)
};

/// Reads `path`. Returns false with `error` set if it is not a 64-bit little-endian ELF shared
/// library or is damaged.
bool readElf(const QString& path, ElfInfo* info, QString* error);

/// Architecture this program runs on, in the same spelling.
[[nodiscard]] QString hostArchitecture();

} // namespace zen::plugins
