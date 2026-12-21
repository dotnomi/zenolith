// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/plugins/PluginPackage.h>

#include <zen/plugins/ApiData.h>
#include <zen/plugins/ElfImports.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>

#include <cstdint>
#include <vector>
#include <zlib.h>

namespace zen::plugins {

namespace {

QString tx(const char* text) { return QCoreApplication::translate("zen", text); }

constexpr qint64 kMaxPackage = qint64(256) << 20;   // 256 MiB archive
constexpr qint64 kMaxUnpacked = qint64(512) << 20;  // 512 MiB unpacked
constexpr int kMaxEntries = 4096;

struct Entry {
    QString name;
    quint16 method = 0;
    quint32 compressed = 0;
    quint32 size = 0;
    quint32 crc = 0;
    quint32 offset = 0;
    bool symlink = false;
};

quint16 u16(const QByteArray& d, qint64 at) {
    return quint16(quint8(d[at]) | quint8(d[at + 1]) << 8);
}
quint32 u32(const QByteArray& d, qint64 at) {
    return quint32(u16(d, at)) | quint32(u16(d, at + 2)) << 16;
}

/// The central directory of a zip archive (no zip64, no encryption, no multi-disk archives).
bool readDirectory(const QByteArray& data, std::vector<Entry>* entries) {
    const qint64 size = data.size();
    qint64 end = -1;
    for (qint64 i = size - 22; i >= 0 && i >= size - 22 - 65535; --i) {
        if (u32(data, i) == 0x06054b50) {
            end = i;
            break;
        }
    }
    if (end < 0) {
        return false;
    }
    const int count = u16(data, end + 10);
    const qint64 dirSize = u32(data, end + 12);
    qint64 at = u32(data, end + 16);
    if (count > kMaxEntries || at + dirSize > end) {
        return false;
    }
    for (int i = 0; i < count; ++i) {
        if (at + 46 > end || u32(data, at) != 0x02014b50) {
            return false;
        }
        Entry e;
        const quint16 flags = u16(data, at + 8);
        e.method = u16(data, at + 10);
        e.crc = u32(data, at + 16);
        e.compressed = u32(data, at + 20);
        e.size = u32(data, at + 24);
        const int nameLength = u16(data, at + 28);
        const int extraLength = u16(data, at + 30);
        const int commentLength = u16(data, at + 32);
        const quint32 external = u32(data, at + 38);
        e.offset = u32(data, at + 42);
        if ((flags & 0x1) || at + 46 + nameLength > end) { // encrypted
            return false;
        }
        e.name = QString::fromUtf8(data.mid(at + 46, nameLength));
        e.symlink = ((external >> 16) & 0170000) == 0120000;
        entries->push_back(e);
        at += 46 + nameLength + extraLength + commentLength;
    }
    return true;
}

/// Paths that stay inside the plugin folder: relative, no "..", no backslashes.
bool safePath(const QString& name) {
    if (name.isEmpty() || name.startsWith(u'/') || name.contains(u'\\') || name.contains(QChar(0))) {
        return false;
    }
    const QStringList parts = name.split(u'/', Qt::SkipEmptyParts);
    return std::none_of(parts.begin(), parts.end(), [](const QString& p) { return p == QLatin1String("..") || p == QLatin1String("."); });
}

bool extract(const QByteArray& data, const Entry& e, QByteArray* out) {
    const qint64 local = e.offset;
    if (local + 30 > data.size() || u32(data, local) != 0x04034b50) {
        return false;
    }
    const qint64 start = local + 30 + u16(data, local + 26) + u16(data, local + 28);
    if (start + e.compressed > data.size()) {
        return false;
    }
    const QByteArray raw = data.mid(start, e.compressed);
    if (e.method == 0) {
        *out = raw;
    } else if (e.method == 8) {
        out->resize(qsizetype(e.size));
        z_stream z{};
        if (inflateInit2(&z, -MAX_WBITS) != Z_OK) {
            return false;
        }
        z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(raw.constData()));
        z.avail_in = uInt(raw.size());
        z.next_out = reinterpret_cast<Bytef*>(out->data());
        z.avail_out = uInt(out->size());
        const int result = inflate(&z, Z_FINISH);
        inflateEnd(&z);
        if (result != Z_STREAM_END || z.total_out != e.size) {
            return false;
        }
    } else {
        return false;
    }
    return quint32(crc32(0L, reinterpret_cast<const Bytef*>(out->constData()), uInt(out->size()))) == e.crc;
}

struct Archive {
    QByteArray data;
    std::vector<Entry> entries;
    QJsonObject manifest;
};

/// Reads and checks a package; `error` gets a message for the user.
bool open(const QString& file, Archive* archive, PackageInfo* info) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) {
        info->error = tx("The file could not be read.");
        return false;
    }
    if (f.size() > kMaxPackage) {
        info->error = tx("The plugin package is too large.");
        return false;
    }
    archive->data = f.readAll();
    qint64 unpacked = 0;
    if (!readDirectory(archive->data, &archive->entries)) {
        info->error = tx("This is not a plugin package, or it is damaged.");
        return false;
    }
    const Entry* manifestEntry = nullptr;
    for (const Entry& e : archive->entries) {
        unpacked += e.size;
        if (!safePath(e.name) || e.symlink || unpacked > kMaxUnpacked) {
            info->error = tx("The plugin package contains files that are not allowed.");
            return false;
        }
        if (e.name == QLatin1String("manifest.json")) {
            manifestEntry = &e;
        }
    }
    QByteArray manifest;
    if (!manifestEntry || !extract(archive->data, *manifestEntry, &manifest)) {
        info->error = tx("The plugin package has no manifest.json.");
        return false;
    }
    archive->manifest = QJsonDocument::fromJson(manifest).object();
    const QJsonObject& m = archive->manifest;
    info->id = m.value(QLatin1String("id")).toString();
    info->name = m.value(QLatin1String("name")).toString(info->id);
    info->version = m.value(QLatin1String("version")).toString();
    info->author = m.value(QLatin1String("author")).toString();
    info->license = m.value(QLatin1String("license")).toString();
    const QString library = m.value(QLatin1String("library")).toString();
    const QStringList api = m.value(QLatin1String("api")).toString().split(u'.');
    static const QRegularExpression idPattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]*$"));
    if (!idPattern.match(info->id).hasMatch() || library.isEmpty() || library.contains(u'/') || api.size() != 2) {
        info->error = tx("The file manifest.json of the plugin is missing information or is damaged.");
        return false;
    }
    if (api[0].toInt() != api::kMajor || api[1].toInt() > api::kMinor) {
        info->error = tx("The plugin needs plugin API %1; this version of %2 has plugin API %3.")
                          .arg(api.join(u'.'), QStringLiteral(ZEN_PLUGIN_PROJECT_NAME),
                               QStringLiteral("%1.%2").arg(api::kMajor).arg(api::kMinor));
        return false;
    }
    const QString wanted = QStringLiteral("lib/%1/%2").arg(hostArchitecture(), library);
    if (std::none_of(archive->entries.begin(), archive->entries.end(), [&](const Entry& e) { return e.name == wanted; })) {
        info->error = tx("The plugin is not made for this computer (%1).").arg(hostArchitecture());
        return false;
    }
    return true;
}

} // namespace

