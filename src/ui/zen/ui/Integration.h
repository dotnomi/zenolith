// SPDX-License-Identifier: GPL-3.0-or-later
// Linux desktop integration: single instance, printing, scanning.
#pragma once

#include <QObject>
#include <QStringList>

#include <functional>
#include <optional>

class QColor;
class QImage;
class QLocalServer;
class QPrinter;
class QWidget;

namespace zen::core {
class Document;
}

namespace zen::ui {

/// SHELL-14: As in the original, only one program runs per user. A second start passes the
/// files to the running program (local socket in the runtime directory) and exits.
class SingleInstance : public QObject {
    Q_OBJECT

public:
    explicit SingleInstance(const QString& key, QObject* parent = nullptr);
    ~SingleInstance() override;

    /// Passes the files to a running program. true = delivered (this program exits).
    [[nodiscard]] bool forward(const QStringList& files) const;
    /// From now on accept requests itself.
    bool listen();
    /// Stop accepting requests (before a new version of the program starts).
    void stop();
    [[nodiscard]] QString socketName() const { return m_name; }

signals:
    /// Another start wanted to open these files (empty = only bring to front).
    void filesRequested(const QStringList& files);

private:
    QString m_name;
    QLocalServer* m_server = nullptr;
};

/// DLG-COLOR screen color picker: pick a color anywhere on the screen, via the
/// desktop portal (org.freedesktop.portal.Screenshot.PickColor; GNOME, KDE, Wayland and X11).
/// `done` receives the color, or nullopt on cancel or without a portal. DEVIATION: the magnifier and
/// display while picking come from the desktop, not from the program.
void pickScreenColor(QObject* context, std::function<void(std::optional<QColor>)> done);

/// FILE-08: system print dialog; the image is placed centered and at most at original size (by
/// resolution) on the page, larger images are fitted ⚠︎ (original: Windows
/// photo printing wizard with layout templates).
void printDocument(QWidget* parent, const core::Document& document, const QString& title);
/// Places the image on the page (without dialog). false = printer not reachable.
bool printTo(QPrinter& printer, const core::Document& document);

/// FILE-04: Scans via SANE (`scanimage`). Returns the image or nothing (cancel; errors are
/// reported by itself). Cameras (original: WIA) not yet ⚠︎.
[[nodiscard]] std::optional<QImage> scanImage(QWidget* parent);

/// FILE-06: Desktop save dialog via the xdg desktop portal (under GNOME the GTK4 dialog
/// with bookmarks, network drives and search). The format names appear there in full, i.e.
/// including "(*.dds)". `std::nullopt` if no portal answers (then Qt's own way); empty path
/// on cancel.
struct SaveFileChoice {
    QString path;
    int filterIndex = -1;
};
struct SaveFileFilter {
    QString name;          ///< complete, as displayed (e.g. "DirectDraw Surface (DDS) (*.dds)")
    QStringList extensions; ///< without dot, the first one is the default extension
};
[[nodiscard]] std::optional<SaveFileChoice> portalSaveFile(QWidget* parent, const QString& title, const QString& folder,
                                                           const QString& name, const QList<SaveFileFilter>& filters,
                                                           int current);

/// Adjust the extension after the format choice: if the user picked a different format in the dialog than
/// was suggested, a known foreign extension is swapped (Untitled.pdn → Untitled.dds);
/// if a known extension is missing, the one of the chosen format is added. A self-typed matching
/// extension stays.
[[nodiscard]] QString adjustSaveExtension(const QString& path, const QList<SaveFileFilter>& filters, int chosen,
                                          int initial);

} // namespace zen::ui
