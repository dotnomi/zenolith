// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/WhatsNew.h>

#include <zen/ui/BuildInfo.h>
#include <zen/ui/Language.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Translate.h>
#include <zen/ui/Widgets.h>

#include <QApplication>
#include <QButtonGroup>
#include <QDate>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <functional>

namespace zen::ui {

using tokens::ThemeColors;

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
                                       eo[english ? u"text_en" : u"text_de"].toString(), release.version,
                                       eo[u"commit"].toString()});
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
    if (kind == QLatin1String("removed")) {
        return tx("Removed");
    }
    return tx("Fixed");
}

/// Badge color by kind: new green, improved yellow, fixed blue, removed red.
QColor kindColor(const QString& kind) {
    if (kind == QLatin1String("new")) {
        return QColor(0x2E, 0x8B, 0x4A);
    }
    if (kind == QLatin1String("improved")) {
        return QColor(0xC2, 0x8A, 0x00);
    }
    if (kind == QLatin1String("removed")) {
        return QColor(0xD9, 0x34, 0x45);
    }
    return QColor(0x1F, 0x6F, 0xD6);
}

} // namespace

KindBadgeColors kindBadgeColors(const QString& kind, bool dark) {
    const QColor base = kindColor(kind);
    // Tinted background with text in the same hue; lighter text on dark, darker on light.
    QColor background = base;
    background.setAlphaF(dark ? 0.24F : 0.14F);
    const QColor text = dark ? base.lighter(155) : base.darker(125);
    return {text, background};
}

namespace {

/// Small colored badge "New" / "Improved" / "Fixed" / "Removed".
QLabel* kindBadge(const QString& kind, QWidget* parent) {
    auto* badge = new QLabel(kindName(kind), parent);
    badge->setObjectName(QStringLiteral("badge-") + kind);
    const KindBadgeColors colors = kindBadgeColors(kind, Theme::kind() == ThemeKind::Dark);
    badge->setStyleSheet(QStringLiteral("QLabel { color: %1; background: %2; border: none; border-radius: 5px;"
                                        " padding: 0px 7px; }")
                             .arg(colors.text.name(QColor::HexRgb), colors.background.name(QColor::HexArgb)));
    badge->setFont(Theme::font(tokens::font::sizeSmall, tokens::font::weightSemibold));
    badge->setFixedHeight(18);
    badge->setAccessibleName(kindName(kind));
    return badge;
}

/// Badge of the release (version or nightly): neutral for releases, accent for nightly changes.
QLabel* releaseBadge(const ChangelogEntry& entry, QWidget* parent) {
    auto* badge = new QLabel(changelogBadge(entry), parent);
    badge->setObjectName(QStringLiteral("releaseBadge"));
    const bool nightly = entry.release.isEmpty();
    const QColor text = Theme::color(nightly ? &ThemeColors::accentFg : &ThemeColors::textSecondary);
    const QColor background = Theme::color(nightly ? &ThemeColors::bgSelected : &ThemeColors::bgControl);
    badge->setStyleSheet(QStringLiteral("QLabel { color: %1; background: %2; border: none; border-radius: 5px;"
                                        " padding: 0px 7px; }")
                             .arg(text.name(), background.name()));
    badge->setFont(Theme::font(tokens::font::sizeSmall, tokens::font::weightRegular));
    badge->setFixedHeight(18);
    badge->setToolTip(!nightly                ? tx("Released with version %1").arg(entry.release)
                      : entry.commit.isEmpty() ? tx("Not released yet: included in the nightly builds")
                                               : tx("Not released yet: in the nightly builds since commit %1")
                                                     .arg(entry.commit));
    return badge;
}

QLocale uiLocale() { return QLocale(currentLanguage()); }

/// Magnifying glass for the search field.
QIcon searchIcon() {
    QIcon icon;
    for (int scale : {1, 2}) {
        QPixmap pixmap(16 * scale, 16 * scale);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        QPainter p(&pixmap);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(Theme::color(&ThemeColors::textSecondary), 1.5, Qt::SolidLine, Qt::RoundCap));
        p.drawEllipse(QRectF(3, 3, 7.5, 7.5));
        p.drawLine(QPointF(9.5, 9.5), QPointF(13, 13));
        p.end();
        icon.addPixmap(pixmap);
    }
    return icon;
}

QString countText(int count) { return count == 1 ? tx("1 change") : tx("%1 changes").arg(count); }

} // namespace

