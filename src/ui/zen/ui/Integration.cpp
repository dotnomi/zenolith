// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Compositor.h>
#include <zen/core/Document.h>
#include <zen/ui/Dialogs.h>
#include <zen/ui/Integration.h>

#include <QComboBox>
#include <QDir>
#include <QFormLayout>
#include <QImage>
#include <QLabel>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace zen::ui {

// --- Single instance -------------------------------------------------------------------------

namespace {

QString runtimeDir() {
    QString dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (dir.isEmpty()) {
        dir = QDir::tempPath();
    }
    return dir;
}

} // namespace

SingleInstance::SingleInstance(const QString& key, QObject* parent)
    : QObject(parent), m_name(QDir(runtimeDir()).filePath(key + QStringLiteral(".sock"))) {}

SingleInstance::~SingleInstance() = default;

bool SingleInstance::forward(const QStringList& files) const {
    QLocalSocket socket;
    socket.connectToServer(m_name);
    if (!socket.waitForConnected(500)) {
        return false;
    }
    QStringList absolute;
    for (const QString& f : files) {
        absolute << QDir::current().absoluteFilePath(f);
    }
    // One path per line; the empty list only brings the window to the front.
    const QByteArray payload = absolute.join(u'\n').toUtf8() + "\n\n";
    socket.write(payload);
    if (!socket.waitForBytesWritten(1000)) {
        return false;
    }
    // Wait for confirmation so that the running program has surely taken over.
    if (!socket.waitForReadyRead(2000)) {
        return false;
    }
    return socket.readAll().startsWith("ok");
}

bool SingleInstance::listen() {
    if (m_server) {
        return true;
    }
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server->listen(m_name)) {
        // Orphaned socket of a crashed program: remove it and try again.
        QLocalServer::removeServer(m_name);
        if (!m_server->listen(m_name)) {
            return false;
        }
    }
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket* socket = m_server->nextPendingConnection()) {
            auto buffer = std::make_shared<QByteArray>();
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, this, [this, socket, buffer] {
                buffer->append(socket->readAll());
                if (!buffer->endsWith("\n\n") && *buffer != "\n\n") {
                    return;
                }
                QStringList files;
                for (const QByteArray& line : buffer->split('\n')) {
                    if (!line.isEmpty()) {
                        files << QString::fromUtf8(line);
                    }
                }
                buffer->clear();
                socket->write("ok\n");
                socket->flush();
                emit filesRequested(files);
            });
        }
    });
    return true;
}

// --- Printing --------------------------------------------------------------------------------

void printDocument(QWidget* parent, const core::Document& document, const QString& title) {
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(title);
    QPrintDialog dialog(&printer, parent);
    dialog.setWindowTitle(QStringLiteral("Print"));
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    if (!printTo(printer, document)) {
        showMessage(parent, QStringLiteral("Print"), QStringLiteral("The printer could not be reached."),
                    {QStringLiteral("OK")});
    }
}

bool printTo(QPrinter& printer, const core::Document& document) {
    const core::Size size = document.size();
    const std::vector<core::ColorBgra> pixels = core::flatten(document);
    QImage image(size.width, size.height, QImage::Format_ARGB32);
    for (int y = 0; y < size.height; ++y) {
        auto* line = reinterpret_cast<std::uint32_t*>(image.scanLine(y));
        for (int x = 0; x < size.width; ++x) {
            const core::ColorBgra& c = pixels[std::size_t(y) * std::size_t(size.width) + std::size_t(x)];
            line[x] = (std::uint32_t(c.a) << 24) | (std::uint32_t(c.r) << 16) | (std::uint32_t(c.g) << 8) | c.b;
        }
    }
    QPainter painter;
    if (!painter.begin(&printer)) {
        return false;
    }
    const QRectF page = printer.pageLayout().paintRectPixels(printer.resolution());
    // Size by image resolution; fit images that are too large into the page.
    const double dpiX = document.dpiX() > 0 ? document.dpiX() : 96.0;
    const double dpiY = document.dpiY() > 0 ? document.dpiY() : 96.0;
    QSizeF target(size.width / dpiX * printer.resolution(), size.height / dpiY * printer.resolution());
    const double fit = std::min({1.0, page.width() / target.width(), page.height() / target.height()});
    target *= fit;
    const QRectF rect(QPointF((page.width() - target.width()) / 2, (page.height() - target.height()) / 2), target);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(rect, image);
    return painter.end();
}

// --- Scanning --------------------------------------------------------------------------------

