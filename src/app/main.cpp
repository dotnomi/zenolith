// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/io/FileAccess.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/io/Thumbnail.h>
#include <zen/plugins/PluginManager.h>
#include <zen/render/CanvasView.h>
#include <zen/ui/BuildInfo.h>
#include <zen/ui/CrashReport.h>
#include <zen/ui/DesktopIntegration.h>
#include <zen/ui/Integration.h>
#include <zen/ui/Language.h>
#include <zen/ui/MainWindow.h>
#include <zen/ui/Settings.h>
#include <zen/ui/Shell.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>
#include <zen/ui/Translate.h>

#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

using zen::ui::tx;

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

/// LNX-02: `--thumbnail <input> <output.png> <size>` for the file manager's thumbnailer.
/// Runs without a display and without the Qt GUI.
int runThumbnailer(int argc, char* argv[]) {
    if (argc != 5) {
        std::fprintf(stderr, "Usage: %s --thumbnail <input> <output.png> <size>\n", argv[0]);
        return 2;
    }
    try {
        const zen::io::FileTypeRegistry registry = zen::io::FileTypeRegistry::createDefault();
        const int size = std::atoi(argv[4]);
        const zen::io::Bytes png = zen::io::renderThumbnail(registry, argv[2], size > 0 ? size : 256);
        zen::io::writeFileAtomic(argv[3], png);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s: %s\n", argv[2], e.what());
        return 1;
    }
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc >= 2 && std::strcmp(argv[1], "--thumbnail") == 0) {
        return runThumbnailer(argc, argv);
    }
    // Answerable without a display (package checks, CI): before the GUI starts.
    if (argc == 2 && (std::strcmp(argv[1], "--version") == 0 || std::strcmp(argv[1], "-v") == 0)) {
        std::printf("%s %s\n", zen::ui::build::kProjectName, zen::ui::build::kVersion);
        return 0;
    }
    QApplication app(argc, argv);
    // Folders and settings use the technical name (~/.config/zenolith/…); build::kProjectName is
    // what is displayed everywhere.
    QApplication::setApplicationName(QString::fromUtf8(zen::ui::build::kTechnicalName));
    QApplication::setApplicationVersion(QString::fromUtf8(zen::ui::build::kVersion));
    QApplication::setDesktopFileName(QString::fromUtf8(zen::ui::build::kAppId));
    QApplication::setWindowIcon(zen::ui::appIcon());
    // Set the language before any text; ZEN_LANGUAGE overrides the setting (tests, screenshots)
    const QString language = qEnvironmentVariableIsSet("ZEN_LANGUAGE") ? qEnvironmentVariable("ZEN_LANGUAGE")
                                                                       : zen::ui::AppSettings::load().language;
    zen::ui::installLanguage(language);
    zen::ui::refreshDesktopIntegration(); // portable file moved/replaced → update the registration

    QCommandLineParser parser;
    parser.setApplicationDescription(tx("Free image editing for Linux."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("files"), tx("Images to open."),
                                 tx("[files…]"));
    const QCommandLineOption themeOption(QStringLiteral("theme"),
                                         tx("Appearance: light, dark or system (default: from the settings)."),
                                         QStringLiteral("theme"), QStringLiteral("system"));
    const QCommandLineOption systemTitleBarOption(
        QStringLiteral("system-titlebar"), tx("Use the system title bar instead of the built-in one."));
    const QCommandLineOption screenshotOption(QStringLiteral("screenshot"),
                                              tx("Save a screenshot of the window and quit."),
                                              QStringLiteral("file"));
    const QCommandLineOption sizeOption(QStringLiteral("size"), tx("Window size, e.g. 1440x900."),
                                        tx("WxH"));
    const QCommandLineOption zoomOption(QStringLiteral("zoom"), tx("Initial zoom in percent."),
                                        QStringLiteral("percent"));
    const QCommandLineOption newInstanceOption(
        QStringLiteral("new-instance"), tx("Always start a new program window."));
    const QCommandLineOption noPluginsOption(QStringLiteral("no-plugins"), tx("Start without loading plugins."));
    const QCommandLineOption pluginDevOption(
        QStringLiteral("plugin-dev"), tx("For plugin developers: log debug messages of plugins and every call of deprecated API."));
    // SHELL-16: started by the crash handler; --crash-test crashes on purpose (tests)
    QCommandLineOption crashReportOption(QStringLiteral("crash-report"), QStringLiteral("Show a crash report."),
                                         QStringLiteral("file"));
    QCommandLineOption crashTestOption(QStringLiteral("crash-test"), QStringLiteral("Crash on purpose."),
                                       QStringLiteral("kind"));
    crashReportOption.setFlags(QCommandLineOption::HiddenFromHelp);
    crashTestOption.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOptions({themeOption, systemTitleBarOption, screenshotOption, sizeOption, zoomOption, newInstanceOption,
                       noPluginsOption, pluginDevOption, crashReportOption, crashTestOption});
    parser.process(app);
    const bool crashReport = parser.isSet(crashReportOption);
    if (!crashReport) {
        zen::ui::crash::install();
    }

    // Color scheme from the settings; --theme light/dark overrides it.
    const QString theme = parser.value(themeOption).toLower();
    zen::ui::AppSettings appearance = zen::ui::AppSettings::load();
    if (theme == QLatin1String("light")) {
        appearance.colorScheme = zen::ui::ColorScheme::Light;
    } else if (theme == QLatin1String("dark")) {
        appearance.colorScheme = zen::ui::ColorScheme::Dark;
    }
    const zen::ui::ResolvedTheme resolved = zen::ui::resolveTheme(
        appearance.colorScheme, appearance.accent,
        zen::ui::followsSystem(appearance) ? zen::ui::querySystemAppearance() : zen::ui::SystemAppearance{});
    zen::ui::Theme::setSystemTitleBar(parser.isSet(systemTitleBarOption));
    zen::ui::Theme::apply(resolved.kind, resolved.accent);
    zen::ui::installAccessibleNameFallback();
    if (crashReport) {
        return zen::ui::crash::runReportProcess(parser.value(crashReportOption));
    }

    // SHELL-14: hand files over to an already running instance.
    const bool separate = parser.isSet(newInstanceOption) || parser.isSet(screenshotOption) ||
                          parser.isSet(crashTestOption);
    zen::ui::SingleInstance instance(QString::fromUtf8(zen::ui::build::kAppId));
    if (!separate && instance.forward(parser.positionalArguments())) {
        return 0;
    }

    // Plugins before the window, so that what they add is there from the start.
    zen::plugins::PluginOptions pluginOptions;
    pluginOptions.enabled = !parser.isSet(noPluginsOption) && !parser.isSet(screenshotOption);
    pluginOptions.developer = parser.isSet(pluginDevOption);
    zen::plugins::PluginManager plugins(pluginOptions);
    plugins.loadAll();
    zen::ui::crash::setPlugins(plugins.activeSummary());

    zen::ui::MainWindow::Options options;
    options.clientSideDecorations = !zen::ui::Theme::systemTitleBar();
    zen::ui::MainWindow window(options);
    window.setPlugins(&plugins);
    if (parser.isSet(sizeOption)) {
        const QStringList parts = parser.value(sizeOption).split(u'x');
        if (parts.size() == 2) {
            window.resize(parts[0].toInt(), parts[1].toInt());
        }
    }
    if (!separate) {
        instance.listen();
        QObject::connect(&instance, &zen::ui::SingleInstance::filesRequested, &window, &zen::ui::MainWindow::openFiles);
    }
    window.show();
    for (const QString& file : parser.positionalArguments()) {
        window.openFile(file);
    }
    if (parser.isSet(zoomOption)) {
        const double scale = parser.value(zoomOption).toDouble() / 100.0;
        QTimer::singleShot(100, &window, [&window, scale] { window.canvas()->setScaleCentered(scale); });
    }
    if (parser.isSet(screenshotOption)) {
        scheduleScreenshot(window, parser.value(screenshotOption));
    } else if (parser.isSet(crashTestOption)) {
        const QString kind = parser.value(crashTestOption);
        QTimer::singleShot(300, &window, [kind] { zen::ui::crash::crashForTest(kind); });
    } else {
        QTimer::singleShot(0, &window, [&window] {
            zen::ui::crash::offerPendingReports(&window); // SHELL-16: crashes no report process took
            window.offerRecovery();                       // SHELL-13: offer the recovered images
            window.offerPluginNotices();
            window.startUpdateChecks();                   // ask once, then look for updates
        });
    }
    const int result = QApplication::exec();
    plugins.shutdown();
    if (window.restartRequested()) {
        // The AppImage was replaced by a new version: start it once this program no longer
        // answers as the running instance.
        instance.stop();
        zen::ui::startAppImage(qEnvironmentVariable("APPIMAGE"));
    }
    return result;
}