QString changelogBadge(const ChangelogEntry& entry) {
    if (!entry.release.isEmpty()) {
        return entry.release;
    }
    return entry.commit.isEmpty() ? QStringLiteral("Nightly") : QStringLiteral("Nightly · ") + entry.commit;
}

QList<ChangelogDay> changelogDays(const QList<ChangelogRelease>& releases, const QString& query, const QString& kind) {
    static const QStringList order = {QStringLiteral("new"), QStringLiteral("improved"), QStringLiteral("fixed"),
                                      QStringLiteral("removed")};
    const QString needle = query.trimmed();
    QList<ChangelogDay> days;
    for (const ChangelogRelease& release : releases) {
        for (const ChangelogEntry& entry : release.entries) {
            if (!kind.isEmpty() && entry.kind != kind) {
                continue;
            }
            if (!needle.isEmpty()) {
                const QString haystack = entry.title + u'\n' + entry.text + u'\n' + changelogBadge(entry) + u'\n' +
                                         entry.ids.join(u' ');
                if (!haystack.contains(needle, Qt::CaseInsensitive)) {
                    continue;
                }
            }
            const QDate date = QDate::fromString(entry.date, Qt::ISODate);
            auto day = std::ranges::find_if(days, [&](const ChangelogDay& d) { return d.date == date; });
            if (day == days.end()) {
                days.push_back({date, {}});
                day = std::prev(days.end());
            }
            day->entries.push_back(entry);
        }
    }
    std::ranges::stable_sort(days, [](const ChangelogDay& a, const ChangelogDay& b) { return a.date > b.date; });
    for (ChangelogDay& day : days) {
        std::ranges::stable_sort(day.entries, [](const ChangelogEntry& a, const ChangelogEntry& b) {
            return order.indexOf(a.kind) < order.indexOf(b.kind);
        });
    }
    return days;
}

/// Timeline next to the list (instead of the scroll bar): one point per day with date and count;
/// the day at the top of the list is marked, a click scrolls to a day, the wheel scrolls the list.
class ChangelogTimeline : public QWidget {
public:
    struct Day {
        QString label;
        QString count;
    };

    ChangelogTimeline(QScrollBar* bar, QWidget* parent) : QWidget(parent), m_bar(bar) {
        setFixedWidth(124);
        setCursor(Qt::PointingHandCursor);
        setObjectName(QStringLiteral("whatsNewTimeline"));
    }

    std::function<void(int)> activated;

    void setDays(QList<Day> days) {
        m_days = std::move(days);
        m_current = m_days.isEmpty() ? -1 : 0;
        update();
    }

    void setCurrent(int index) {
        if (index != m_current) {
            m_current = index;
            update();
        }
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(Theme::color(&ThemeColors::borderSubtle), 1));
        p.drawLine(QPointF(0.5, 0), QPointF(0.5, height()));
        if (m_days.isEmpty()) {
            return;
        }
        const int offset = scrollOffset();
        const qreal lineX = kLineX + 0.5;
        const qreal first = kTop + 7 - offset;
        const qreal last = kTop + 7 + (m_days.size() - 1) * kRow - offset;
        p.setPen(QPen(Theme::color(&ThemeColors::borderControl), 1));
        p.drawLine(QPointF(lineX, std::max<qreal>(first, 0)), QPointF(lineX, std::min<qreal>(last, height())));
        const QFont label = Theme::font(tokens::font::sizeSmall, tokens::font::weightSemibold);
        const QFont small = Theme::font(tokens::font::sizeSmall, tokens::font::weightRegular);
        for (int i = 0; i < m_days.size(); ++i) {
            const int y = kTop + i * kRow - offset;
            if (y + kRow < 0 || y > height()) {
                continue;
            }
            const bool current = i == m_current;
            p.setPen(QPen(Theme::color(&ThemeColors::bgPanel), 2));
            p.setBrush(Theme::color(current ? &ThemeColors::accent : &ThemeColors::bgElevated));
            p.drawEllipse(QPointF(lineX, y + 7), current ? 5.5 : 4.5, current ? 5.5 : 4.5);
            p.setFont(label);
            p.setPen(Theme::color(current ? &ThemeColors::accentFg : &ThemeColors::textSecondary));
            p.drawText(QRect(kTextX, y, width() - kTextX - 4, 15), Qt::AlignLeft | Qt::AlignVCenter, m_days[i].label);
            p.setFont(small);
            p.setPen(Theme::color(&ThemeColors::textDisabled));
            p.drawText(QRect(kTextX, y + 15, width() - kTextX - 4, 15), Qt::AlignLeft | Qt::AlignVCenter,
                       m_days[i].count);
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        const int index = (int(event->position().y()) + scrollOffset() - kTop + 6) / kRow;
        if (index >= 0 && index < m_days.size() && activated) {
            activated(index);
        }
    }

