// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Compositor.h>
#include <zen/core/Document.h>
#include <zen/ui/Dialogs.h>
#include <zen/ui/Integration.h>
#include <zen/ui/Translate.h>

#include <QColor>
#include <QComboBox>
#include <QDBusArgument>
#include <QDBusMetaType>
#include <QEventLoop>
#include <QFileInfo>
#include <QGuiApplication>
#include <QUrl>
#include <QWidget>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QRandomGenerator>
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

namespace zen::ui::portal {
/// Signature (us): kind 0 = glob pattern, 1 = MIME type
struct FilterCondition {
    uint type = 0;
    QString pattern;
};
/// Signature (sa(us))
struct Filter {
    QString name;
    QList<FilterCondition> conditions;
};
QDBusArgument& operator<<(QDBusArgument& arg, const FilterCondition& c) {
    arg.beginStructure();
    arg << c.type << c.pattern;
    arg.endStructure();
    return arg;
}
const QDBusArgument& operator>>(const QDBusArgument& arg, FilterCondition& c) {
    arg.beginStructure();
    arg >> c.type >> c.pattern;
    arg.endStructure();
    return arg;
}
QDBusArgument& operator<<(QDBusArgument& arg, const Filter& f) {
    arg.beginStructure();
    arg << f.name << f.conditions;
    arg.endStructure();
    return arg;
}
const QDBusArgument& operator>>(const QDBusArgument& arg, Filter& f) {
    arg.beginStructure();
    arg >> f.name >> f.conditions;
    arg.endStructure();
    return arg;
}
} // namespace zen::ui::portal

Q_DECLARE_METATYPE(zen::ui::portal::FilterCondition)
Q_DECLARE_METATYPE(zen::ui::portal::Filter)

namespace zen::ui {

namespace {

/// Wait for the response of a portal request (org.freedesktop.portal.Request.Response).
class PortalRequest : public QObject {
    Q_OBJECT

public:
    PortalRequest(std::function<void(uint, const QVariantMap&)> done, QObject* parent)
        : QObject(parent), m_done(std::move(done)) {}

public slots:
    void onResponse(uint response, const QVariantMap& results) {
        if (m_done) {
            auto done = std::move(m_done);
            m_done = nullptr;
            done(response, results);
        }
        deleteLater();
    }

private:
    std::function<void(uint, const QVariantMap&)> m_done;
};

std::optional<QColor> colorFromPortal(const QVariant& value) {
    if (!value.canConvert<QDBusArgument>()) {
        return std::nullopt;
    }
    const QDBusArgument arg = value.value<QDBusArgument>();
    double r = 0;
    double g = 0;
    double b = 0;
    arg.beginStructure();
    arg >> r >> g >> b;
    arg.endStructure();
    return QColor::fromRgbF(float(r), float(g), float(b));
}

} // namespace

void pickScreenColor(QObject* context, std::function<void(std::optional<QColor>)> done) {
    QDBusConnection bus = QDBusConnection::sessionBus();
    const QString token = QStringLiteral("zenolith%1").arg(QRandomGenerator::global()->generate());
    // The response can arrive before the return value: listen on the expected path beforehand.
    QString sender = bus.baseService().mid(1).replace(u'.', u'_');
    const QString path = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    auto* request = new PortalRequest(
        [done](uint response, const QVariantMap& results) {
            done(response == 0 ? colorFromPortal(results.value(QStringLiteral("color"))) : std::nullopt);
        },
        context);
    bus.connect(QStringLiteral("org.freedesktop.portal.Desktop"), path, QStringLiteral("org.freedesktop.portal.Request"),
                QStringLiteral("Response"), request, SLOT(onResponse(uint, QVariantMap)));
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.portal.Desktop"), QStringLiteral("/org/freedesktop/portal/desktop"),
        QStringLiteral("org.freedesktop.portal.Screenshot"), QStringLiteral("PickColor"));
    call << QString() << QVariantMap{{QStringLiteral("handle_token"), token}};
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), request);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, request, [request](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        if (QDBusPendingReply<QDBusObjectPath>(*w).isError()) {
            request->onResponse(2, {}); // no portal
        }
    });
}

