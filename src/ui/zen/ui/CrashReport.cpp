// SPDX-License-Identifier: GPL-3.0-or-later
#include "zen/ui/CrashReport.h"

#include "zen/ui/BuildInfo.h"
#include "zen/ui/Dialogs.h"
#include "zen/ui/DisplayProfile.h"
#include "zen/ui/Settings.h"
#include "zen/ui/SettingsDialog.h"
#include "zen/ui/Translate.h"
#include <zen/plugins/PluginManager.h>

#include <QApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScreen>
#include <QTime>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

#include <zlib.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <stdexcept>

#include <elf.h>
#include <execinfo.h>
#include <fcntl.h>
#include <link.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__SANITIZE_ADDRESS__)
#define ZEN_CRASH_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define ZEN_CRASH_ASAN 1
#endif
#endif

namespace zen::ui::crash {

namespace {

// --- State for the signal handler --------------------------------------------------------------
// Everything the handler writes is prepared beforehand: in a crashed process only
// async-signal-safe functions are allowed (open, write, fork, execv …), no memory allocation.

constexpr int kSlotSize = 240;
constexpr int kActionSlots = 100;
constexpr int kLogSlots = 50;
constexpr int kPathSize = 4096;

struct Ring {
    char lines[kActionSlots][kSlotSize];
    std::atomic<unsigned> count{0};
    int size = kActionSlots;
};

Ring g_actions;
Ring g_log;
char g_header[4096];
std::size_t g_headerLength = 0; ///< end of the fixed part, before the plugin list
char g_reason[1024];
char g_directory[kPathSize];
char g_program[kPathSize];
std::atomic<bool> g_inside{false};
bool g_installed = false;
QtMessageHandler g_previousHandler = nullptr;
alignas(16) char g_alternateStack[64 * 1024];

constexpr int kSignals[] = {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL};

/// Marks text of the report, which stays English (tools/scripts/update_translations.py skips it).
constexpr const char* english(const char* text) { return text; }

void copyText(char* target, std::size_t size, const QByteArray& text) {
    const std::size_t n = std::min(size - 1, static_cast<std::size_t>(text.size()));
    std::memcpy(target, text.constData(), n);
    target[n] = '\0';
}

void push(Ring& ring, const QString& text) {
    const unsigned index = ring.count.load(std::memory_order_relaxed) % static_cast<unsigned>(ring.size);
    QByteArray line = text.toUtf8();
    line.replace('\n', ' ');
    copyText(ring.lines[index], kSlotSize, line);
    ring.count.fetch_add(1, std::memory_order_release);
}

void put(int fd, const char* text) {
    std::size_t left = std::strlen(text);
    while (left > 0) {
        const ssize_t written = ::write(fd, text, left);
        if (written <= 0) {
            return;
        }
        text += written;
        left -= static_cast<std::size_t>(written);
    }
}

void putNumber(int fd, unsigned long value, int base) {
    char digits[32];
    int i = 31;
    digits[i] = '\0';
    do {
        digits[--i] = "0123456789abcdef"[value % static_cast<unsigned long>(base)];
        value /= static_cast<unsigned long>(base);
    } while (value != 0 && i > 0);
    put(fd, digits + i);
}

void putRing(int fd, const Ring& ring) {
    const unsigned count = ring.count.load(std::memory_order_acquire);
    const unsigned size = static_cast<unsigned>(ring.size);
    for (unsigned i = count > size ? count - size : 0; i < count; ++i) {
        put(fd, ring.lines[i % size]);
        put(fd, "\n");
    }
}

const char* signalText(int sig) {
    switch (sig) {
    case SIGSEGV: return english("SIGSEGV (segmentation fault)");
    case SIGABRT: return english("SIGABRT (aborted)");
    case SIGBUS: return english("SIGBUS (bus error)");
    case SIGFPE: return english("SIGFPE (arithmetic error)");
    case SIGILL: return english("SIGILL (illegal instruction)");
    default: return english("unknown signal");
    }
}

/// Builds "<dir>/crash-<seconds>-<pid>.txt" without allocating.
void crashFilePath(char* path) {
    path[0] = '\0';
    std::size_t n = std::strlen(g_directory);
    std::memcpy(path, g_directory, n);
    auto append = [&](const char* text) {
        const std::size_t len = std::strlen(text);
        if (n + len < kPathSize - 1) {
            std::memcpy(path + n, text, len);
            n += len;
        }
    };
    auto appendNumber = [&](unsigned long value) {
        char digits[32];
        int i = 31;
        digits[i] = '\0';
        do {
            digits[--i] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value != 0 && i > 0);
        append(digits + i);
    };
    append("/crash-");
    appendNumber(static_cast<unsigned long>(::time(nullptr)));
    append("-");
    appendNumber(static_cast<unsigned long>(::getpid()));
    append(".txt");
    path[n] = '\0';
}

void startReportProcess(const char* crashFile) {
    const pid_t pid = ::fork();
    if (pid != 0) {
        return;
    }
    // Child: no handlers and no blocked signals of the crashed process
    for (const int sig : kSignals) {
        ::signal(sig, SIG_DFL);
    }
    sigset_t none;
    ::sigemptyset(&none);
    ::sigprocmask(SIG_SETMASK, &none, nullptr);
    ::setsid();
    char option[] = "--crash-report";
    char* argv[] = {g_program, option, const_cast<char*>(crashFile), nullptr};
    ::execv(g_program, argv);
    ::_exit(127);
}

void onSignal(int sig, siginfo_t* info, void* /*context*/) {
    if (g_inside.exchange(true)) {
        ::_exit(128 + sig); // crashed again while writing the report
    }
    char path[kPathSize];
    crashFilePath(path);
    const int fd = ::open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd >= 0) {
        put(fd, g_header);
        put(fd, "error: ");
        put(fd, signalText(sig));
        put(fd, "\n");
        if (sig != SIGABRT && info) {
            put(fd, "address: 0x");
            putNumber(fd, reinterpret_cast<unsigned long>(info->si_addr), 16);
            put(fd, "\n");
        }
        if (g_reason[0] != '\0') {
            put(fd, "reason: ");
            put(fd, g_reason);
            put(fd, "\n");
        }
        put(fd, "\n[stack]\n");
        void* frames[64];
        const int count = ::backtrace(frames, 64);
        ::backtrace_symbols_fd(frames, count, fd);
        put(fd, "\n[actions]\n");
        putRing(fd, g_actions);
        put(fd, "\n[log]\n");
        putRing(fd, g_log);
        ::close(fd);
        startReportProcess(path);
    }
    ::signal(sig, SIG_DFL);
    ::raise(sig);
}

void onTerminate() {
    QByteArray reason = english("std::terminate without an exception");
    if (const std::exception_ptr current = std::current_exception()) {
        try {
            std::rethrow_exception(current);
        } catch (const std::exception& e) {
            reason = QByteArray(english("uncaught exception: ")) + e.what();
        } catch (...) {
            reason = english("uncaught exception of unknown type");
        }
    }
    copyText(g_reason, sizeof g_reason, reason);
    std::abort();
}

void onMessage(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    if (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg) {
        static const char* const names[] = {"debug", "warning", "critical", "fatal", "info"};
        push(g_log, QStringLiteral("%1 %2: %3")
                        .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")),
                             QLatin1String(names[type]), message));
    }
    if (type == QtFatalMsg) {
        copyText(g_reason, sizeof g_reason, QByteArray("qFatal: ") + message.toUtf8());
    }
    if (g_previousHandler) {
        g_previousHandler(type, context, message);
    }
}

