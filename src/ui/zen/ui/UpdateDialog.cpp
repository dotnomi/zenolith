// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/UpdateDialog.h>

#include <zen/ui/BuildInfo.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Translate.h>
#include <zen/ui/Widgets.h>

#include <QDesktopServices>
#include <QFile>
#include <QGridLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace zen::ui {

QString packageUpdateCommand() {
    if (QFile::exists(QStringLiteral("/usr/bin/apt"))) {
        return QStringLiteral("sudo apt update && sudo apt upgrade");
    }
    if (QFile::exists(QStringLiteral("/usr/bin/dnf"))) {
        return QStringLiteral("sudo dnf upgrade");
    }
    if (QFile::exists(QStringLiteral("/usr/bin/pacman"))) {
        return QStringLiteral("yay -Syu");
    }
    return {};
}

/// Thin progress bar in the accent color.
class ProgressLine : public QWidget {
public:
    explicit ProgressLine(QWidget* parent) : QWidget(parent) { setFixedHeight(6); }
    void setValue(double value) {
        m_value = std::clamp(value, 0.0, 1.0);
        update();
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const QRectF r = rect();
        const qreal radius = r.height() / 2;
        p.setBrush(Theme::fromArgb(Theme::colors().borderSubtle));
        p.drawRoundedRect(r, radius, radius);
        if (m_value > 0) {
            p.setBrush(Theme::fromArgb(Theme::colors().accent));
            p.drawRoundedRect(QRectF(r.left(), r.top(), std::max(r.height(), r.width() * m_value), r.height()), radius, radius);
        }
    }

private:
    double m_value = 0;
};

namespace {

QLabel* wrapped(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    return label;
}

} // namespace