// --- Save dialog via the portal -----------------------------------------------------------------

std::optional<SaveFileChoice> portalSaveFile(QWidget* parent, const QString& title, const QString& folder,
                                             const QString& name, const QList<SaveFileFilter>& filters, int current) {
    static const bool registered = [] {
        qDBusRegisterMetaType<portal::FilterCondition>();
        qDBusRegisterMetaType<QList<portal::FilterCondition>>();
        qDBusRegisterMetaType<portal::Filter>();
        qDBusRegisterMetaType<QList<portal::Filter>>();
        return true;
    }();
    (void)registered;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return std::nullopt;
    }
    QList<portal::Filter> list;
    for (const SaveFileFilter& f : filters) {
        portal::Filter pf{f.name, {}};
        for (const QString& e : f.extensions) {
            pf.conditions.push_back({0, QStringLiteral("*.") + e});
            pf.conditions.push_back({0, QStringLiteral("*.") + e.toUpper()});
        }
        list.push_back(pf);
    }
    const QString token = QStringLiteral("zenolith%1").arg(QRandomGenerator::global()->generate());
    QString sender = bus.baseService().mid(1).replace(u'.', u'_');
    const QString path = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);

    std::optional<SaveFileChoice> result;
    bool finished = false;
    QEventLoop loop;
    auto* request = new PortalRequest(
        [&](uint response, const QVariantMap& results) {
            finished = true;
            if (response == 2 && results.isEmpty()) {
                result = std::nullopt; // portal missing or error: caller uses Qt's dialog
            } else {
                SaveFileChoice choice;
                const QStringList uris = results.value(QStringLiteral("uris")).toStringList();
                if (response == 0 && !uris.isEmpty()) {
                    choice.path = QUrl(uris.front()).toLocalFile();
                    choice.filterIndex = current;
                    const QVariant chosen = results.value(QStringLiteral("current_filter"));
                    if (chosen.canConvert<QDBusArgument>()) {
                        portal::Filter f;
                        chosen.value<QDBusArgument>() >> f;
                        for (int i = 0; i < filters.size(); ++i) {
                            if (filters[i].name == f.name) {
                                choice.filterIndex = i;
                            }
                        }
                    }
                }
                result = choice;
            }
            loop.quit();
        },
        nullptr);
    bus.connect(QStringLiteral("org.freedesktop.portal.Desktop"), path, QStringLiteral("org.freedesktop.portal.Request"),
                QStringLiteral("Response"), request, SLOT(onResponse(uint, QVariantMap)));

    QVariantMap options{{QStringLiteral("handle_token"), token},
                        {QStringLiteral("modal"), true},
                        {QStringLiteral("current_name"), name},
                        {QStringLiteral("filters"), QVariant::fromValue(list)}};
    if (current >= 0 && current < list.size()) {
        options.insert(QStringLiteral("current_filter"), QVariant::fromValue(list[current]));
    }
    if (!folder.isEmpty() && QFileInfo(folder).isDir()) {
        options.insert(QStringLiteral("current_folder"), QByteArray(folder.toUtf8()).append('\0'));
    }
    QString handle;
    if (parent && QGuiApplication::platformName() == QLatin1String("xcb")) {
        handle = QStringLiteral("x11:%1").arg(quintptr(parent->window()->winId()), 0, 16);
    }
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.portal.Desktop"), QStringLiteral("/org/freedesktop/portal/desktop"),
        QStringLiteral("org.freedesktop.portal.FileChooser"), QStringLiteral("SaveFile"));
    call << handle << title << options;
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), request);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, request, [request](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        const QDBusPendingReply<QDBusObjectPath> reply(*w);
        if (reply.isError()) {
            qWarning("Save portal not available (%s), using Qt's dialog", qPrintable(reply.error().message()));
            request->onResponse(2, {});
        }
    });
    if (!finished) {
        // The dialog belongs to another process: Zenolith keeps painting but accepts no input
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    }
    return result;
}

