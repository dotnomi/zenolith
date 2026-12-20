// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/ui/Dialogs.h>
#include <zen/ui/Update.h>

class QLabel;
class QPushButton;

namespace zen::ui {

/// How an installed package gets its updates: the command for the package manager of this system,
/// e.g. "sudo apt update && sudo apt upgrade"; empty if it is not known.
[[nodiscard]] QString packageUpdateCommand();

/// Update available: versions, link to the changes and, for the AppImage, download and replace
/// with progress. Packages point to the package manager, the portable file to the release page.
class UpdateDialog : public ModernDialog {
    Q_OBJECT

public:
    /// Result of exec(): the AppImage was replaced and the user wants to restart now.
    static constexpr int kRestart = 3;

    /// `updater` must have an available() update. `appImage` = path of the running AppImage
    /// (empty = no self-update).
    UpdateDialog(Updater& updater, const QString& appImage, QWidget* parent);

private:
    void updateState();

    Updater& m_updater;
    QString m_appImage;
    QLabel* m_status;
    class ProgressLine* m_progress;
    QPushButton* m_later;
    QPushButton* m_install = nullptr;
    QPushButton* m_cancel = nullptr;
    QPushButton* m_restart = nullptr;
};

} // namespace zen::ui