    void wheelEvent(QWheelEvent* event) override {
        m_bar->setValue(m_bar->value() - event->angleDelta().y() * m_bar->singleStep() * 3 / 120);
        event->accept();
    }

private:
    static constexpr int kTop = 18;
    static constexpr int kRow = 46;
    static constexpr int kLineX = 18;
    static constexpr int kTextX = 32;

    /// With more days than fit, the timeline moves along so that the marked day stays visible.
    [[nodiscard]] int scrollOffset() const {
        const int total = kTop * 2 + int(m_days.size()) * kRow;
        if (total <= height() || m_current < 0) {
            return 0;
        }
        return std::clamp(kTop + m_current * kRow - height() / 3, 0, total - height());
    }

    QScrollBar* m_bar;
    QList<Day> m_days;
    int m_current = -1;
};

WhatsNewDialog::WhatsNewDialog(QWidget* parent)
    : ModernDialog(tx("What's New"), parent), m_search(new QLineEdit(this)), m_kinds(new QButtonGroup(this)),
      m_scroll(new QScrollArea(this)), m_sticky(nullptr), m_count(new QLabel) {
    setObjectName(QStringLiteral("whatsNewDialog"));
    setSubtitle(tx("What changed in %1").arg(QString::fromUtf8(build::kProjectName)));
    resize(680, 640);
    m_releases = changelog(currentLanguage() != QLatin1String("de"));

    // Search and filter by kind
    auto* filters = new QHBoxLayout;
    filters->setSpacing(6);
    m_search->setObjectName(QStringLiteral("whatsNewSearch"));
    m_search->setPlaceholderText(tx("Search changes or versions"));
    m_search->setAccessibleName(tx("Search changes or versions"));
    m_search->setClearButtonEnabled(true);
    m_search->addAction(searchIcon(), QLineEdit::LeadingPosition);
    m_search->setMinimumWidth(200);
    filters->addWidget(m_search, 1);
    filters->addSpacing(4);
    const QString chipStyle =
        QStringLiteral("QPushButton { color: %1; background: transparent; border: 1px solid %2; border-radius: 12px;"
                       " padding: 0px 10px; min-height: 22px; max-height: 22px; }"
                       "QPushButton:hover { background: %3; }"
                       "QPushButton:checked { color: %4; background: %5; border-color: %6; }")
            .arg(Theme::color(&ThemeColors::textSecondary).name(), Theme::color(&ThemeColors::borderControl).name(),
                 Theme::color(&ThemeColors::bgControlHover).name(), Theme::color(&ThemeColors::accentFg).name(),
                 Theme::color(&ThemeColors::bgSelected).name(), Theme::color(&ThemeColors::accent).name());
    const QList<std::pair<QString, QString>> kinds = {{QString(), tx("All")},
                                                      {QStringLiteral("new"), kindName(QStringLiteral("new"))},
                                                      {QStringLiteral("improved"), kindName(QStringLiteral("improved"))},
                                                      {QStringLiteral("fixed"), kindName(QStringLiteral("fixed"))},
                                                      {QStringLiteral("removed"), kindName(QStringLiteral("removed"))}};
    for (const auto& [kind, name] : kinds) {
        auto* chip = new QPushButton(name, this);
        chip->setObjectName(QStringLiteral("filter-") + (kind.isEmpty() ? QStringLiteral("all") : kind));
        chip->setCheckable(true);
        chip->setChecked(kind.isEmpty());
        chip->setAutoDefault(false);
        chip->setFocusPolicy(Qt::TabFocus);
        chip->setStyleSheet(chipStyle);
        chip->setFont(Theme::font(tokens::font::sizeSmall, tokens::font::weightRegular));
        m_kinds->addButton(chip);
        filters->addWidget(chip);
        connect(chip, &QPushButton::clicked, this, [this, kind] {
            m_kind = kind;
            rebuild();
        });
    }
    contentLayout()->addLayout(filters);
    contentLayout()->addSpacing(6);

    // List of the days and the timeline next to it
    auto* body = new QHBoxLayout;
    body->setSpacing(0);
    m_scroll->setObjectName(QStringLiteral("whatsNewList"));
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff); // the timeline shows the position
    m_scroll->setStyleSheet(QStringLiteral("QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }"));
    body->addWidget(m_scroll, 1);
    m_timeline = new ChangelogTimeline(m_scroll->verticalScrollBar(), this);
    m_timeline->activated = [this](int index) { showDay(index); };
    body->addWidget(m_timeline);
    contentLayout()->addLayout(body, 1);

    // Header of the day at the top stays visible while its entries scroll by
    m_sticky = new QLabel(m_scroll->viewport());
    m_sticky->setObjectName(QStringLiteral("whatsNewStickyDay"));
    m_sticky->hide();

    // Footer: installed version (so the list can be read against it) and the number of changes
    auto* footer = new QWidget(this);
    auto* footerRow = new QHBoxLayout(footer);
    footerRow->setContentsMargins(0, 0, 0, 0);
    footerRow->setSpacing(8);
    if (const QString version = QApplication::applicationVersion(); !version.isEmpty()) {
        auto* installed = new QLabel(tx("Installed version"), footer);
        installed->setProperty("role", QStringLiteral("secondary"));
        auto* badge = new QLabel(version, footer);
        badge->setObjectName(QStringLiteral("installedVersion"));
        badge->setStyleSheet(QStringLiteral("QLabel { color: %1; background: %2; border: none; border-radius: 5px;"
                                            " padding: 0px 7px; }")
                                 .arg(Theme::color(&ThemeColors::textPrimary).name(),
                                      Theme::color(&ThemeColors::bgControl).name()));
        badge->setFont(Theme::font(tokens::font::sizeSmall, tokens::font::weightSemibold));
        badge->setFixedHeight(20);
        badge->setTextInteractionFlags(Qt::TextSelectableByMouse);
        badge->setAccessibleName(tx("Installed version"));
        auto* separator = new QLabel(QStringLiteral("·"), footer);
        separator->setProperty("role", QStringLiteral("secondary"));
        footerRow->addWidget(installed);
        footerRow->addWidget(badge);
        footerRow->addWidget(separator);
    }
    m_count->setProperty("role", QStringLiteral("secondary"));
    m_count->setObjectName(QStringLiteral("whatsNewCount"));
    footerRow->addWidget(m_count);
    setFooterWidget(footer);
    addButton(tx("Close"), true, QDialog::Accepted);

    connect(m_search, &QLineEdit::textChanged, this, &WhatsNewDialog::rebuild);
    connect(m_scroll->verticalScrollBar(), &QScrollBar::valueChanged, this, &WhatsNewDialog::updateCurrentDay);
    connect(m_scroll->verticalScrollBar(), &QScrollBar::rangeChanged, this, &WhatsNewDialog::updateCurrentDay);
    rebuild();
}