UpdateDialog::UpdateDialog(Updater& updater, const QString& appImage, QWidget* parent)
    : ModernDialog(tx("Update Available"), parent), m_updater(updater), m_status(new QLabel(this)),
      m_progress(new ProgressLine(this)) {
    setObjectName(QStringLiteral("updateDialog"));
    setMinimumWidth(500);
    const UpdateInfo& info = *updater.available();
    const QString name = QString::fromUtf8(build::kProjectName);
    const bool nightly = info.channel == UpdateChannel::Nightly;
    setSubtitle(nightly ? tx("Nightly channel") : tx("Release channel"));

    auto* v = contentLayout();
    v->addWidget(wrapped(nightly ? tx("A new nightly build of %1 is available.").arg(name)
                                 : tx("A new version of %1 is available.").arg(name),
                         this));
    v->addSpacing(8);
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(16);
    grid->setVerticalSpacing(4);
    auto row = [&](const QString& label, const QString& value) {
        const int r = grid->rowCount();
        auto* key = new QLabel(label, this);
        key->setProperty("role", QStringLiteral("secondary"));
        auto* text = new QLabel(value, this);
        text->setTextInteractionFlags(Qt::TextSelectableByMouse);
        grid->addWidget(key, r, 0);
        grid->addWidget(text, r, 1);
    };
    row(tx("Installed version:"), Updater::currentVersion());
    row(tx("New version:"), info.version);
    if (info.published.isValid()) {
        row(tx("Published:"), QLocale().toString(info.published.toLocalTime(), QLocale::ShortFormat));
    }
    grid->setColumnStretch(1, 1);
    v->addLayout(grid);
    v->addSpacing(8);
    auto* changes = new QLabel(QStringLiteral("<a href=\"%1\">%2</a>").arg(info.page.toString().toHtmlEscaped(), tx("See what's new")), this);
    changes->setObjectName(QStringLiteral("updateChanges"));
    changes->setOpenExternalLinks(true);
    v->addWidget(changes);
    v->addSpacing(8);

    const UpdateFile* file = info.appImage();
    const bool selfUpdate = !appImage.isEmpty() && file;
    if (selfUpdate) {
        m_appImage = appImage;
        v->addWidget(wrapped(tx("%1 downloads the new version (%2), checks its signature and checksum, and replaces this AppImage. Open images stay open until you restart.")
                                 .arg(name, formatBytes(double(file->size))),
                             this));
    } else if (installKind() == InstallKind::Package) {
        const QString command = packageUpdateCommand();
        v->addWidget(wrapped(command.isEmpty()
                                 ? tx("%1 was installed with your package manager: the update arrives with your next system update.").arg(name)
                                 : tx("%1 was installed with your package manager: the update arrives with your next system update, for example with “%2”.")
                                       .arg(name, command),
                             this));
    } else {
        v->addWidget(wrapped(tx("Download the new version from the release page."), this));
    }
    v->addSpacing(10);
    m_progress->setVisible(false);
    v->addWidget(m_progress);
    m_status->setObjectName(QStringLiteral("updateStatus"));
    m_status->setWordWrap(true);
    m_status->setVisible(false);
    v->addWidget(m_status);

    m_later = addButton(tx("Later"), false, QDialog::Rejected);
    if (selfUpdate) {
        m_cancel = addButton(tx("Cancel"), false, kKeepOpen);
        m_install = addButton(tx("Update Now"), true, kKeepOpen);
        m_install->setObjectName(QStringLiteral("updateInstall"));
        m_restart = addButton(tx("Restart Now"), true, kRestart);
        m_restart->setObjectName(QStringLiteral("updateRestart"));
        connect(m_install, &QPushButton::clicked, this, [this] { m_updater.install(m_appImage); });
        connect(m_cancel, &QPushButton::clicked, this, [this] { m_updater.cancel(); });
    } else {
        QPushButton* page = addButton(tx("Open Release Page"), true, QDialog::Accepted);
        connect(page, &QPushButton::clicked, this, [url = info.page] { QDesktopServices::openUrl(url); });
    }
    connect(&m_updater, &Updater::stateChanged, this, &UpdateDialog::updateState);
    connect(&m_updater, &Updater::downloadProgress, this, [this](qint64 received, qint64 total) {
        m_progress->setValue(total > 0 ? double(received) / double(total) : 0.0);
        m_status->setText(tx("Downloading … %1 of %2").arg(formatBytes(double(received)), formatBytes(double(total))));
    });
    updateState();
}

void UpdateDialog::updateState() {
    if (!m_install) {
        return;
    }
    const Updater::State state = m_updater.state();
    const bool downloading = state == Updater::State::Downloading;
    const bool installed = state == Updater::State::Installed;
    m_install->setVisible(!downloading && !installed);
    m_install->setText(state == Updater::State::Failed ? tx("Try Again") : tx("Update Now"));
    m_cancel->setVisible(downloading);
    m_restart->setVisible(installed);
    m_later->setText(installed ? tx("Restart Later") : tx("Later"));
    m_later->setMinimumWidth(std::max(96, m_later->fontMetrics().horizontalAdvance(m_later->text()) + 36));
    m_later->setEnabled(!downloading);
    m_progress->setVisible(downloading || installed);
    if (installed) {
        m_progress->setValue(1.0);
        m_restart->setDefault(true);
        m_restart->setFocus();
    } else if (downloading) {
        m_progress->setValue(0.0);
    }
    m_status->setVisible(downloading || installed || state == Updater::State::Failed);
    if (installed) {
        m_status->setText(tx("The update is installed and runs from the next start of %1.").arg(QString::fromUtf8(build::kProjectName)));
    } else if (state == Updater::State::Failed) {
        m_status->setText(m_updater.error());
    } else if (downloading) {
        m_status->setText(tx("Downloading …"));
    }
    // Progress and status lines come and go: grow the dialog instead of squeezing its content.
    if (isVisible()) {
        resize(width(), std::max(height(), sizeHint().height()));
    }
}

} // namespace zen::ui
