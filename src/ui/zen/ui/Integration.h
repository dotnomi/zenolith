// SPDX-License-Identifier: GPL-3.0-or-later
// Linux desktop integration: single instance, printing, scanning.
#pragma once

#include <QObject>
#include <QStringList>

#include <optional>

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
    [[nodiscard]] QString socketName() const { return m_name; }

signals:
    /// Another start wanted to open these files (empty = only bring to front).
    void filesRequested(const QStringList& files);

private:
    QString m_name;
    QLocalServer* m_server = nullptr;
};

/// FILE-08: system print dialog; the image is placed centered and at most at original size (by
/// resolution) on the page, larger images are fitted ⚠︎ (original: Windows
/// photo printing wizard with layout templates).
void printDocument(QWidget* parent, const core::Document& document, const QString& title);
/// Places the image on the page (without dialog). false = printer not reachable.
bool printTo(QPrinter& printer, const core::Document& document);

/// FILE-04: Scans via SANE (`scanimage`). Returns the image or nothing (cancel; errors are
/// reported by itself). Cameras (original: WIA) not yet ⚠︎.
[[nodiscard]] std::optional<QImage> scanImage(QWidget* parent);

} // namespace zen::ui