/// Build ID of the program (GNU note), to match a stack trace with the debug symbols later.
QByteArray programBuildId() {
    QByteArray id;
    ::dl_iterate_phdr(
        [](dl_phdr_info* info, std::size_t, void* data) -> int {
            auto* result = static_cast<QByteArray*>(data);
            for (int i = 0; i < info->dlpi_phnum; ++i) {
                const ElfW(Phdr)& header = info->dlpi_phdr[i];
                if (header.p_type != PT_NOTE) {
                    continue;
                }
                const char* note = reinterpret_cast<const char*>(info->dlpi_addr + header.p_vaddr);
                const char* end = note + header.p_memsz;
                while (note + sizeof(ElfW(Nhdr)) <= end) {
                    const auto* n = reinterpret_cast<const ElfW(Nhdr)*>(note);
                    const char* name = note + sizeof(ElfW(Nhdr));
                    const char* desc = name + ((n->n_namesz + 3) & ~3u);
                    if (n->n_type == NT_GNU_BUILD_ID && n->n_namesz == 4 && std::memcmp(name, "GNU", 4) == 0) {
                        *result = QByteArray(desc, static_cast<int>(n->n_descsz)).toHex();
                        return 1;
                    }
                    note = desc + ((n->n_descsz + 3) & ~3u);
                }
            }
            return 1; // the first entry is the program itself
        },
        &id);
    return id;
}

