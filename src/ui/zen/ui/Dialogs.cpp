// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/Dialogs.h>

#include <zen/core/TiledSurface.h>
#include <zen/ui/BuildInfo.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWindow>

#include <cmath>

namespace zen::ui {

using tokens::ThemeColors;
namespace m = tokens::metrics;

namespace {

constexpr int kLabelWidth = 120;
constexpr double kCmPerInch = 2.54;

QColor themed(Theme::ColorToken token) { return Theme::color(token); }

QLabel* formLabel(const QString& text, QWidget* parent, int width = kLabelWidth) {
    auto* l = new QLabel(text, parent);
    l->setProperty("role", QStringLiteral("secondary"));
    l->setFixedWidth(width);
    return l;
}

/// Bracket with chain toggle next to two linked fields.
class LinkBracket : public QWidget {
public:
    LinkBracket(IconButton* button, QWidget* parent) : QWidget(parent), m_button(button) {
        setFixedWidth(32);
        button->setParent(this);
        button->setButtonSize(28);
        button->setIconSize(16);
        button->setCheckable(true);
        button->setChecked(true);
        button->setToolTip(QStringLiteral("Maintain aspect ratio"));
        button->setAccessibleName(button->toolTip());
        QObject::connect(button, &QAbstractButton::toggled, button, [button](bool on) {
            button->setIconName(on ? QStringLiteral("link") : QStringLiteral("unlink"));
        });
    }

protected:
    void resizeEvent(QResizeEvent* /*event*/) override {
        m_button->move(width() - m_button->width(), (height() - m_button->height()) / 2);
    }

    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(themed(&ThemeColors::borderControl), 1, Qt::SolidLine, Qt::RoundCap));
        const qreal x = 8.5;
        const qreal top = m::controlHeight / 2.0;
        const qreal bottom = height() - m::controlHeight / 2.0;
        const qreal mid = height() / 2.0;
        QPainterPath path;
        path.moveTo(2, top);
        path.lineTo(x, top);
        path.lineTo(x, mid - 14);
        path.moveTo(x, mid + 14);
        path.lineTo(x, bottom);
        path.lineTo(2, bottom);
        p.drawPath(path);
    }

private:
    IconButton* m_button;
};

QSpinBox* pixelField(QWidget* parent) {
    auto* f = new QSpinBox(parent);
    f->setRange(1, core::kMaxImageDimension);
    f->setSuffix(QStringLiteral(" px"));
    f->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    f->setButtonSymbols(QAbstractSpinBox::NoButtons);
    f->setKeyboardTracking(true);
    f->setMinimumHeight(m::controlHeight);
    return f;
}

QDoubleSpinBox* decimalField(QWidget* parent, double min, double max) {
    auto* f = new QDoubleSpinBox(parent);
    f->setRange(min, max);
    f->setDecimals(2);
    f->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    f->setButtonSymbols(QAbstractSpinBox::NoButtons);
    f->setMinimumHeight(m::controlHeight);
    return f;
}

} // namespace

QString formatBytes(double bytes) {
    const QLocale locale;
    if (bytes < 1024) {
        return QStringLiteral("%1 B").arg(qRound64(bytes));
    }
    if (bytes < 1024 * 1024) {
        return locale.toString(bytes / 1024, 'f', bytes < 10 * 1024 ? 1 : 0) + QStringLiteral(" KB");
    }
    if (bytes < 1024.0 * 1024 * 1024) {
        return locale.toString(bytes / (1024 * 1024), 'f', 1) + QStringLiteral(" MB");
    }
    return locale.toString(bytes / (1024.0 * 1024 * 1024), 'f', 2) + QStringLiteral(" GB");
}

// --- ModernDialog -----------------------------------------------------------------------------

