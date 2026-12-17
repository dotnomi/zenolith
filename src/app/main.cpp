// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/render/CanvasView.h>
#include <zen/ui/BuildInfo.h>
#include <zen/ui/MainWindow.h>
#include <zen/ui/Theme.h>

#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>

#include <cstdio>

namespace {

/// Waits until the event loop has finished layout and initial zoom, then saves a screenshot
/// of the window and quits the program (for documentation and visual inspection).
void scheduleScreenshot(zen::ui::MainWindow& window, const QString& path) {
    QTimer::singleShot(400, &window, [&window, path] {
        const bool ok = window.grab().save(path);
        std::fprintf(ok ? stdout : stderr, "%s: %s\n", ok ? "Screenshot saved" : "Saving failed",
                     qPrintable(path));
        QApplication::exit(ok ? 0 : 1);
    });
}

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QString::fromUtf8(zen::ui::build::kProjectName));
    QApplication::setApplicationVersion(QString::fromUtf8(zen::ui::build::kVersion));
    QApplication::setDesktopFileName(QString::fromUtf8(zen::ui::build::kAppId));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Free image editing for Linux."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("files"), QStringLiteral("Images to open."),
                                 QStringLiteral("[files…]"));
    const QCommandLineOption themeOption(QStringLiteral("theme"),
                                         QStringLiteral("Appearance: light, dark or system."),
                                         QStringLiteral("theme"), QStringLiteral("system"));
    const QCommandLineOption systemTitleBarOption(
        QStringLiteral("system-titlebar"), QStringLiteral("Use the system title bar instead of the built-in one."));
    const QCommandLineOption screenshotOption(QStringLiteral("screenshot"),
                                              QStringLiteral("Save a screenshot of the window and quit."),
                                              QStringLiteral("file"));
    const QCommandLineOption sizeOption(QStringLiteral("size"), QStringLiteral("Window size, e.g. 1440x900."),
                                        QStringLiteral("WxH"));
    const QCommandLineOption zoomOption(QStringLiteral("zoom"), QStringLiteral("Initial zoom in percent."),
                                        QStringLiteral("percent"));
    parser.addOptions({themeOption, systemTitleBarOption, screenshotOption, sizeOption, zoomOption});
    parser.process(app);

    const QString theme = parser.value(themeOption).toLower();
    zen::ui::ThemeKind kind = zen::ui::Theme::detectSystem();
    if (theme == QLatin1String("light")) {
        kind = zen::ui::ThemeKind::Light;
    } else if (theme == QLatin1String("dark")) {
        kind = zen::ui::ThemeKind::Dark;
    }
    zen::ui::Theme::setSystemTitleBar(parser.isSet(systemTitleBarOption));
    zen::ui::Theme::apply(kind);

    zen::ui::MainWindow::Options options;
    options.clientSideDecorations = !zen::ui::Theme::systemTitleBar();
    zen::ui::MainWindow window(options);
    if (parser.isSet(sizeOption)) {
        const QStringList parts = parser.value(sizeOption).split(u'x');
        if (parts.size() == 2) {
            window.resize(parts[0].toInt(), parts[1].toInt());
        }
    }
    const QStringList files = parser.positionalArguments();
    if (!files.isEmpty()) {
        window.openFile(files.front()); // Multiple documents (tabs) follow in phase 3.
    }
    window.show();
    if (parser.isSet(zoomOption)) {
        const double scale = parser.value(zoomOption).toDouble() / 100.0;
        QTimer::singleShot(100, &window, [&window, scale] { window.canvas()->setScaleCentered(scale); });
    }
    if (parser.isSet(screenshotOption)) {
        scheduleScreenshot(window, parser.value(screenshotOption));
    }
    return QApplication::exec();
}