void WhatsNewDialog::setFilter(const QString& query, const QString& kind) {
    m_kind = kind;
    const QString name = QStringLiteral("filter-") + (kind.isEmpty() ? QStringLiteral("all") : kind);
    for (QAbstractButton* chip : m_kinds->buttons()) {
        chip->setChecked(chip->objectName() == name);
    }
    if (m_search->text() == query) {
        rebuild();
    } else {
        m_search->setText(query); // rebuilds
    }
}

void WhatsNewDialog::showDay(int index) {
    if (index >= 0 && index < m_sections.size()) {
        m_scroll->verticalScrollBar()->setValue(m_sections[index]->y());
        updateCurrentDay();
    }
}

void WhatsNewDialog::rebuild() {
    const QList<ChangelogDay> days = changelogDays(m_releases, m_search->text(), m_kind);
    const QLocale locale = uiLocale();

    auto* list = new QWidget;
    auto* column = new QVBoxLayout(list);
    column->setContentsMargins(0, 0, 16, 8);
    column->setSpacing(0);
    m_sections.clear();
    m_dayTitles.clear();
    m_visibleEntries = 0;
    QList<ChangelogTimeline::Day> timeline;
    const int newestYear = days.isEmpty() ? 0 : days.front().date.year();
    const QFont headerFont = Theme::font(tokens::font::sizeBody, tokens::font::weightSemibold);
    for (const ChangelogDay& day : days) {
        auto* section = new QWidget(list);
        auto* layout = new QVBoxLayout(section);
        layout->setContentsMargins(0, m_sections.isEmpty() ? 2 : 18, 0, 0);
        layout->setSpacing(0);
        const QString title = locale.toString(day.date, QLocale::LongFormat);
        auto* header = new QLabel(title, section);
        header->setObjectName(QStringLiteral("dayHeader"));
        header->setFont(headerFont);
        header->setProperty("role", QStringLiteral("secondary"));
        header->setContentsMargins(0, 0, 0, 4);
        layout->addWidget(header);
        for (int i = 0; i < day.entries.size(); ++i) {
            const ChangelogEntry& entry = day.entries[i];
            if (i > 0) {
                auto* line = new QFrame(section);
                line->setObjectName(QStringLiteral("entrySeparator"));
                line->setFixedHeight(1);
                line->setStyleSheet(QStringLiteral("background: %1;").arg(Theme::color(&ThemeColors::borderSubtle).name()));
                layout->addWidget(line);
            }
            auto* item = new QWidget(section);
            auto* itemLayout = new QVBoxLayout(item);
            itemLayout->setContentsMargins(0, 12, 0, 14);
            itemLayout->setSpacing(6);
            auto* row = new QHBoxLayout;
            row->setSpacing(8);
            row->addWidget(kindBadge(entry.kind, item), 0, Qt::AlignTop);
            auto* name = new QLabel(entry.title, item);
            name->setFont(headerFont);
            name->setWordWrap(true);
            row->addWidget(name, 1);
            row->addWidget(releaseBadge(entry, item), 0, Qt::AlignTop);
            itemLayout->addLayout(row);
            auto* text = new QLabel(entry.text, item);
            text->setWordWrap(true);
            text->setProperty("role", QStringLiteral("secondary"));
            text->setTextInteractionFlags(Qt::TextSelectableByMouse);
            itemLayout->addWidget(text);
            layout->addWidget(item);
        }
        column->addWidget(section);
        m_sections.push_back(section);
        m_dayTitles.push_back(title);
        m_visibleEntries += int(day.entries.size());
        const QString format = day.date.year() == newestYear ? tx("MMM d") : tx("MMM d, yyyy");
        timeline.push_back({locale.toString(day.date, format), countText(int(day.entries.size()))});
    }
    if (days.isEmpty()) {
        auto* empty = new QLabel(m_releases.isEmpty() ? tx("No entries yet.") : tx("No change matches the search."), list);
        empty->setObjectName(QStringLiteral("whatsNewEmpty"));
        empty->setAlignment(Qt::AlignCenter);
        empty->setProperty("role", QStringLiteral("secondary"));
        empty->setContentsMargins(0, 40, 0, 0);
        column->addWidget(empty);
    }
    column->addStretch(1);
    m_scroll->setWidget(list); // deletes the previous list
    m_sticky->setFont(headerFont);
    m_sticky->raise();
    m_timeline->setDays(timeline);
    m_count->setText(countText(m_visibleEntries));
    m_currentDay = -1;
    updateCurrentDay();
    // Positions are known only after the layout ran
    QTimer::singleShot(0, this, &WhatsNewDialog::updateCurrentDay);
}