ModernDialog::ModernDialog(const QString& title, QWidget* parent)
    : QDialog(parent), m_frameless(!Theme::systemTitleBar()), m_title(new QLabel(title, this)),
      m_subtitle(new QLabel(this)), m_content(new QVBoxLayout), m_buttons(new QHBoxLayout) {
    setWindowTitle(title);
    setModal(true);
    if (m_frameless) {
        setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
        setAttribute(Qt::WA_TranslucentBackground);
    }
    const int pad = m::dialogPadding;
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* header = new QHBoxLayout;
    header->setContentsMargins(pad, 16, 14, 0);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(2);
    m_title->setFont(Theme::font(tokens::font::sizeDialogTitle, tokens::font::weightSemibold));
    m_subtitle->setFont(Theme::font(tokens::font::sizeSmall));
    m_subtitle->setProperty("role", QStringLiteral("secondary"));
    m_subtitle->hide();
    titles->addWidget(m_title);
    titles->addWidget(m_subtitle);
    header->addLayout(titles, 1);
    if (m_frameless) {
        auto* close = new IconButton(QStringLiteral("close"), IconButton::Variant::Ghost, this);
        close->setButtonSize(28);
        close->setIconSize(16);
        close->setToolTip(QStringLiteral("Close"));
        close->setAccessibleName(close->toolTip());
        close->setFocusPolicy(Qt::NoFocus);
        connect(close, &QAbstractButton::clicked, this, &QDialog::reject);
        header->addWidget(close, 0, Qt::AlignTop);
    }
    root->addLayout(header);

    m_content->setContentsMargins(pad, 18, pad, 20);
    m_content->setSpacing(8);
    root->addLayout(m_content, 1);

    auto* footer = new QWidget(this);
    footer->setFixedHeight(m_footerHeight);
    auto* footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(pad, 16, pad, 16);
    footerLayout->addStretch(1);
    m_buttons->setSpacing(8);
    footerLayout->addLayout(m_buttons);
    root->addWidget(footer);
}

void ModernDialog::setSubtitle(const QString& subtitle) {
    m_subtitle->setText(subtitle);
    m_subtitle->setVisible(!subtitle.isEmpty());
}

QPushButton* ModernDialog::addButton(const QString& text, bool primary, int result) {
    auto* b = new QPushButton(text, this);
    b->setMinimumWidth(std::max(96, b->fontMetrics().horizontalAdvance(text) + 36));
    b->setMinimumHeight(m::buttonHeight);
    if (primary) {
        b->setProperty("primary", true);
        b->setDefault(true);
    } else {
        b->setAutoDefault(false);
    }
    connect(b, &QPushButton::clicked, this, [this, result] { done(result); });
    m_buttons->addWidget(b);
    return b;
}

void ModernDialog::addOkCancel() {
    addButton(QStringLiteral("OK"), true, QDialog::Accepted);
    addButton(QStringLiteral("Cancel"), false, QDialog::Rejected);
}

void ModernDialog::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal radius = m_frameless ? m::dialogRadius : 0;
    QPainterPath shape;
    shape.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    p.fillPath(shape, themed(&ThemeColors::bgPanel));
    p.save();
    p.setClipPath(shape);
    p.fillRect(QRect(0, height() - m_footerHeight, width(), m_footerHeight), themed(&ThemeColors::bgWindow));
    p.restore();
    if (m_frameless) {
        p.setPen(QPen(themed(&ThemeColors::borderSubtle), 1));
        p.setBrush(Qt::NoBrush);
        p.drawPath(shape);
    }
}

void ModernDialog::mousePressEvent(QMouseEvent* event) {
    if (m_frameless && event->button() == Qt::LeftButton && event->position().y() < 60) {
        if (QWindow* handle = windowHandle()) {
            handle->startSystemMove();
            event->accept();
            return;
        }
    }
    QDialog::mousePressEvent(event);
}

// --- Messages ---------------------------------------------------------------------------------

int showMessage(QWidget* parent, const QString& title, const QString& text, const QStringList& buttons,
                int primaryIndex) {
    ModernDialog dialog(title, parent);
    auto* label = new QLabel(text, &dialog);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    label->setMinimumWidth(380);
    label->setMaximumWidth(460);
    dialog.contentLayout()->addWidget(label);
    for (int i = 0; i < buttons.size(); ++i) {
        // Result i + 1, so that 0 (Esc / close) unambiguously means "canceled".
        dialog.addButton(buttons[i], i == primaryIndex, i + 1);
    }
    return dialog.exec() - 1;
}