PackageInfo inspectPackage(const QString& file) {
    Archive archive;
    PackageInfo info;
    open(file, &archive, &info);
    return info;
}

bool installPackage(const QString& file, const QString& root, QString* error) {
    Archive archive;
    PackageInfo info;
    if (!open(file, &archive, &info)) {
        *error = info.error;
        return false;
    }
    QDir rootDir(root);
    const QString staging = rootDir.filePath(QStringLiteral(".%1.installing").arg(info.id));
    QDir(staging).removeRecursively();
    if (!rootDir.mkpath(staging)) {
        *error = tx("The plugin folder %1 cannot be written.").arg(root);
        return false;
    }
    for (const Entry& e : archive.entries) {
        const QString target = QDir(staging).filePath(e.name);
        if (e.name.endsWith(u'/')) {
            QDir().mkpath(target);
            continue;
        }
        QByteArray content;
        QDir().mkpath(QFileInfo(target).absolutePath());
        QFile out(target);
        if (!extract(archive.data, e, &content) || !out.open(QIODevice::WriteOnly) || out.write(content) != content.size()) {
            QDir(staging).removeRecursively();
            *error = tx("The plugin package is damaged.");
            return false;
        }
    }
    const QString final = rootDir.filePath(info.id);
    QDir(final).removeRecursively();
    if (!rootDir.rename(QFileInfo(staging).fileName(), info.id)) {
        QDir(staging).removeRecursively();
        *error = tx("The plugin folder %1 cannot be written.").arg(root);
        return false;
    }
    return true;
}

bool removePluginFolder(const QString& directory, QString* error) {
    if (!QFileInfo(directory).isDir() || !QFileInfo::exists(directory + QStringLiteral("/manifest.json"))) {
        *error = tx("This plugin cannot be removed here.");
        return false;
    }
    if (QFile::moveToTrash(directory) || QDir(directory).removeRecursively()) {
        return true;
    }
    *error = tx("The plugin folder %1 cannot be written.").arg(directory);
    return false;
}

} // namespace zen::plugins