void WhatsNewDialog::updateCurrentDay() {
    const int value = m_scroll->verticalScrollBar()->value();
    int current = m_sections.isEmpty() ? -1 : 0;
    for (int i = 0; i < m_sections.size(); ++i) {
        if (m_sections[i]->y() <= value + 4) {
            current = i;
        }
    }
    // At the end of the list the last days cannot reach the top: mark the last one then
    const QScrollBar* bar = m_scroll->verticalScrollBar();
    if (bar->maximum() > 0 && value >= bar->maximum() && !m_sections.isEmpty()) {
        current = int(m_sections.size()) - 1;
        for (int i = 0; i < m_sections.size(); ++i) {
            if (m_sections[i]->y() > value + 4) {
                current = i;
                break;
            }
        }
    }
    m_currentDay = current;
    m_timeline->setCurrent(current);
    // Sticky header: once the header of the top day has scrolled out of view
    if (current >= 0 && value > m_sections[current]->y() + 2) {
        m_sticky->setText(m_dayTitles[current]);
        m_sticky->setStyleSheet(QStringLiteral("QLabel { color: %1; background: %2; padding: 2px 0px 6px 0px;"
                                               " border-bottom: 1px solid %3; }")
                                    .arg(Theme::color(&ThemeColors::textSecondary).name(),
                                         Theme::color(&ThemeColors::bgPanel).name(),
                                         Theme::color(&ThemeColors::borderSubtle).name()));
        m_sticky->setGeometry(0, 0, m_scroll->viewport()->width() - 16, m_sticky->sizeHint().height());
        m_sticky->show();
        m_sticky->raise();
    } else {
        m_sticky->hide();
    }
}

} // namespace zen::ui