int askSaveChanges(QWidget* parent, const QString& documentName) {
    const int choice = showMessage(
        parent, QStringLiteral("Save changes?"),
        QStringLiteral("“%1” has unsaved changes. Do you want to save them before closing?")
            .arg(documentName),
        {QStringLiteral("Save"), QStringLiteral("Don't Save"), QStringLiteral("Cancel")}, 0);
    return choice == 2 ? -1 : choice;
}

bool askFlatten(QWidget* parent) {
    return showMessage(parent, QStringLiteral("Flatten image?"),
                       QStringLiteral("This file format does not support layers. Saving flattens all layers into "
                                      "one. You can undo this in the History window."),
                       {QStringLiteral("Flatten"), QStringLiteral("Cancel")}, 0) == 0;
}

void showError(QWidget* parent, const QString& title, const QString& text) {
    showMessage(parent, title, text, {QStringLiteral("OK")}, 0);
}

// --- NewImageDialog ---------------------------------------------------------------------------

NewImageDialog::NewImageDialog(core::Size initial, double dpi, QWidget* parent)
    : ModernDialog(QStringLiteral("New Image"), parent), m_width(pixelField(this)), m_height(pixelField(this)),
      m_resolution(decimalField(this, 1, 99999)), m_resolutionUnit(new QComboBox(this)),
      m_printUnit(new QComboBox(this)), m_printWidth(decimalField(this, 0.01, 999999)),
      m_printHeight(decimalField(this, 0.01, 999999)),
      m_linkPixels(new IconButton(QStringLiteral("link"), IconButton::Variant::Ghost)),
      m_linkPrint(new IconButton(QStringLiteral("link"), IconButton::Variant::Ghost)) {
    setMinimumWidth(440);
    m_width->setObjectName(QStringLiteral("width"));
    m_height->setObjectName(QStringLiteral("height"));
    m_width->setAccessibleName(QStringLiteral("Width in pixels"));
    m_height->setAccessibleName(QStringLiteral("Height in pixels"));

    auto* content = contentLayout();
    content->addWidget(new CaptionLabel(QStringLiteral("Pixel size"), this));
    auto* pixelGrid = new QGridLayout;
    pixelGrid->setHorizontalSpacing(0);
    pixelGrid->setVerticalSpacing(8);
    pixelGrid->addWidget(formLabel(QStringLiteral("Width"), this), 0, 0);
    pixelGrid->addWidget(m_width, 0, 1);
    pixelGrid->addWidget(formLabel(QStringLiteral("Height"), this), 1, 0);
    pixelGrid->addWidget(m_height, 1, 1);
    pixelGrid->addWidget(new LinkBracket(m_linkPixels, this), 0, 2, 2, 1);
    pixelGrid->setColumnMinimumWidth(2, 44);
    content->addLayout(pixelGrid);
    content->addSpacing(16);

    content->addWidget(new CaptionLabel(QStringLiteral("Print size"), this));
    auto* printGrid = new QGridLayout;
    printGrid->setHorizontalSpacing(0);
    printGrid->setVerticalSpacing(8);
    auto* resolutionRow = new QHBoxLayout;
    resolutionRow->setSpacing(8);
    m_resolution->setFixedWidth(120);
    m_resolution->setAccessibleName(QStringLiteral("Resolution"));
    m_resolutionUnit->addItems({QStringLiteral("Pixels/inch"), QStringLiteral("Pixels/cm")});
    m_resolutionUnit->setAccessibleName(QStringLiteral("Resolution unit"));
    resolutionRow->addWidget(m_resolution);
    resolutionRow->addWidget(m_resolutionUnit, 1);
    printGrid->addWidget(formLabel(QStringLiteral("Resolution"), this), 0, 0);
    printGrid->addLayout(resolutionRow, 0, 1, 1, 2);
    m_printUnit->addItems({QStringLiteral("Inches"), QStringLiteral("Centimeters")});
    m_printUnit->setAccessibleName(QStringLiteral("Print size unit"));
    printGrid->addWidget(formLabel(QStringLiteral("Unit"), this), 1, 0);
    printGrid->addWidget(m_printUnit, 1, 1, 1, 2);
    m_printWidth->setAccessibleName(QStringLiteral("Print width"));
    m_printHeight->setAccessibleName(QStringLiteral("Print height"));
    printGrid->addWidget(formLabel(QStringLiteral("Width"), this), 2, 0);
    printGrid->addWidget(m_printWidth, 2, 1);
    printGrid->addWidget(formLabel(QStringLiteral("Height"), this), 3, 0);
    printGrid->addWidget(m_printHeight, 3, 1);
    printGrid->addWidget(new LinkBracket(m_linkPrint, this), 2, 2, 2, 1);
    printGrid->setColumnMinimumWidth(2, 44);
    printGrid->setColumnStretch(1, 1);
    pixelGrid->setColumnStretch(1, 1);
    content->addLayout(printGrid);
    addOkCancel();

    // German-language default: centimeters (verify against the original for de-DE ⚠︎).
    const bool metric = QLocale().measurementSystem() == QLocale::MetricSystem;
    m_printUnit->setCurrentIndex(metric ? 1 : 0);
    m_resolutionUnit->setCurrentIndex(0);

    m_updating = true;
    m_width->setValue(std::clamp(initial.width, 1, core::kMaxImageDimension));
    m_height->setValue(std::clamp(initial.height, 1, core::kMaxImageDimension));
    m_resolution->setValue(dpi > 0 ? dpi : 96.0);
    m_aspect = double(m_height->value()) / m_width->value();
    m_updating = false;
    syncPrintFromPixels();
    updateSubtitle();

    // Both chain toggles share one state (as in the original ⚠︎).
    connect(m_linkPixels, &QAbstractButton::toggled, this, [this](bool on) {
        m_linkPrint->setChecked(on);
        if (on) {
            m_aspect = double(m_height->value()) / m_width->value();
        }
    });
    connect(m_linkPrint, &QAbstractButton::toggled, this, [this](bool on) { m_linkPixels->setChecked(on); });
    connect(m_width, &QSpinBox::valueChanged, this, [this] { onPixelsChanged(true); });
    connect(m_height, &QSpinBox::valueChanged, this, [this] { onPixelsChanged(false); });
    connect(m_printWidth, &QDoubleSpinBox::valueChanged, this, [this] { onPrintChanged(true); });
    connect(m_printHeight, &QDoubleSpinBox::valueChanged, this, [this] { onPrintChanged(false); });
    connect(m_resolution, &QDoubleSpinBox::valueChanged, this, [this] { onResolutionChanged(); });
    connect(m_resolutionUnit, &QComboBox::currentIndexChanged, this, [this] {
        // Show the same physical resolution in the other unit.
        const QSignalBlocker block(m_resolution);
        const double v = m_resolution->value();
        m_resolution->setValue(m_resolutionUnit->currentIndex() == 1 ? v / kCmPerInch : v * kCmPerInch);
    });
    connect(m_printUnit, &QComboBox::currentIndexChanged, this, [this] { syncPrintFromPixels(); });
    m_width->setFocus();
    m_width->selectAll();
}