// --- Report ------------------------------------------------------------------------------------

QString homeToTilde(QString text) {
    const QString home = QDir::homePath();
    if (home.size() > 1) {
        text.replace(home, QStringLiteral("~"));
    }
    return text;
}

/// User files must not appear in a public issue: paths in the home folder and on removable media
/// become <path>. Program and library paths (/usr, /opt, the AppImage mount) stay.
QString hidePaths(QString text) {
    static const QRegularExpression paths(
        QStringLiteral(R"((?:~|/home|/tmp|/media|/mnt|/run/media|/srv)/[^\s'"`),;]*)"));
    return text.replace(paths, QStringLiteral("<path>"));
}

QString systemDescription() {
    SettingsDialog::Hooks hooks;
    const DisplayProfile display = displayProfileFor(QGuiApplication::primaryScreen());
    hooks.displayProfile = [display] { return display; };
    const SettingsDialog dialog(AppSettings::load(), hooks, nullptr);
    // The folder Zenolith was started from can name the user's own folders: hide it like the
    // paths in the log. The application directory stays (/usr/bin, the AppImage mount, …).
    QStringList lines = homeToTilde(dialog.diagnosticsText()).split(u'\n');
    for (QString& line : lines) {
        if (line.startsWith(QLatin1String("Current directory\t"))) {
            line = hidePaths(line);
        }
    }
    return lines.join(u'\n');
}

void writeLe(QByteArray& out, quint32 value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out.append(static_cast<char>((value >> (8 * i)) & 0xff));
    }
}

/// Minimal zip writer (deflate, UTF-8 names), enough for a few text files.
QByteArray zip(const QList<QPair<QString, QByteArray>>& files, const QDateTime& time) {
    const QDate d = time.date();
    const QTime t = time.time();
    const auto dosTime = static_cast<quint32>((t.hour() << 11) | (t.minute() << 5) | (t.second() / 2));
    const auto dosDate = static_cast<quint32>(((std::max(d.year(), 1980) - 1980) << 9) | (d.month() << 5) | d.day());
    QByteArray out;
    QByteArray central;
    for (const auto& [name, data] : files) {
        const QByteArray fileName = name.toUtf8();
        const auto crc = static_cast<quint32>(::crc32(0, reinterpret_cast<const Bytef*>(data.constData()),
                                                      static_cast<uInt>(data.size())));
        QByteArray packed(static_cast<int>(::compressBound(static_cast<uLong>(data.size()))) + 64, '\0');
        z_stream stream{};
        ::deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY);
        stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.constData()));
        stream.avail_in = static_cast<uInt>(data.size());
        stream.next_out = reinterpret_cast<Bytef*>(packed.data());
        stream.avail_out = static_cast<uInt>(packed.size());
        ::deflate(&stream, Z_FINISH);
        packed.resize(static_cast<int>(stream.total_out));
        ::deflateEnd(&stream);

        const auto offset = static_cast<quint32>(out.size());
        auto fields = [&](QByteArray& target) {
            writeLe(target, 20, 2);     // version needed
            writeLe(target, 0x0800, 2); // UTF-8 names
            writeLe(target, 8, 2);      // deflate
            writeLe(target, dosTime, 2);
            writeLe(target, dosDate, 2);
            writeLe(target, crc, 4);
            writeLe(target, static_cast<quint32>(packed.size()), 4);
            writeLe(target, static_cast<quint32>(data.size()), 4);
            writeLe(target, static_cast<quint32>(fileName.size()), 2);
            writeLe(target, 0, 2); // extra
        };
        writeLe(out, 0x04034b50, 4);
        fields(out);
        out += fileName;
        out += packed;

        writeLe(central, 0x02014b50, 4);
        writeLe(central, 0x031e, 2); // made by Unix, zip 3.0
        fields(central);
        writeLe(central, 0, 2);               // comment
        writeLe(central, 0, 2);               // disk
        writeLe(central, 0, 2);               // internal attributes
        writeLe(central, 0100644u << 16, 4); // -rw-r--r--
        writeLe(central, offset, 4);
        central += fileName;
    }
    const auto centralOffset = static_cast<quint32>(out.size());
    out += central;
    writeLe(out, 0x06054b50, 4);
    writeLe(out, 0, 2);
    writeLe(out, 0, 2);
    writeLe(out, static_cast<quint32>(files.size()), 2);
    writeLe(out, static_cast<quint32>(files.size()), 2);
    writeLe(out, static_cast<quint32>(central.size()), 4);
    writeLe(out, centralOffset, 4);
    writeLe(out, 0, 2);
    return out;
}

void keepNewestZips(const QString& directory, int keep) {
    QDir dir(directory);
    const QStringList zips = dir.entryList({QStringLiteral("zenolith-crash-*.zip")}, QDir::Files, QDir::Name | QDir::Reversed);
    for (int i = keep; i < zips.size(); ++i) {
        dir.remove(zips[i]);
    }
}

/// Shows the zip selected in the file manager, otherwise opens its folder.
void showInFileManager(const QString& file) {
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.FileManager1"), QStringLiteral("/org/freedesktop/FileManager1"),
        QStringLiteral("org.freedesktop.FileManager1"), QStringLiteral("ShowItems"));
    call << QStringList{QUrl::fromLocalFile(file).toString()} << QString();
    const QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 3000);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(file).absolutePath()));
    }
}

class CrashDialog : public ModernDialog {
public:
    CrashDialog(const Report& report, QWidget* parent)
        : ModernDialog(tx("%1 closed unexpectedly").arg(QString::fromUtf8(build::kProjectName)), parent) {
        setSubtitle(report.error);
        const QString name = QString::fromUtf8(build::kProjectName);
        auto* v = contentLayout();
        auto addText = [&](const QString& text) {
            auto* label = new QLabel(text, this);
            label->setWordWrap(true);
            v->addWidget(label);
        };
        addText(tx("Sorry, %1 stopped because of an error. A report was saved on your computer; nothing has been sent.")
                    .arg(name));
        addText(report.zipPath.isEmpty()
                    ? tx("The report file could not be written. You can still report the crash; the issue is filled in with the details below.")
                    : tx("“Report on GitHub” opens a prefilled issue in your browser and shows the report file. Drag the file into the issue to attach it. You need a GitHub account."));
        addText(tx("If you had unsaved images, %1 offers to recover them at the next start.").arg(name));

        auto* details = new QPlainTextEdit(this);
        details->setObjectName(QStringLiteral("crashReportDetails"));
        details->setReadOnly(true);
        details->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        details->setPlainText(QStringLiteral("== report.txt ==\n%1\n== actions.txt ==\n%2\n== log.txt ==\n%3\n== system.txt ==\n%4")
                                  .arg(report.reportText, report.actionsText, report.logText, report.systemText));
        details->setMinimumHeight(260);
        details->setVisible(false);
        details->setAccessibleName(tx("Report contents"));
        auto* toggle = new QPushButton(tx("Show what the report contains"), this);
        toggle->setFlat(true);
        toggle->setCheckable(true);
        connect(toggle, &QPushButton::toggled, this, [this, toggle, details](bool on) {
            details->setVisible(on);
            toggle->setText(on ? tx("Hide what the report contains") : tx("Show what the report contains"));
            adjustSize();
        });
        v->addWidget(toggle, 0, Qt::AlignLeft);
        v->addWidget(details);
        setMinimumWidth(560);

        addButton(tx("Close"), false, QDialog::Rejected);
        QPushButton* reportButton = addButton(tx("Report on GitHub"), true, kKeepOpen);
        connect(reportButton, &QPushButton::clicked, this, [report] {
            QDesktopServices::openUrl(QUrl(issueUrl(report)));
            if (!report.zipPath.isEmpty()) {
                showInFileManager(report.zipPath);
            }
        });
    }
};

} // namespace

// --- Public functions ----------------------------------------------------------------------------

QString crashDirectory() {
    const QString overridden = qEnvironmentVariable("ZEN_CRASH_DIR");
    if (!overridden.isEmpty()) {
        return overridden;
    }
    QString state = qEnvironmentVariable("XDG_STATE_HOME");
    if (state.isEmpty() || QDir::isRelativePath(state)) {
        state = QDir::homePath() + QStringLiteral("/.local/state");
    }
    return state + u'/' + QString::fromUtf8(build::kTechnicalName) + QStringLiteral("/crashes");
}

void install() {
#ifdef ZEN_CRASH_ASAN
    const bool sanitizer = true; // AddressSanitizer reports crashes itself
#else
    const bool sanitizer = false;
#endif
    if (g_installed || sanitizer) {
        return;
    }
    const QString directory = crashDirectory();
    QDir().mkpath(directory);
    copyText(g_directory, sizeof g_directory, QFile::encodeName(directory));
    // An AppImage is mounted only while it runs: start the report from the AppImage file itself.
    const QByteArray appImage = qgetenv("APPIMAGE");
    const QByteArray program = !appImage.isEmpty() ? appImage
                                                   : QFile::encodeName(QFileInfo(QStringLiteral("/proc/self/exe")).symLinkTarget());
    copyText(g_program, sizeof g_program, program);
    const QByteArray header = QStringLiteral("program: %1\nversion: %2\nqt: %3\nbuild-id: %4\nstarted: %5\n")
                                  .arg(QString::fromUtf8(build::kProjectName), QString::fromUtf8(build::kVersion),
                                       QString::fromLatin1(qVersion()), QString::fromLatin1(programBuildId()),
                                       QDateTime::currentDateTime().toString(Qt::ISODate))
                                  .toUtf8();
    copyText(g_header, sizeof g_header, header);
    g_headerLength = std::strlen(g_header);
    g_log.size = kLogSlots;

    void* warmUp[2];
    ::backtrace(warmUp, 2); // loads libgcc now, not inside the handler

    stack_t stack{};
    stack.ss_sp = g_alternateStack;
    stack.ss_size = sizeof g_alternateStack;
    ::sigaltstack(&stack, nullptr); // a stack overflow still gets a report
    struct sigaction action{};
    action.sa_sigaction = onSignal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    ::sigemptyset(&action.sa_mask);
    for (const int sig : kSignals) {
        ::sigaction(sig, &action, nullptr);
    }
    std::set_terminate(onTerminate);
    g_previousHandler = qInstallMessageHandler(onMessage);
    g_installed = true;
}

void setPlugins(const QStringList& plugins) {
    if (!g_installed || plugins.isEmpty()) {
        return;
    }
    const QByteArray line = QStringLiteral("plugins: %1\n").arg(plugins.join(QStringLiteral(", "))).toUtf8();
    g_header[g_headerLength] = '\0';
    copyText(g_header + g_headerLength, sizeof g_header - g_headerLength, line);
}

void recordAction(const QString& text) {
    if (g_installed) {
        push(g_actions, QTime::currentTime().toString(QStringLiteral("HH:mm:ss ")) + text);
    }
}

bool processCrashFile(const QString& crashFile, Report* report) {
    const QFileInfo info(crashFile);
    const QDateTime when = info.lastModified(); // before the file is renamed
    const QString taken = crashFile + QStringLiteral(".taken-") + QString::number(QCoreApplication::applicationPid());
    if (!QFile::rename(crashFile, taken)) {
        return false; // another report process has it
    }
    QFile file(taken);
    QString text;
    if (file.open(QIODevice::ReadOnly)) {
        text = QString::fromUtf8(file.readAll());
        file.close();
    }
    // Sections: header, [stack], [actions], [log]
    QString header;
    QString stack;
    QString actions;
    QString log;
    QString* current = &header;
    for (const QString& line : text.split(u'\n')) {
        if (line == QLatin1String("[stack]")) {
            current = &stack;
        } else if (line == QLatin1String("[actions]")) {
            current = &actions;
        } else if (line == QLatin1String("[log]")) {
            current = &log;
        } else {
            *current += line + u'\n';
        }
    }
    auto field = [&header](const QString& key) {
        for (const QString& line : header.split(u'\n')) {
            if (line.startsWith(key + QStringLiteral(": "))) {
                return line.mid(key.size() + 2);
            }
        }
        return QString();
    };
    const QString reason = field(QStringLiteral("reason"));
    report->error = reason.isEmpty() ? field(QStringLiteral("error")) : reason.section(u':', 0, 0);
    report->version = field(QStringLiteral("version"));
    // A plugin in the stack is turned off, so that the next start doesn't crash again.
    report->plugin = plugins::PluginManager::pluginInStack(stack);
    if (!report->plugin.isEmpty()) {
        plugins::PluginManager::markCrashed(report->plugin);
        header += QStringLiteral("crashed-in-plugin: %1\n").arg(report->plugin);
    }
    report->reportText = homeToTilde(header.trimmed() + QStringLiteral("\n\n[stack]\n") + stack.trimmed() + u'\n');
    report->actionsText = hidePaths(homeToTilde(actions.trimmed())) + u'\n';
    report->logText = hidePaths(homeToTilde(log.trimmed())) + u'\n';
    report->systemText = systemDescription();

    const QString directory = info.absolutePath();
    QString zipPath = QStringLiteral("%1/zenolith-crash-%2.zip").arg(directory, when.toString(QStringLiteral("yyyy-MM-dd-HHmmss")));
    for (int n = 2; QFileInfo::exists(zipPath); ++n) {
        zipPath = QStringLiteral("%1/zenolith-crash-%2-%3.zip")
                      .arg(directory, when.toString(QStringLiteral("yyyy-MM-dd-HHmmss")))
                      .arg(n);
    }
    QSaveFile out(zipPath);
    const QByteArray data = zip({{QStringLiteral("report.txt"), report->reportText.toUtf8()},
                                 {QStringLiteral("actions.txt"), report->actionsText.toUtf8()},
                                 {QStringLiteral("log.txt"), report->logText.toUtf8()},
                                 {QStringLiteral("system.txt"), report->systemText.toUtf8()}},
                                when);
    if (out.open(QIODevice::WriteOnly) && out.write(data) == data.size() && out.commit()) {
        report->zipPath = zipPath;
        keepNewestZips(directory, 5);
    }
    QFile::remove(taken);
    return true;
}

QString issueUrl(const Report& report) {
    // The summary goes into the "report" field of .github/ISSUE_TEMPLATE/crash.yml; the address
    // must stay below about 8000 characters, so the stack trace is cut if needed.
    const QString base = QString::fromUtf8(build::kHomepage) + QStringLiteral("/issues/new");
    QStringList stack = report.reportText.section(QStringLiteral("[stack]\n"), 1).split(u'\n', Qt::SkipEmptyParts);
    const QString head = report.reportText.section(QStringLiteral("\n\n[stack]"), 0, 0);
    for (int lines = std::min<int>(stack.size(), 30);; lines -= 5) {
        QString summary = head + QStringLiteral("\n\n") + QStringList(stack.mid(0, std::max(lines, 0))).join(u'\n');
        if (lines < stack.size()) {
            summary += QStringLiteral("\n… (full stack trace in the zip)");
        }
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("template"), QStringLiteral("crash.yml"));
        query.addQueryItem(QStringLiteral("title"),
                           QStringLiteral("Crash: %1 in %2").arg(report.error, report.version));
        query.addQueryItem(QStringLiteral("report"), summary);
        query.addQueryItem(QStringLiteral("diagnostics"), report.systemText);
        QUrl url(base);
        url.setQuery(query);
        const QString text = QString::fromUtf8(url.toEncoded());
        if (text.size() < 7500 || lines <= 0) {
            return text;
        }
    }
}

int runReportProcess(const QString& crashFile) {
    Report report;
    if (!processCrashFile(crashFile, &report)) {
        return 1;
    }
    if (qEnvironmentVariableIsSet("ZEN_CRASH_NO_DIALOG")) {
        std::printf("%s\n", qPrintable(report.zipPath));
        return report.zipPath.isEmpty() ? 1 : 0;
    }
    CrashDialog dialog(report, nullptr);
    dialog.exec();
    return 0;
}

void offerPendingReports(QWidget* parent) {
    QDir dir(crashDirectory());
    // Leftovers of a report process that died itself
    for (const QFileInfo& old : dir.entryInfoList({QStringLiteral("crash-*.taken-*")}, QDir::Files)) {
        if (old.lastModified().daysTo(QDateTime::currentDateTime()) >= 1) {
            QFile::remove(old.absoluteFilePath());
        }
    }
    for (const QString& name : dir.entryList({QStringLiteral("crash-*.txt")}, QDir::Files, QDir::Name)) {
        Report report;
        if (processCrashFile(dir.absoluteFilePath(name), &report)) {
            CrashDialog dialog(report, parent);
            dialog.exec();
        }
    }
}

void crashForTest(const QString& kind) {
    recordAction(QStringLiteral("crash test: %1").arg(kind));
    qWarning("Crash test: %s", qPrintable(kind));
    if (kind == QLatin1String("abort")) {
        std::abort();
    }
    if (kind == QLatin1String("exception")) {
        throw std::runtime_error(english("crash test"));
    }
    if (kind == QLatin1String("fatal")) {
        qFatal("crash test");
    }
    volatile int* nowhere = nullptr;
    *nowhere = 1;
    std::abort();
}

} // namespace zen::ui::crash
