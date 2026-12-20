// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/BuildInfo.h>
#include <zen/ui/Recovery.h>

#include <zen/core/Document.h>
#include <zen/io/FileAccess.h>
#include <zen/io/FileType.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>
#include <atomic>

namespace zen::ui {

namespace {

constexpr auto kLockSuffix = ".lock";

std::filesystem::path fsPath(const QString& path) { return {QFile::encodeName(path).toStdString()}; }

/// Is the session with this lock file still running?
bool sessionAlive(const QString& lockPath) {
    if (!QFileInfo::exists(lockPath)) {
        return false;
    }
    QLockFile probe(lockPath);
    probe.setStaleLockTime(0); // only orphaned processes count, not the age of the lock
    if (probe.tryLock(0)) {
        probe.unlock(); // was orphaned: cleaned up now
        return false;
    }
    return probe.error() == QLockFile::LockFailedError;
}

/// Counts the stores of this process: two created within the same millisecond still get different
/// sessions (otherwise the second one takes the first one's backups for its own).
int nextStoreNumber() {
    static std::atomic<int> counter{0};
    return ++counter;
}

} // namespace

RecoveryStore::RecoveryStore(QString directory)
    : m_dir(directory.isEmpty() ? defaultDirectory() : std::move(directory)),
      m_session(QStringLiteral("%1-%2-%3")
                    .arg(QCoreApplication::applicationPid())
                    .arg(QDateTime::currentMSecsSinceEpoch())
                    .arg(nextStoreNumber())) {
    QDir dir;
    if (!dir.mkpath(m_dir)) {
        return;
    }
    // The backups contain the user's image data: readable by the user only.
    QFile::setPermissions(m_dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    auto lock = std::make_unique<QLockFile>(m_dir + u'/' + m_session + QLatin1String(kLockSuffix));
    lock->setStaleLockTime(0);
    if (lock->tryLock(0)) {
        m_lock = std::move(lock);
    }
}

RecoveryStore::~RecoveryStore() = default; // lock stays until process exit; backups only removed via finish()

QString RecoveryStore::defaultDirectory() {
    const QString overridden = qEnvironmentVariable("ZEN_RECOVERY_DIR");
    if (!overridden.isEmpty()) {
        return overridden;
    }
    if (QStandardPaths::isTestModeEnabled()) {
        return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/recovery");
    }
    QString state = qEnvironmentVariable("XDG_STATE_HOME");
    if (state.isEmpty() || QDir::isRelativePath(state)) {
        state = QDir::homePath() + QStringLiteral("/.local/state");
    }
    return state + u'/' + QString::fromUtf8(build::kTechnicalName) + QStringLiteral("/recovery");
}

QString RecoveryStore::base(int key) const { return m_dir + u'/' + m_session + u'-' + QString::number(key); }

bool RecoveryStore::save(int key, const core::Document& document, const io::FileType& pdn,
                         const QString& originalPath, const QString& typeId, const QString& name) {
    if (!isActive()) {
        return false;
    }
    const QString file = base(key) + QStringLiteral(".pdn");
    try {
        io::writeFileAtomic(fsPath(file), pdn.save(document, {}));
    } catch (const std::exception&) {
        return false; // e.g. disk full: try again next time
    }
    QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner);
    // Companion file only after the image: a backup without .ini is ignored.
    QSettings info(base(key) + QStringLiteral(".ini"), QSettings::IniFormat);
    info.setValue(QStringLiteral("originalPath"), originalPath);
    info.setValue(QStringLiteral("typeId"), typeId);
    info.setValue(QStringLiteral("name"), name);
    info.setValue(QStringLiteral("savedAt"), QDateTime::currentDateTimeUtc());
    info.sync();
    return info.status() == QSettings::NoError;
}

void RecoveryStore::remove(int key) {
    QFile::remove(base(key) + QStringLiteral(".ini"));
    QFile::remove(base(key) + QStringLiteral(".pdn"));
}

void RecoveryStore::finish() {
    if (!isActive()) {
        return;
    }
    const QDir dir(m_dir);
    for (const QString& f : dir.entryList({m_session + QStringLiteral("-*")}, QDir::Files)) {
        QFile::remove(dir.filePath(f));
    }
    m_lock->unlock();
    m_lock.reset();
}

QList<RecoveryEntry> RecoveryStore::orphans() const {
    QList<RecoveryEntry> result;
    const QDir dir(m_dir);
    QHash<QString, bool> alive; // session → running

    for (const QString& f : dir.entryList({QStringLiteral("*.ini")}, QDir::Files)) {
        const QString stem = f.chopped(4);
        const qsizetype dash = stem.lastIndexOf(u'-');
        if (dash <= 0) {
            continue;
        }
        const QString session = stem.left(dash);
        if (session == m_session) {
            continue;
        }
        if (!alive.contains(session)) {
            alive.insert(session, sessionAlive(dir.filePath(session + QLatin1String(kLockSuffix))));
        }
        if (alive.value(session)) {
            continue;
        }
        RecoveryEntry e;
        e.info = dir.filePath(f);
        e.file = dir.filePath(stem + QStringLiteral(".pdn"));
        if (!QFileInfo::exists(e.file)) {
            QFile::remove(e.info);
            continue;
        }
        const QSettings info(e.info, QSettings::IniFormat);
        e.originalPath = info.value(QStringLiteral("originalPath")).toString();
        e.typeId = info.value(QStringLiteral("typeId")).toString();
        e.name = info.value(QStringLiteral("name")).toString();
        e.savedAt = info.value(QStringLiteral("savedAt")).toDateTime();
        result.push_back(e);
    }
    std::sort(result.begin(), result.end(),
              [](const RecoveryEntry& a, const RecoveryEntry& b) { return a.savedAt > b.savedAt; });
    return result;
}

void RecoveryStore::discard(const RecoveryEntry& entry) {
    QFile::remove(entry.info);
    QFile::remove(entry.file);
}

} // namespace zen::ui