core::Size NewImageDialog::imageSize() const { return {m_width->value(), m_height->value()}; }

double NewImageDialog::dpi() const {
    return m_resolutionUnit->currentIndex() == 1 ? m_resolution->value() * kCmPerInch : m_resolution->value();
}

double NewImageDialog::pixelsPerUnit() const {
    const double inchDpi = dpi();
    return m_printUnit->currentIndex() == 1 ? inchDpi / kCmPerInch : inchDpi;
}

void NewImageDialog::onPixelsChanged(bool widthChanged) {
    if (m_updating) {
        return;
    }
    m_updating = true;
    if (m_linkPixels->isChecked()) {
        if (widthChanged) {
            m_height->setValue(std::max(1, int(std::lround(m_width->value() * m_aspect))));
        } else {
            m_width->setValue(std::max(1, int(std::lround(m_height->value() / m_aspect))));
        }
    } else {
        m_aspect = double(m_height->value()) / m_width->value();
    }
    m_updating = false;
    syncPrintFromPixels();
    updateSubtitle();
}

void NewImageDialog::onPrintChanged(bool widthChanged) {
    if (m_updating) {
        return;
    }
    m_updating = true;
    const double ppu = pixelsPerUnit();
    if (widthChanged) {
        m_width->setValue(std::clamp(int(std::lround(m_printWidth->value() * ppu)), 1, core::kMaxImageDimension));
        if (m_linkPrint->isChecked()) {
            m_height->setValue(std::max(1, int(std::lround(m_width->value() * m_aspect))));
            m_printHeight->setValue(m_height->value() / ppu);
        }
    } else {
        m_height->setValue(std::clamp(int(std::lround(m_printHeight->value() * ppu)), 1, core::kMaxImageDimension));
        if (m_linkPrint->isChecked()) {
            m_width->setValue(std::max(1, int(std::lround(m_height->value() / m_aspect))));
            m_printWidth->setValue(m_width->value() / ppu);
        }
    }
    if (!m_linkPrint->isChecked()) {
        m_aspect = double(m_height->value()) / m_width->value();
    }
    m_updating = false;
    updateSubtitle();
}

