// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/WhatsNew.h>

#include <zen/ui/BuildInfo.h>
#include <zen/ui/Language.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Translate.h>
#include <zen/ui/Widgets.h>

#include <QDate>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLocale>
#include <QScrollArea>
#include <QVBoxLayout>

namespace zen::ui {

namespace changelog_data {
extern const char kJson[]; // generated from changelog/ (tools/scripts/changelog.py)
}

QList<ChangelogRelease> changelog(bool english) {
    QList<ChangelogRelease> result;
    const QJsonArray releases = QJsonDocument::fromJson(QByteArray(changelog_data::kJson)).array();
    for (const QJsonValue& r : releases) {
        const QJsonObject ro = r.toObject();
        ChangelogRelease release{ro[u"version"].toString(), ro[u"date"].toString(), {}};
        for (const QJsonValue& e : ro[u"entries"].toArray()) {
            const QJsonObject eo = e.toObject();
            QStringList ids;
            for (const QJsonValue& id : eo[u"ids"].toArray()) {
                ids << id.toString();
            }
            release.entries.push_back({eo[u"date"].toString(), eo[u"type"].toString(), ids,
                                       eo[english ? u"title_en" : u"title_de"].toString(),
                                       eo[english ? u"text_en" : u"text_de"].toString()});
        }
        if (!release.entries.isEmpty()) {
            result.push_back(release);
        }
    }
    return result;
}

namespace {

QString kindName(const QString& kind) {
    if (kind == QLatin1String("new")) {
        return tx("New");
    }
    if (kind == QLatin1String("improved")) {
        return tx("Improved");
    }
    return tx("Fixed");
}

/// Small badge "New" / "Improved" / "Fixed".
QLabel* kindBadge(const QString& kind, QWidget* parent) {
    auto* badge = new QLabel(kindName(kind), parent);
    const auto& c = Theme::colors();
    const QColor accent = Theme::fromArgb(c.accent);
    const QColor fg = kind == QLatin1String("new") ? Theme::fromArgb(c.accentText)
                      : kind == QLatin1String("improved") ? Theme::fromArgb(c.accentFg)
                                                            : Theme::fromArgb(c.textSecondary);
    const QString bg = kind == QLatin1String("new") ? accent.name() : QStringLiteral("transparent");
    const QString border = kind == QLatin1String("fixed") ? Theme::fromArgb(c.borderControl).name() : accent.name();
    badge->setStyleSheet(QStringLiteral("QLabel { color: %1; background: %2; border: 1px solid %3; border-radius: 4px;"
                                        " padding: 0px 6px; }")
                             .arg(fg.name(), bg, border));
    badge->setFont(Theme::font(tokens::font::sizeSmall, tokens::font::weightSemibold));
    badge->setFixedHeight(18);
    badge->setAccessibleName(kindName(kind));
    return badge;
}

QString formatDate(const QString& iso) {
    const QDate d = QDate::fromString(iso, Qt::ISODate);
    return d.isValid() ? QLocale().toString(d, QLocale::ShortFormat) : iso;
}

} // namespace

WhatsNewDialog::WhatsNewDialog(QWidget* parent) : ModernDialog(tx("What's New"), parent) {
    setObjectName(QStringLiteral("whatsNewDialog"));
    setSubtitle(tx("What changed in %1").arg(QString::fromUtf8(build::kProjectName)));
    resize(600, 560);

    auto* list = new QWidget;
    auto* column = new QVBoxLayout(list);
    column->setContentsMargins(0, 0, 8, 0);
    column->setSpacing(6);
    const QList<ChangelogRelease> releases = changelog(currentLanguage() != QLatin1String("de"));
    for (const ChangelogRelease& release : releases) {
        const QString heading = release.version.isEmpty()
                                    ? tx("In development (%1)").arg(QString::fromUtf8(build::kVersion))
                                    : tx("Version %1 · %2").arg(release.version, formatDate(release.date));
        column->addWidget(new CaptionLabel(heading, list));
        for (const ChangelogEntry& entry : release.entries) {
            auto* row = new QHBoxLayout;
            row->setSpacing(8);
            row->addWidget(kindBadge(entry.kind, list), 0, Qt::AlignVCenter);
            auto* title = new QLabel(entry.title, list);
            title->setFont(Theme::font(tokens::font::sizeBody, tokens::font::weightSemibold));
            title->setWordWrap(true);
            row->addWidget(title, 1);
            auto* date = new QLabel(formatDate(entry.date), list);
            date->setProperty("role", QStringLiteral("small"));
            row->addWidget(date, 0, Qt::AlignVCenter);
            column->addLayout(row);
            auto* text = new QLabel(entry.text, list);
            text->setWordWrap(true);
            text->setProperty("role", QStringLiteral("secondary"));
            text->setTextInteractionFlags(Qt::TextSelectableByMouse);
            column->addWidget(text);
            column->addSpacing(4);
        }
        column->addSpacing(8);
    }
    if (releases.isEmpty()) {
        column->addWidget(new QLabel(tx("No entries yet."), list));
    }
    column->addStretch(1);

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("whatsNewList"));
    scroll->setWidget(list);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral("QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }"));
    contentLayout()->addWidget(scroll, 1);
    addButton(tx("Close"), true, QDialog::Accepted);
}

} // namespace zen::ui