namespace {

QString scanimageProgram() {
    const QString overridden = qEnvironmentVariable("ZEN_SCANIMAGE");
    if (!overridden.isEmpty()) {
        return overridden;
    }
    return QStandardPaths::findExecutable(QStringLiteral("scanimage"));
}

class ScanDialog : public ModernDialog {
public:
    ScanDialog(const QString& program, QWidget* parent)
        : ModernDialog(QStringLiteral("From Scanner or Camera"), parent), m_program(program),
          m_devices(new QComboBox(this)), m_resolution(new QComboBox(this)), m_mode(new QComboBox(this)),
          m_status(new QLabel(this)) {
        setObjectName(QStringLiteral("scanDialog"));
        setSubtitle(QStringLiteral("Acquire an image via SANE"));
        auto* form = new QFormLayout;
        form->addRow(QStringLiteral("Device:"), m_devices);
        form->addRow(QStringLiteral("Resolution:"), m_resolution);
        form->addRow(QStringLiteral("Color mode:"), m_mode);
        contentLayout()->addLayout(form);
        contentLayout()->addWidget(m_status);
        m_status->setProperty("role", "secondary");
        m_status->setWordWrap(true);
        for (int dpi : {75, 150, 300, 600}) {
            m_resolution->addItem(QStringLiteral("%1 dpi").arg(dpi), dpi);
        }
        m_resolution->setCurrentIndex(1);
        m_mode->addItem(QStringLiteral("Color"), QStringLiteral("Color"));
        m_mode->addItem(QStringLiteral("Grayscale"), QStringLiteral("Gray"));
        m_mode->addItem(QStringLiteral("Black and White"), QStringLiteral("Lineart"));
        m_devices->setMinimumWidth(320);
        m_scan = addButton(QStringLiteral("Scan"), true, kKeepOpen);
        m_cancel = addButton(QStringLiteral("Cancel"), false, kKeepOpen);
        connect(m_scan, &QPushButton::clicked, this, [this] { startScan(); });
        connect(m_cancel, &QPushButton::clicked, this, [this] {
            if (m_process && m_process->state() != QProcess::NotRunning) {
                m_process->kill();
                return;
            }
            reject();
        });
        listDevices();
    }

    [[nodiscard]] const QImage& image() const { return m_image; }

private:
    void setBusy(bool busy, const QString& text) {
        m_scan->setEnabled(!busy && m_devices->count() > 0);
        m_devices->setEnabled(!busy);
        m_resolution->setEnabled(!busy);
        m_mode->setEnabled(!busy);
        m_status->setText(text);
    }

    void listDevices() {
        m_devices->clear();
        setBusy(true, QStringLiteral("Searching for devices…"));
        m_process = new QProcess(this);
        connect(m_process, &QProcess::finished, this, [this, process = m_process](int code) {
            const QString out = QString::fromUtf8(process->readAllStandardOutput());
            process->deleteLater();
            m_process = nullptr;
            for (const QString& line : out.split(u'\n', Qt::SkipEmptyParts)) {
                const QStringList parts = line.split(u'\t');
                if (parts.size() == 2) {
                    m_devices->addItem(parts[1].trimmed(), parts[0]);
                }
            }
            if (m_devices->count() == 0) {
                setBusy(false, code == 0 ? QStringLiteral("No scanner was found.")
                                         : QStringLiteral("The device search failed."));
                m_scan->setEnabled(false);
                return;
            }
            setBusy(false, QString());
        });
        m_process->start(m_program, {QStringLiteral("-f"), QStringLiteral("%d\t%v %m%n")});
    }

    void startScan() {
        setBusy(true, QStringLiteral("Scanning…"));
        m_process = new QProcess(this);
        connect(m_process, &QProcess::finished, this, [this, process = m_process](int code, QProcess::ExitStatus status) {
            const QByteArray output = process->readAllStandardOutput();
            const QString error = QString::fromUtf8(process->readAllStandardError()).trimmed();
            process->deleteLater();
            m_process = nullptr;
            if (status != QProcess::NormalExit) {
                setBusy(false, QStringLiteral("The scan was cancelled."));
                return;
            }
            QImage image;
            if (code != 0 || !image.loadFromData(output, "PNG")) {
                setBusy(false, QStringLiteral("Scanning failed. %1").arg(error.section(u'\n', -1)));
                return;
            }
            m_image = image;
            accept();
        });
        m_process->start(m_program, {QStringLiteral("-d"), m_devices->currentData().toString(),
                                     QStringLiteral("--format=png"),
                                     QStringLiteral("--resolution"), m_resolution->currentData().toString(),
                                     QStringLiteral("--mode"), m_mode->currentData().toString()});
    }

    QString m_program;
    QComboBox* m_devices;
    QComboBox* m_resolution;
    QComboBox* m_mode;
    QLabel* m_status;
    QPushButton* m_scan = nullptr;
    QPushButton* m_cancel = nullptr;
    QProcess* m_process = nullptr;
    QImage m_image;
};

} // namespace

std::optional<QImage> scanImage(QWidget* parent) {
    const QString program = scanimageProgram();
    if (program.isEmpty()) {
        showMessage(parent, QStringLiteral("From Scanner or Camera"),
                    QStringLiteral("Scanning requires SANE (program “scanimage”, package “sane-utils”)."),
                    {QStringLiteral("OK")});
        return std::nullopt;
    }
    ScanDialog dialog(program, parent);
    if (dialog.exec() != QDialog::Accepted || dialog.image().isNull()) {
        return std::nullopt;
    }
    return dialog.image();
}

} // namespace zen::ui