void NewImageDialog::onResolutionChanged() {
    // Pixel dimensions stay, the print size follows (as in the original ⚠︎).
    syncPrintFromPixels();
}

void NewImageDialog::syncPrintFromPixels() {
    if (m_updating) {
        return;
    }
    m_updating = true;
    const double ppu = pixelsPerUnit();
    const QString suffix = m_printUnit->currentIndex() == 1 ? QStringLiteral(" cm") : QStringLiteral(" in");
    m_printWidth->setSuffix(suffix);
    m_printHeight->setSuffix(suffix);
    m_printWidth->setValue(m_width->value() / ppu);
    m_printHeight->setValue(m_height->value() / ppu);
    m_updating = false;
}

void NewImageDialog::updateSubtitle() {
    const double bytes = double(m_width->value()) * m_height->value() * 4.0;
    setSubtitle(QStringLiteral("%1 × %2 px · %3").arg(m_width->value()).arg(m_height->value()).arg(formatBytes(bytes)));
}

// --- SaveOptionsDialog ------------------------------------------------------------------------

SaveOptionsDialog::SaveOptionsDialog(const io::FileType& type, const core::Document& document,
                                     io::PropertyValues initial, QWidget* parent)
    : ModernDialog(QString::fromStdString(type.info().name) + QStringLiteral(" Save Configuration"), parent),
      m_type(type), m_document(document), m_values(std::move(initial)), m_sizeChip(new QLabel(this)) {
    setMinimumWidth(440);
    for (const io::PropertyInfo& info : type.saveOptions()) {
        if (!m_values.contains(info.id)) {
            m_values[info.id] = info.defaultValue;
        }
        auto* row = new QHBoxLayout;
        row->setSpacing(12);
        auto* label = formLabel(QString::fromStdString(info.label), this, 100);
        auto* slider = new QSlider(Qt::Horizontal, this);
        auto* field = new QSpinBox(this);
        slider->setRange(info.minimum, info.maximum);
        field->setRange(info.minimum, info.maximum);
        field->setButtonSymbols(QAbstractSpinBox::NoButtons);
        field->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        field->setFixedWidth(56);
        field->setMinimumHeight(m::controlHeight);
        field->setObjectName(QString::fromStdString(info.id));
        field->setAccessibleName(QString::fromStdString(info.label));
        slider->setAccessibleName(QString::fromStdString(info.label));
        slider->setValue(m_values[info.id]);
        field->setValue(m_values[info.id]);
        row->addWidget(label);
        row->addWidget(slider, 1);
        row->addWidget(field);
        contentLayout()->addLayout(row);
        const std::string id = info.id;
        connect(slider, &QSlider::valueChanged, field, &QSpinBox::setValue);
        connect(field, &QSpinBox::valueChanged, slider, &QSlider::setValue);
        connect(field, &QSpinBox::valueChanged, this, [this, id](int v) {
            m_values[id] = v;
            m_sizeChip->setText(QStringLiteral("File size: …"));
            m_timer.start();
        });
    }
    contentLayout()->addSpacing(8);
    m_sizeChip->setObjectName(QStringLiteral("fileSizeChip"));
    m_sizeChip->setFont(Theme::font(tokens::font::sizeSmall, tokens::font::weightMedium));
    m_sizeChip->setStyleSheet(QStringLiteral("QLabel { background: %1; color: %2; border-radius: 13px; padding: 5px 14px; }")
                                  .arg(themed(&ThemeColors::bgSelected).name(), themed(&ThemeColors::accentFg).name()));
    contentLayout()->addWidget(m_sizeChip, 0, Qt::AlignLeft);
    addOkCancel();

    m_timer.setSingleShot(true);
    m_timer.setInterval(150);
    connect(&m_timer, &QTimer::timeout, this, &SaveOptionsDialog::updateFileSize);
    updateFileSize();
}

