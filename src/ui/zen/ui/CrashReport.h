// SPDX-License-Identifier: GPL-3.0-or-later
// Crash reports (SHELL-16): catch a crash, write what is needed to find the bug, and offer to
// report it on GitHub. No server of our own and no keys in the program: the report becomes a zip
// on the user's computer that they drag into a prefilled issue.
#pragma once

#include <QString>
#include <QStringList>

class QWidget;

namespace zen::ui::crash {

/// Catches SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL, uncaught C++ exceptions and qFatal. On a
/// crash the handler writes a crash file to crashDirectory() and starts
/// `<program> --crash-report <file>` as a process of its own, which shows the dialog. Call it
/// early in main(). Does nothing in builds with AddressSanitizer, which has its own handler.
void install();

/// Names the active plugins ("id version") in every crash file written from now on.
void setPlugins(const QStringList& plugins);

/// Remembers a user action for the report (last 100). Main thread only. Never pass file names.
void recordAction(const QString& text);

/// ~/.local/state/zenolith/crashes (XDG_STATE_HOME); ZEN_CRASH_DIR overrides it (tests).
[[nodiscard]] QString crashDirectory();

/// Contents of one report, as written into the zip.
struct Report {
    QString error;   ///< e.g. "SIGSEGV (segmentation fault)"
    QString version; ///< version of the program that crashed
    QString reportText;
    QString actionsText;
    QString logText;
    QString systemText;
    QString plugin;  ///< plugin whose code is in the stack (it was turned off); empty = none
    QString zipPath; ///< empty if the zip could not be written
};

/// Turns a crash file into a zip next to it (zenolith-crash-<date>-<time>.zip), keeps the five
/// newest zips and removes the crash file. Returns false if another process already took the
/// file. Paths in the home folder are written as ~/…, paths of user files in the log as <path>.
bool processCrashFile(const QString& crashFile, Report* report);

/// `--crash-report <file>`: processes the file and shows the dialog. With ZEN_CRASH_NO_DIALOG set,
/// prints the path of the zip instead (tests).
int runReportProcess(const QString& crashFile);

/// Crash files that no report process took (the crash was too hard to start one): shows the
/// dialog for each at the next start.
void offerPendingReports(QWidget* parent);

/// Address of the prefilled GitHub issue for a report.
[[nodiscard]] QString issueUrl(const Report& report);

/// Hidden `--crash-test <segv|abort|exception|fatal>`: crashes on purpose (tests).
[[noreturn]] void crashForTest(const QString& kind);

} // namespace zen::ui::crash
