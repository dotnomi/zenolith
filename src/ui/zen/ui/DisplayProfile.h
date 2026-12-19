// SPDX-License-Identifier: GPL-3.0-or-later
// Display color profile via colord (org.freedesktop.ColorManager).
#pragma once

#include <QColorSpace>
#include <QObject>
#include <QString>

class QScreen;

namespace zen::ui {

/// Profile of a display. Without colord, without an assigned profile or with a profile that Qt
/// cannot convert (LUT-based), the display is treated as sRGB.
struct DisplayProfile {
    QColorSpace space = QColorSpace(QColorSpace::SRgb);
    QString description;  ///< name from the profile, empty = sRGB assumed
    QString file;         ///< ICC file
    QString problem;      ///< why the profile is not used (for Settings ▸ Color Management)
    [[nodiscard]] bool fromSystem() const { return !description.isEmpty() && problem.isEmpty(); }
};

/// Asks colord for the default profile of the display (output by `QScreen::name()`).
/// `$ZEN_DISPLAY_ICC` (path of an ICC file) replaces the query, e.g. for tests.
[[nodiscard]] DisplayProfile displayProfileFor(const QScreen* screen);

/// Reports when colord changes devices or profiles (e.g. new profile assigned).
class DisplayProfileWatcher : public QObject {
    Q_OBJECT

public:
    explicit DisplayProfileWatcher(QObject* parent = nullptr);

signals:
    void changed();

private slots:
    void onColordChanged();
};

} // namespace zen::ui