void SaveOptionsDialog::updateFileSize() {
    try {
        const io::Bytes bytes = m_type.save(m_document, m_values);
        m_sizeChip->setText(QStringLiteral("File size: ") + formatBytes(double(bytes.size())));
    } catch (const std::exception&) {
        m_sizeChip->setText(QStringLiteral("File size: unknown"));
    }
}

// --- AboutDialog ------------------------------------------------------------------------------

namespace {

class LogoMark : public QWidget {
public:
    explicit LogoMark(QWidget* parent) : QWidget(parent) { setFixedSize(56, 56); }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(56 / 16.0, 56 / 16.0);
        QLinearGradient g(0, 0, 16, 16);
        g.setColorAt(0, QColor(0x7C, 0x78, 0xFF));
        g.setColorAt(1, QColor(0xC0, 0x5C, 0xE8));
        p.setPen(Qt::NoPen);
        p.setBrush(g);
        p.drawRoundedRect(QRectF(0, 0, 16, 16), 4.5, 4.5);
        p.setPen(QPen(Qt::white, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(LineIcon::parsePath(u"M4 12c2-1 2.5-3 4-4.5S11.25 4.25 12.25 4.25"));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xFF, 0xE2, 0x7A));
        p.drawEllipse(QPointF(12, 4.4), 1.5, 1.5);
    }
};

} // namespace

AboutDialog::AboutDialog(QWidget* parent) : ModernDialog(QStringLiteral("About ") + QString::fromUtf8(build::kProjectName), parent) {
    setMinimumWidth(460);
    auto* head = new QHBoxLayout;
    head->setSpacing(16);
    head->addWidget(new LogoMark(this), 0, Qt::AlignTop);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(2);
    auto* name = new QLabel(QString::fromUtf8(build::kProjectName), this);
    name->setFont(Theme::font(tokens::font::sizeHeading, tokens::font::weightSemibold));
    auto* version = new QLabel(QStringLiteral("Version %1 · Qt %2").arg(QString::fromUtf8(build::kVersion), QString::fromLatin1(qVersion())), this);
    version->setProperty("role", QStringLiteral("secondary"));
    auto* tagline = new QLabel(QStringLiteral("Free image editing for Linux."), this);
    titles->addWidget(name);
    titles->addWidget(version);
    titles->addSpacing(6);
    titles->addWidget(tagline);
    head->addLayout(titles, 1);
    contentLayout()->addLayout(head);
    contentLayout()->addSpacing(12);

    contentLayout()->addWidget(new CaptionLabel(QStringLiteral("License"), this));
    auto* license = new QLabel(
        QStringLiteral("Free software under the GNU General Public License, version 3 or later "
                       "(GPL-3.0-or-later). Without any warranty."),
        this);
    license->setWordWrap(true);
    contentLayout()->addWidget(license);
    contentLayout()->addSpacing(8);

    contentLayout()->addWidget(new CaptionLabel(QStringLiteral("Third parties"), this));
    auto* thirdParty = new QLabel(QStringLiteral("Qt (LGPL-3.0) · libpng (libpng-2.0) · libjpeg-turbo (IJG/BSD-3-Clause) · "
                                                 "zlib (Zlib) · Inter (OFL-1.1)"),
                                  this);
    thirdParty->setWordWrap(true);
    thirdParty->setProperty("role", QStringLiteral("secondary"));
    contentLayout()->addWidget(thirdParty);
    contentLayout()->addSpacing(8);

    auto* note = new QLabel(QStringLiteral("Independent project, not affiliated with dotPDN LLC. "
                                           "Paint.NET is a trademark of dotPDN LLC."),
                            this);
    note->setWordWrap(true);
    note->setFont(Theme::font(tokens::font::sizeSmall));
    note->setProperty("role", QStringLiteral("secondary"));
    contentLayout()->addWidget(note);

    addButton(QStringLiteral("Close"), true, QDialog::Accepted);
}

} // namespace zen::ui