QString adjustSaveExtension(const QString& path, const QList<SaveFileFilter>& filters, int chosen, int initial) {
    if (chosen < 0 || chosen >= filters.size() || filters[chosen].extensions.isEmpty()) {
        return path;
    }
    const QStringList& wanted = filters[chosen].extensions;
    const QFileInfo info(path);
    const QString suffix = info.suffix().toLower();
    if (wanted.contains(suffix)) {
        return path;
    }
    bool known = false;
    for (const SaveFileFilter& f : filters) {
        known = known || f.extensions.contains(suffix);
    }
    if (known && chosen == initial) {
        return path; // self-typed extension of another format with unchanged type: keep it
    }
    QString base = path;
    if (known) {
        base.chop(info.suffix().size() + 1);
    }
    return base + QLatin1Char('.') + wanted.front();
}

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

void SingleInstance::stop() {
    if (m_server) {
        m_server->close();
        delete m_server;
        m_server = nullptr;
    }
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
    dialog.setWindowTitle(tx("Print"));
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    if (!printTo(printer, document)) {
        showMessage(parent, tx("Print"), tx("The printer could not be reached."),
                    {tx("OK")});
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
        : ModernDialog(tx("From Scanner or Camera"), parent), m_program(program),
          m_devices(new QComboBox(this)), m_resolution(new QComboBox(this)), m_mode(new QComboBox(this)),
          m_status(new QLabel(this)) {
        setObjectName(QStringLiteral("scanDialog"));
        setSubtitle(tx("Acquire an image via SANE"));
        auto* form = new QFormLayout;
        form->addRow(tx("Device:"), m_devices);
        form->addRow(tx("Resolution:"), m_resolution);
        form->addRow(tx("Color mode:"), m_mode);
        contentLayout()->addLayout(form);
        contentLayout()->addWidget(m_status);
        m_status->setProperty("role", "secondary");
        m_status->setWordWrap(true);
        for (int dpi : {75, 150, 300, 600}) {
            m_resolution->addItem(tx("%1 dpi").arg(dpi), dpi);
        }
        m_resolution->setCurrentIndex(1);
        m_mode->addItem(tx("Color"), QStringLiteral("Color"));
        m_mode->addItem(tx("Grayscale"), QStringLiteral("Gray"));
        m_mode->addItem(tx("Black and White"), QStringLiteral("Lineart"));
        m_devices->setMinimumWidth(320);
        m_scan = addButton(tx("Scan"), true, kKeepOpen);
        m_cancel = addButton(tx("Cancel"), false, kKeepOpen);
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
        setBusy(true, tx("Searching for devices…"));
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
                setBusy(false, code == 0 ? tx("No scanner was found.")
                                         : tx("The device search failed."));
                m_scan->setEnabled(false);
                return;
            }
            setBusy(false, QString());
        });
        m_process->start(m_program, {QStringLiteral("-f"), QStringLiteral("%d\t%v %m%n")});
    }

    void startScan() {
        setBusy(true, tx("Scanning…"));
        m_process = new QProcess(this);
        connect(m_process, &QProcess::finished, this, [this, process = m_process](int code, QProcess::ExitStatus status) {
            const QByteArray output = process->readAllStandardOutput();
            const QString error = QString::fromUtf8(process->readAllStandardError()).trimmed();
            process->deleteLater();
            m_process = nullptr;
            if (status != QProcess::NormalExit) {
                setBusy(false, tx("The scan was cancelled."));
                return;
            }
            QImage image;
            if (code != 0 || !image.loadFromData(output, "PNG")) {
                setBusy(false, tx("Scanning failed. %1").arg(error.section(u'\n', -1)));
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
        showMessage(parent, tx("From Scanner or Camera"),
                    tx("Scanning requires SANE (program “scanimage”, package “sane-utils”)."),
                    {tx("OK")});
        return std::nullopt;
    }
    ScanDialog dialog(program, parent);
    if (dialog.exec() != QDialog::Accepted || dialog.image().isNull()) {
        return std::nullopt;
    }
    return dialog.image();
}

} // namespace zen::ui

#include "Integration.moc"
