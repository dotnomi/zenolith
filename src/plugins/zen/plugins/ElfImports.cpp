// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/plugins/ElfImports.h>

#include <QCoreApplication>
#include <QFile>

#include <cstring>
#include <elf.h>

namespace zen::plugins {

namespace {

QString tx(const char* text) { return QCoreApplication::translate("zen", text); }

QString machineName(unsigned machine) {
    switch (machine) {
    case EM_X86_64:
        return QStringLiteral("x86_64");
    case EM_AARCH64:
        return QStringLiteral("aarch64");
    case EM_386:
        return QStringLiteral("i386");
    case EM_ARM:
        return QStringLiteral("arm");
    case EM_RISCV:
        return QStringLiteral("riscv64");
    case EM_PPC64:
        return QStringLiteral("ppc64");
    default:
        return QStringLiteral("machine %1").arg(machine);
    }
}

template <typename T>
bool readAt(const QByteArray& data, std::size_t offset, T* out) {
    if (offset > std::size_t(data.size()) || std::size_t(data.size()) - offset < sizeof(T)) {
        return false;
    }
    std::memcpy(out, data.constData() + offset, sizeof(T));
    return true;
}

} // namespace

QString hostArchitecture() {
#if defined(__x86_64__)
    return QStringLiteral("x86_64");
#elif defined(__aarch64__)
    return QStringLiteral("aarch64");
#else
    return machineName(0);
#endif
}

bool readElf(const QString& path, ElfInfo* info, QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = tx("The file cannot be read.");
        return false;
    }
    // Plugins are small; reading them whole keeps the bounds checks simple.
    const QByteArray data = file.read(256 * 1024 * 1024);
    const QString damaged = tx("The file is not a plugin library or is damaged.");
    Elf64_Ehdr header;
    if (!readAt(data, 0, &header) || std::memcmp(header.e_ident, ELFMAG, SELFMAG) != 0) {
        *error = damaged;
        return false;
    }
    if (header.e_ident[EI_CLASS] != ELFCLASS64 || header.e_ident[EI_DATA] != ELFDATA2LSB) {
        *error = tx("The plugin is not built for a 64-bit computer.");
        return false;
    }
    info->architecture = machineName(header.e_machine);
    if (header.e_type != ET_DYN) {
        *error = tx("The file is not a shared library.");
        return false;
    }
    if (header.e_shentsize != sizeof(Elf64_Shdr)) {
        *error = damaged;
        return false;
    }
    std::vector<Elf64_Shdr> sections(header.e_shnum);
    for (std::size_t i = 0; i < sections.size(); ++i) {
        if (!readAt(data, header.e_shoff + i * sizeof(Elf64_Shdr), &sections[i])) {
            *error = damaged;
            return false;
        }
    }
    info->imports.clear();
    for (const Elf64_Shdr& section : sections) {
        if (section.sh_type != SHT_DYNSYM || section.sh_entsize != sizeof(Elf64_Sym) ||
            section.sh_link >= sections.size()) {
            continue;
        }
        const Elf64_Shdr& strings = sections[section.sh_link];
        const std::size_t count = section.sh_size / sizeof(Elf64_Sym);
        for (std::size_t i = 1; i < count; ++i) {
            Elf64_Sym symbol;
            if (!readAt(data, section.sh_offset + i * sizeof(Elf64_Sym), &symbol)) {
                *error = damaged;
                return false;
            }
            if (symbol.st_shndx != SHN_UNDEF || symbol.st_name >= strings.sh_size) {
                continue;
            }
            const std::size_t start = strings.sh_offset + symbol.st_name;
            if (start >= std::size_t(data.size())) {
                continue;
            }
            const char* name = data.constData() + start;
            const std::size_t max = std::min<std::size_t>(std::size_t(data.size()) - start, strings.sh_size - symbol.st_name);
            info->imports.emplace_back(name, strnlen(name, max));
        }
    }
    return true;
}

} // namespace zen::plugins
