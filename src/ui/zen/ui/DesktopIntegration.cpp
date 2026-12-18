// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/BuildInfo.h>
#include <zen/ui/DesktopIntegration.h>
#include <zen/ui/Translate.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QStringList>

namespace zen::ui {

namespace {

constexpr char kMarker[] = "X-Zenolith-Portable=true";

QString appId() { return QString::fromUtf8(build::kAppId); }

QString defaultDataHome() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
}

struct Target {
    QString resource; ///< template from the package installation
    QString path;     ///< relative to ~/.local/share
};

QList<Target> targets() {
    const QString id = appId();
    return {{QStringLiteral(":/desktop/app.desktop"), QStringLiteral("applications/%1.desktop").arg(id)},
            {QStringLiteral(":/desktop/app.mime.xml"), QStringLiteral("mime/packages/%1.xml").arg(id)},
            {QStringLiteral(":/desktop/app.thumbnailer"), QStringLiteral("thumbnailers/%1.thumbnailer").arg(id)},
            {QStringLiteral(":/desktop/app.svg"), QStringLiteral("icons/hicolor/scalable/apps/%1.svg").arg(id)},
            {QStringLiteral(":/desktop/app-medium.svg"), QStringLiteral("icons/hicolor/48x48/apps/%1.svg").arg(id)},
            {QStringLiteral(":/desktop/app-medium.svg"), QStringLiteral("icons/hicolor/32x32/apps/%1.svg").arg(id)},
            {QStringLiteral(":/desktop/app-small.svg"), QStringLiteral("icons/hicolor/16x16/apps/%1.svg").arg(id)},
            {QStringLiteral(":/desktop/app-small.svg"), QStringLiteral("icons/hicolor/24x24/apps/%1.svg").arg(id)}};
}

/// Path as an argument of an Exec line (Desktop Entry Specification: quotes, escapes).
QString quoteExec(const QString& path) {
    QString escaped;
    for (QChar c : path) {
        if (c == u'"' || c == u'`' || c == u'$' || c == u'\\') {
            escaped += u'\\';
        }
        escaped += c;
    }
    // In desktop files, backslashes are additionally escaped as a string.
    escaped.replace(QStringLiteral("\\"), QStringLiteral("\\\\"));
    return u'"' + escaped + u'"';
}

/// Replaces the program name of the package installation in Exec/TryExec with the portable file.
QByteArray adapt(const QByteArray& text, const QString& executable, bool desktopFile) {
    QStringList lines = QString::fromUtf8(text).split(u'\n');
    const QString exec = quoteExec(executable);
    for (QString& line : lines) {
        if (line.startsWith(QStringLiteral("Exec="))) {
            const qsizetype space = line.indexOf(u' ');
            line = QStringLiteral("Exec=") + exec + (space < 0 ? QString() : line.mid(space));
        } else if (line.startsWith(QStringLiteral("TryExec="))) {
            line = QStringLiteral("TryExec=") + executable;
        }
    }
    if (desktopFile) {
        const qsizetype header = lines.indexOf(QStringLiteral("[Desktop Entry]"));
        lines.insert(header + 1, QString::fromLatin1(kMarker));
        // TryExec hides the entry as soon as the file is missing, and remembers the location.
        if (!lines.contains(QStringLiteral("TryExec=") + executable)) {
            lines.insert(header + 2, QStringLiteral("TryExec=") + executable);
        }
    }
    return lines.join(u'\n').toUtf8();
}

QString execOf(const QString& desktopPath) {
    QFile file(desktopPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    for (const QByteArray& line : file.readAll().split('\n')) {
        if (line.startsWith("TryExec=")) {
            return QString::fromUtf8(line.mid(8));
        }
    }
    return {};
}

/// Refresh the desktop environment's caches; missing tools are not an error.
void runTool(const QString& program, const QStringList& args) {
    if (QStandardPaths::findExecutable(program).isEmpty()) {
        return;
    }
    QProcess process;
    process.start(program, args);
    process.waitForFinished(10000);
}

void refreshCaches(const QString& dataHome, bool makeDefault) {
    runTool(QStringLiteral("update-mime-database"), {dataHome + QStringLiteral("/mime")});
    runTool(QStringLiteral("update-desktop-database"), {dataHome + QStringLiteral("/applications")});
    if (makeDefault) {
        // open .pdn files with this program by default
        runTool(QStringLiteral("xdg-mime"),
                {QStringLiteral("default"), appId() + QStringLiteral(".desktop"), QStringLiteral("image/x-pdn")});
    }
}

} // namespace

QString portableExecutable() {
    for (const char* name : {"ZEN_PORTABLE_FILE", "APPIMAGE"}) {
        const QString path = qEnvironmentVariable(name);
        if (!path.isEmpty() && QFileInfo(path).isFile()) {
            return QFileInfo(path).absoluteFilePath();
        }
    }
    return {};
}

bool desktopIntegrated() {
    QFile file(defaultDataHome() + QStringLiteral("/applications/%1.desktop").arg(appId()));
    return file.open(QIODevice::ReadOnly) && file.readAll().contains(kMarker);
}

QString integrateDesktop(const QString& executable, const QString& dataHome) {
    const QString home = dataHome.isEmpty() ? defaultDataHome() : dataHome;
    if (home.isEmpty()) {
        return tx("No data directory");
    }
    for (const Target& target : targets()) {
        QFile source(target.resource);
        if (!source.open(QIODevice::ReadOnly)) {
            return target.resource;
        }
        QByteArray content = source.readAll();
        const bool desktopFile = target.path.startsWith(QStringLiteral("applications/"));
        if (desktopFile || target.path.startsWith(QStringLiteral("thumbnailers/"))) {
            content = adapt(content, executable, desktopFile);
        }
        const QString path = home + u'/' + target.path;
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
            return QFileInfo(path).absolutePath();
        }
        QFile out(path);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(content) != content.size()) {
            return path;
        }
    }
    if (dataHome.isEmpty()) {
        refreshCaches(home, true);
    }
    return {};
}

QString removeDesktopIntegration(const QString& dataHome) {
    const QString home = dataHome.isEmpty() ? defaultDataHome() : dataHome;
    QFile desktop(home + QStringLiteral("/applications/%1.desktop").arg(appId()));
    if (desktop.open(QIODevice::ReadOnly) && !desktop.readAll().contains(kMarker)) {
        return {}; // foreign file (e.g. created by hand): do not touch
    }
    desktop.close();
    for (const Target& target : targets()) {
        const QString path = home + u'/' + target.path;
        if (QFile::exists(path) && !QFile::remove(path)) {
            return path;
        }
    }
    if (dataHome.isEmpty()) {
        refreshCaches(home, false);
    }
    return {};
}

void refreshDesktopIntegration() {
    const QString executable = portableExecutable();
    if (executable.isEmpty() || !desktopIntegrated()) {
        return;
    }
    const QString desktop = defaultDataHome() + QStringLiteral("/applications/%1.desktop").arg(appId());
    if (execOf(desktop) != executable) {
        (void)integrateDesktop(executable);
    }
}

} // namespace zen::ui
