// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

#include <memory>

class QLockFile;

namespace zen::core {
class Document;
}
namespace zen::io {
class FileType;
}

namespace zen::ui {

/// Backup of an image that had unsaved changes at the time of a crash (SHELL-13).
struct RecoveryEntry {
    QString file;         ///< backed-up state (.pdn)
    QString info;         ///< companion file (.ini)
    QString originalPath; ///< empty = never saved
    QString typeId;       ///< file type of the original file
    QString name;         ///< display name (tab)
    QDateTime savedAt;
};

/// SHELL-13 crash recovery. DEVIATION: addition, the original has no such feature.
///
/// Every running session holds a lock file and regularly backs up images with unsaved changes
/// as PDN (with layers) into the directory. On a normal exit the backups are removed; after a
/// crash the lock is left orphaned and the next start offers the images. The history (undo) is
/// not backed up, only the image state.
class RecoveryStore {
public:
    /// `directory` empty = defaultDirectory().
    explicit RecoveryStore(QString directory = {});
    ~RecoveryStore();
    RecoveryStore(const RecoveryStore&) = delete;
    RecoveryStore& operator=(const RecoveryStore&) = delete;

    /// $ZEN_RECOVERY_DIR, otherwise $XDG_STATE_HOME/zenolith/recovery (~/.local/state/…).
    [[nodiscard]] static QString defaultDirectory();
    [[nodiscard]] QString directory() const { return m_dir; }
    /// false if the directory cannot be created (then nothing is backed up).
    [[nodiscard]] bool isActive() const { return m_lock != nullptr; }

    /// Backs up an image; an earlier backup with the same key is replaced.
    bool save(int key, const core::Document& document, const io::FileType& pdn, const QString& originalPath,
              const QString& typeId, const QString& name);
    void remove(int key);
    /// Normal exit: delete all backups of this session, release the lock.
    void finish();

    /// Backups of sessions that are no longer running (crashed), newest first.

    [[nodiscard]] QList<RecoveryEntry> orphans() const;
    static void discard(const RecoveryEntry& entry);

private:
    [[nodiscard]] QString base(int key) const;

    QString m_dir;
    QString m_session;
    std::unique_ptr<QLockFile> m_lock;
};

} // namespace zen::ui
