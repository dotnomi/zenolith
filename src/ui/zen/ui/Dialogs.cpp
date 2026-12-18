// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/Dialogs.h>

#include <zen/ui/ColorEditor.h>

#include <zen/core/TiledSurface.h>
#include <zen/ui/BuildInfo.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/Shell.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>

#include <QAbstractButton>
#include <QButtonGroup>
#include <QScrollArea>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadialGradient>
#include <QRadioButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWindow>

#include <cstring>
#include <limits>
#include <numbers>
#include <cmath>
#include <functional>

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

namespace {

/// Thumbnail with name, selectable.
class ThumbButton : public QAbstractButton {
public:
    ThumbButton(const UnsavedImage& image, QWidget* parent) : QAbstractButton(parent), m_image(image) {
        setCheckable(true);
        setFixedSize(112, 104);
        setCursor(Qt::PointingHandCursor);
        setToolTip(image.name);
        setAccessibleName(image.name);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF frame = QRectF(rect()).adjusted(1, 1, -1, -1);
        if (isChecked() || underMouse()) {
            p.setPen(isChecked() ? QPen(Theme::color(&ThemeColors::accent), 2) : Qt::NoPen);
            p.setBrush(isChecked() ? Theme::color(&ThemeColors::bgSelected) : Theme::color(&ThemeColors::bgControlHover));
            p.drawRoundedRect(frame, 8, 8);
        }
        const QRect box(8, 8, width() - 16, 64);
        const QSize s = m_image.thumbnail.size().scaled(box.size(), Qt::KeepAspectRatio);
        const QRect img(box.center().x() - s.width() / 2 + 1, box.center().y() - s.height() / 2 + 1, s.width(),
                        s.height());
        p.fillRect(img, Theme::color(&ThemeColors::checkerA));
        for (int y = 0; y < img.height(); y += 4) {
            for (int x = ((y / 4) % 2) * 4; x < img.width(); x += 8) {
                p.fillRect(QRect(img.left() + x, img.top() + y, 4, 4).intersected(img), Theme::color(&ThemeColors::checkerB));
            }
        }
        p.drawImage(img, m_image.thumbnail);
        p.setPen(QPen(Theme::color(&ThemeColors::borderSubtle), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(img).adjusted(-0.5, -0.5, 0.5, 0.5));
        p.setPen(Theme::color(&ThemeColors::textPrimary));
        p.drawText(QRect(4, 76, width() - 8, 22), Qt::AlignCenter,
                   fontMetrics().elidedText(m_image.name, Qt::ElideMiddle, width() - 8));
    }
    void enterEvent(QEnterEvent* /*event*/) override { update(); }
    void leaveEvent(QEvent* /*event*/) override { update(); }

private:
    UnsavedImage m_image;
};

} // namespace

int askSaveImages(QWidget* parent, const QList<UnsavedImage>& images, int selected,
                  const std::function<void(int)>& show) {
    ModernDialog dialog(QStringLiteral("Unsaved Changes"), parent);
    dialog.setMinimumWidth(520);
    dialog.setObjectName(QStringLiteral("unsavedImagesDialog"));
    auto* text = new QLabel(QStringLiteral("These images have unsaved changes. Click a thumbnail to show it in the "
                                           "main window."),
                            &dialog);
    text->setWordWrap(true);
    dialog.contentLayout()->addWidget(text);
    auto* strip = new QWidget;
    auto* row = new QHBoxLayout(strip);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
    auto* group = new QButtonGroup(&dialog);
    for (int i = 0; i < images.size(); ++i) {
        auto* thumb = new ThumbButton(images[i], strip);
        thumb->setObjectName(QStringLiteral("unsavedThumb%1").arg(i));
        thumb->setChecked(i == selected);
        group->addButton(thumb, i);
        row->addWidget(thumb);
    }
    row->addStretch(1);
    auto* scroll = new QScrollArea(&dialog);
    scroll->setWidget(strip);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // Up to four images fit in the width; only beyond that a scroll bar.
    scroll->setHorizontalScrollBarPolicy(images.size() > 4 ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral("QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }"));
    strip->setMinimumWidth(int(images.size()) * 118);
    scroll->setFixedHeight(images.size() > 4 ? 104 + 14 : 104);
    dialog.contentLayout()->addWidget(scroll);
    QObject::connect(group, &QButtonGroup::idClicked, &dialog, [&show](int id) {
        if (show) {
            show(id);
        }
    });
    dialog.addButton(QStringLiteral("Cancel"), false, 3);
    dialog.addButton(QStringLiteral("Don't Save"), false, 2);
    dialog.addButton(QStringLiteral("Save"), true, 1)->setFocus();
    const int result = dialog.exec();
    return result == 1 ? 0 : result == 2 ? 1 : -1;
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
    : NewImageDialog(QStringLiteral("New"), initial, dpi, false, parent) {} // as in the original: not linked

NewImageDialog::NewImageDialog(const QString& title, core::Size initial, double dpi, bool linked, QWidget* parent)
    : ModernDialog(title, parent), m_width(pixelField(this)), m_height(pixelField(this)),
      m_resolution(decimalField(this, 1, 99999)), m_resolutionUnit(new QComboBox(this)),
      m_printUnit(new QComboBox(this)), m_printWidth(decimalField(this, 0.01, 999999)),
      m_printHeight(decimalField(this, 0.01, 999999)),
      m_linkPixels(new IconButton(QStringLiteral("link"), IconButton::Variant::Ghost)),
      m_linkPrint(new IconButton(QStringLiteral("link"), IconButton::Variant::Ghost)) {
    setMinimumWidth(440);
    m_width->setObjectName(QStringLiteral("width"));
    m_linkPixels->setObjectName(QStringLiteral("linkPixels"));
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
    m_linkPixels->setChecked(linked);
    m_linkPrint->setChecked(linked);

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
    pixelSizeChanged();
}

void NewImageDialog::setImageSize(core::Size size) {
    m_updating = true;
    m_width->setValue(std::clamp(size.width, 1, core::kMaxImageDimension));
    m_height->setValue(std::clamp(size.height, 1, core::kMaxImageDimension));
    m_updating = false;
    syncPrintFromPixels();
    updateSubtitle();
}

void NewImageDialog::setFieldsEnabled(bool enabled) {
    for (QWidget* w : std::initializer_list<QWidget*>{m_width, m_height, m_printWidth, m_printHeight, m_linkPixels,
                                                      m_linkPrint}) {
        w->setEnabled(enabled);
    }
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
    pixelSizeChanged();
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

// --- ResizeImageDialog / CanvasSizeDialog ------------------------------------------------------

namespace {

/// "By percentage: [ 100 % ]" and "By absolute size" as header of DLG-RESIZE/DLG-CANVAS.
QRadioButton* addModeRows(QVBoxLayout* content, QWidget* parent, QDoubleSpinBox*& percent) {
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(8);
    auto* byPercent = new QRadioButton(QStringLiteral("By percentage"), parent);
    auto* absolute = new QRadioButton(QStringLiteral("By absolute size"), parent);
    byPercent->setObjectName(QStringLiteral("byPercent"));
    absolute->setObjectName(QStringLiteral("absolute"));
    absolute->setChecked(true);
    percent = decimalField(parent, 1, 10000);
    percent->setObjectName(QStringLiteral("percent"));
    percent->setSuffix(QStringLiteral(" %"));
    percent->setValue(100);
    percent->setEnabled(false);
    percent->setFixedWidth(120);
    grid->addWidget(byPercent, 0, 0);
    grid->addWidget(percent, 0, 1, Qt::AlignLeft);
    grid->addWidget(absolute, 1, 0, 1, 2);
    grid->setColumnStretch(1, 1);
    content->insertLayout(0, grid);
    content->insertSpacing(1, 12);
    return byPercent;
}

core::Size scaledSize(core::Size s, double percent) {
    return {std::clamp(int(std::lround(s.width * percent / 100.0)), 1, core::kMaxImageDimension),
            std::clamp(int(std::lround(s.height * percent / 100.0)), 1, core::kMaxImageDimension)};
}

} // namespace

ResizeImageDialog::ResizeImageDialog(core::Size current, double dpi, QWidget* parent)
    : NewImageDialog(QStringLiteral("Resize"), current, dpi, true, parent), m_original(current),
      m_byPercent(nullptr), m_percent(nullptr), m_resampling(new QComboBox(this)),
      m_gamma(new QCheckBox(QStringLiteral("Use gamma correction"), this)) {
    auto* content = contentLayout();
    m_byPercent = addModeRows(content, this, m_percent);
    content->addSpacing(16);
    content->addWidget(new CaptionLabel(QStringLiteral("Options"), this));
    auto* row = new QHBoxLayout;
    row->setSpacing(0);
    row->addWidget(formLabel(QStringLiteral("Interpolation"), this));
    for (int i = 0; i < core::kResamplingModeCount; ++i) {
        m_resampling->addItem(QString::fromUtf8(core::resamplingModeName(core::ResamplingMode(i))));
    }
    m_resampling->setObjectName(QStringLiteral("resampling"));
    m_resampling->setAccessibleName(QStringLiteral("Interpolation"));
    row->addWidget(m_resampling, 1);
    content->addLayout(row);
    content->addSpacing(8);
    m_gamma->setChecked(true);
    m_gamma->setObjectName(QStringLiteral("gamma"));
    content->addWidget(m_gamma);

    connect(m_byPercent, &QRadioButton::toggled, this, [this](bool on) {
        m_percent->setEnabled(on);
        setFieldsEnabled(!on);
        if (on) {
            setImageSize(scaledSize(m_original, m_percent->value()));
        }
    });
    connect(m_percent, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!m_syncing && m_byPercent->isChecked()) {
            setImageSize(scaledSize(m_original, v));
        }
    });
}

void ResizeImageDialog::pixelSizeChanged() {
    m_syncing = true;
    m_percent->setValue(100.0 * imageSize().width / m_original.width);
    m_syncing = false;
}

core::ResamplingMode ResizeImageDialog::resamplingMode() const { return core::ResamplingMode(m_resampling->currentIndex()); }
bool ResizeImageDialog::gammaCorrect() const { return m_gamma->isChecked(); }

/// 3 × 3 anchor grid: the chosen cell shows the image, the neighbors arrows pointing away from it.
class AnchorButton : public QAbstractButton {
public:
    AnchorButton(int index, QButtonGroup* group, QWidget* parent) : QAbstractButton(parent), m_index(index), m_group(group) {
        setCheckable(true);
        setFixedSize(30, 30);
        setCursor(Qt::PointingHandCursor);
        setAccessibleName(QString::fromUtf8(core::anchorName(core::Anchor(index))));
        setToolTip(accessibleName());
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        p.setPen(QPen(Theme::color(&ThemeColors::borderControl), 1));
        p.setBrush(isChecked() ? Theme::color(&ThemeColors::accent) : Theme::color(&ThemeColors::bgControl));
        p.drawRoundedRect(r, 5, 5);
        const int selected = m_group->checkedId();
        if (isChecked()) {
            paintIcon(p, QStringLiteral("image"), QRectF(r.center() - QPointF(8, 8), QSizeF(16, 16)),
                      Theme::color(&ThemeColors::accentText));
            return;
        }
        // Arrow pointing away from the chosen cell, only for direct neighbors
        const int dx = m_index % 3 - selected % 3;
        const int dy = m_index / 3 - selected / 3;
        if (selected < 0 || std::abs(dx) > 1 || std::abs(dy) > 1) {
            return;
        }
        const QPointF c = r.center();
        const QPointF dir(dx, dy);
        const double len = std::hypot(double(dx), double(dy));
        const QPointF u = dir / len;
        const QPointF a = c - u * 6;
        const QPointF b = c + u * 6;
        const QPointF n(-u.y(), u.x());
        p.setPen(QPen(Theme::color(&ThemeColors::textSecondary), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(a, b);
        p.drawLine(b, b - u * 4 + n * 3);
        p.drawLine(b, b - u * 4 - n * 3);
    }

private:
    int m_index;
    QButtonGroup* m_group;
};

CanvasSizeDialog::CanvasSizeDialog(core::Size current, double dpi, core::ColorBgra primary, core::ColorBgra secondary,
                                   QWidget* parent)
    : NewImageDialog(QStringLiteral("Canvas Size"), current, dpi, false, parent), m_original(current),
      m_byPercent(nullptr), m_percent(nullptr), m_anchorCombo(new QComboBox(this)),
      m_anchorButtons(new QButtonGroup(this)), m_fill(new QComboBox(this)), m_primary(primary), m_secondary(secondary) {
    auto* content = contentLayout();
    m_byPercent = addModeRows(content, this, m_percent);
    content->addSpacing(16);
    content->addWidget(new CaptionLabel(QStringLiteral("Options"), this));
    auto* anchorRow = new QHBoxLayout;
    anchorRow->setSpacing(0);
    anchorRow->addWidget(formLabel(QStringLiteral("Anchor"), this), 0, Qt::AlignTop);
    auto* anchorColumn = new QVBoxLayout;
    anchorColumn->setSpacing(8);
    for (int i = 0; i < 9; ++i) {
        m_anchorCombo->addItem(QString::fromUtf8(core::anchorName(core::Anchor(i))));
    }
    m_anchorCombo->setObjectName(QStringLiteral("anchor"));
    m_anchorCombo->setAccessibleName(QStringLiteral("Anchor"));
    anchorColumn->addWidget(m_anchorCombo);
    auto* grid = new QGridLayout;
    grid->setSpacing(4);
    for (int i = 0; i < 9; ++i) {
        auto* b = new AnchorButton(i, m_anchorButtons, this);
        m_anchorButtons->addButton(b, i);
        grid->addWidget(b, i / 3, i % 3);
    }
    m_anchorButtons->setExclusive(true);
    anchorColumn->addLayout(grid);
    anchorRow->addLayout(anchorColumn, 1);
    content->addLayout(anchorRow);
    content->addSpacing(8);
    auto* fillRow = new QHBoxLayout;
    fillRow->setSpacing(0);
    fillRow->addWidget(formLabel(QStringLiteral("Fill"), this));
    m_fill->addItems({QStringLiteral("Transparent"), QStringLiteral("Primary color"), QStringLiteral("Secondary Color"),
                      QStringLiteral("White"), QStringLiteral("Black")});
    m_fill->setObjectName(QStringLiteral("fill"));
    m_fill->setAccessibleName(QStringLiteral("Fill"));
    fillRow->addWidget(m_fill, 1);
    content->addLayout(fillRow);

    setAnchor(core::Anchor::Center);
    connect(m_anchorButtons, &QButtonGroup::idClicked, this, [this](int id) { setAnchor(core::Anchor(id)); });
    connect(m_anchorCombo, &QComboBox::currentIndexChanged, this, [this](int i) { setAnchor(core::Anchor(i)); });
    connect(m_byPercent, &QRadioButton::toggled, this, [this](bool on) {
        m_percent->setEnabled(on);
        setFieldsEnabled(!on);
        if (on) {
            setImageSize(scaledSize(m_original, m_percent->value()));
        }
    });
    connect(m_percent, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!m_syncing && m_byPercent->isChecked()) {
            setImageSize(scaledSize(m_original, v));
        }
    });
}

void CanvasSizeDialog::pixelSizeChanged() {
    m_syncing = true;
    m_percent->setValue(100.0 * imageSize().width / m_original.width);
    m_syncing = false;
}

core::Anchor CanvasSizeDialog::anchor() const { return core::Anchor(m_anchorCombo->currentIndex()); }

void CanvasSizeDialog::setAnchor(core::Anchor anchor) {
    const int i = int(anchor);
    if (m_anchorCombo->currentIndex() != i) {
        const QSignalBlocker block(m_anchorCombo);
        m_anchorCombo->setCurrentIndex(i);
    }
    if (QAbstractButton* b = m_anchorButtons->button(i)) {
        b->setChecked(true);
    }
    for (QAbstractButton* b : m_anchorButtons->buttons()) {
        b->update();
    }
}

std::optional<core::ColorBgra> CanvasSizeDialog::fill() const {
    switch (m_fill->currentIndex()) {
    case 1: return m_primary;
    case 2: return m_secondary;
    case 3: return core::ColorBgra::white();
    case 4: return core::ColorBgra::black();
    default: return std::nullopt;
    }
}

// --- LayerPropertiesDialog ---------------------------------------------------------------------

LayerPropertiesDialog::LayerPropertiesDialog(core::Document& document, int layerIndex, QWidget* parent)
    : ModernDialog(QStringLiteral("Layer Properties"), parent), m_document(document), m_index(layerIndex),
      m_original(core::layerProperties(document.layer(layerIndex))), m_name(new QLineEdit(this)),
      m_opacitySlider(new QSlider(Qt::Horizontal, this)), m_opacity(new QSpinBox(this)), m_blend(new QComboBox(this)),
      m_visible(new QCheckBox(QStringLiteral("Visible"), this)) {
    setMinimumWidth(420);
    auto* content = contentLayout();
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(0);
    grid->setVerticalSpacing(10);
    m_name->setText(QString::fromStdString(m_original.name));
    m_name->setObjectName(QStringLiteral("name"));
    m_name->setAccessibleName(QStringLiteral("Name"));
    grid->addWidget(formLabel(QStringLiteral("Name"), this), 0, 0);
    grid->addWidget(m_name, 0, 1);
    for (int i = 0; i < core::kBlendModeCount; ++i) {
        m_blend->addItem(QString::fromUtf8(core::blendModeName(core::BlendMode(i))));
    }
    m_blend->setCurrentIndex(int(m_original.blendMode));
    m_blend->setObjectName(QStringLiteral("blendMode"));
    m_blend->setAccessibleName(QStringLiteral("Blend mode"));
    grid->addWidget(formLabel(QStringLiteral("Blend mode"), this), 1, 0);
    grid->addWidget(m_blend, 1, 1);
    auto* opacityRow = new QHBoxLayout;
    opacityRow->setSpacing(8);
    m_opacitySlider->setRange(0, 255);
    m_opacitySlider->setValue(m_original.opacity);
    m_opacitySlider->setAccessibleName(QStringLiteral("Opacity"));
    m_opacity->setRange(0, 255);
    m_opacity->setValue(m_original.opacity);
    m_opacity->setObjectName(QStringLiteral("opacity"));
    m_opacity->setFixedWidth(80);
    m_opacity->setAccessibleName(QStringLiteral("Opacity"));
    opacityRow->addWidget(m_opacitySlider, 1);
    opacityRow->addWidget(m_opacity);
    grid->addWidget(formLabel(QStringLiteral("Opacity"), this), 2, 0);
    grid->addLayout(opacityRow, 2, 1);
    m_visible->setChecked(m_original.visible);
    m_visible->setObjectName(QStringLiteral("visible"));
    grid->addWidget(m_visible, 3, 1);
    grid->setColumnStretch(1, 1);
    content->addLayout(grid);
    addOkCancel();

    connect(m_opacitySlider, &QSlider::valueChanged, m_opacity, &QSpinBox::setValue);
    connect(m_opacity, &QSpinBox::valueChanged, m_opacitySlider, &QSlider::setValue);
    connect(m_opacity, &QSpinBox::valueChanged, this, &LayerPropertiesDialog::preview);
    connect(m_blend, &QComboBox::currentIndexChanged, this, &LayerPropertiesDialog::preview);
    connect(m_visible, &QCheckBox::toggled, this, &LayerPropertiesDialog::preview);
    connect(m_name, &QLineEdit::textChanged, this, &LayerPropertiesDialog::preview);
    // Cancel or close: revert the preview.
    connect(this, &QDialog::rejected, this, [this] { core::applyLayerProperties(m_document, m_index, m_original); });
    m_name->selectAll();
    m_name->setFocus();
}

core::LayerProperties LayerPropertiesDialog::properties() const {
    return {m_name->text().toStdString(), m_visible->isChecked(), core::BlendMode(m_blend->currentIndex()),
            static_cast<std::uint8_t>(m_opacity->value())};
}

void LayerPropertiesDialog::preview() { core::applyLayerProperties(m_document, m_index, properties()); }

bool LayerPropertiesDialog::commit() {
    const core::LayerProperties result = properties();
    core::applyLayerProperties(m_document, m_index, m_original);
    return core::commitLayerProperties(m_document, m_index, result) > 0;
}

// --- RotateZoomDialog -------------------------------------------------------------------------

/// Slider + number field + reset, like the rows in the original dialog.
class SliderField : public QWidget {
public:
    SliderField(const QString& name, double min, double max, double reset, int decimals, bool logarithmic,
                QWidget* parent)
        : QWidget(parent), m_min(min), m_max(max), m_reset(reset), m_log(logarithmic),
          m_slider(new QSlider(Qt::Horizontal, this)), m_field(new QDoubleSpinBox(this)),
          m_resetButton(new IconButton(QStringLiteral("reset"), IconButton::Variant::Ghost, this)) {
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(8);
        m_slider->setRange(0, kSteps);
        m_slider->setAccessibleName(name);
        m_field->setRange(min, max);
        m_field->setDecimals(decimals);
        m_field->setSingleStep(decimals == 0 ? 1 : (logarithmic ? 0.1 : 1));
        m_field->setFixedWidth(90);
        m_field->setAccessibleName(name);
        m_resetButton->setButtonSize(26);
        m_resetButton->setIconSize(14);
        m_resetButton->setToolTip(QStringLiteral("Reset"));
        row->addWidget(m_slider, 1);
        row->addWidget(m_field);
        row->addWidget(m_resetButton);
        connect(m_slider, &QSlider::valueChanged, this, [this](int v) {
            if (!m_syncing) {
                setValue(fromSlider(v));
            }
        });
        connect(m_field, &QDoubleSpinBox::valueChanged, this, [this](double v) { setValue(v); });
        connect(m_resetButton, &QAbstractButton::clicked, this, [this] { setValue(m_reset); });
        setValue(reset);
    }

    std::function<void(double)> onChanged;

    [[nodiscard]] double value() const { return m_field->value(); }
    [[nodiscard]] QDoubleSpinBox* field() const { return m_field; }

    void setValue(double v) {
        v = std::clamp(v, m_min, m_max);
        const bool changed = std::abs(v - m_value) > 1e-12;
        m_value = v;
        m_syncing = true;
        m_field->setValue(v);
        m_slider->setValue(toSlider(v));
        m_syncing = false;
        if (changed && onChanged) {
            onChanged(m_field->value());
        }
    }

private:
    static constexpr int kSteps = 1000;
    [[nodiscard]] int toSlider(double v) const {
        const double t = m_log ? (std::log(v) - std::log(m_min)) / (std::log(m_max) - std::log(m_min))
                               : (v - m_min) / (m_max - m_min);
        return int(std::lround(t * kSteps));
    }
    [[nodiscard]] double fromSlider(int s) const {
        const double t = double(s) / kSteps;
        return m_log ? std::exp(std::log(m_min) + t * (std::log(m_max) - std::log(m_min))) : m_min + t * (m_max - m_min);
    }

    double m_min, m_max, m_reset;
    bool m_log;
    double m_value = std::numeric_limits<double>::quiet_NaN();
    bool m_syncing = false;
    QSlider* m_slider;
    QDoubleSpinBox* m_field;
    IconButton* m_resetButton;
};

/// Ball for tilt/rotation: dragging sets tilt direction and strength.
class TiltOrb : public QWidget {
public:
    explicit TiltOrb(QWidget* parent) : QWidget(parent) {
        setFixedSize(76, 76);
        setCursor(Qt::CrossCursor);
        setToolTip(QStringLiteral("Drag to tilt the layer"));
    }
    std::function<void(double tiltAngle, double tilt)> onDragged;

    void setState(double angle, double tiltAngle, double tilt) {
        m_angle = angle;
        m_tiltAngle = tiltAngle;
        m_tilt = tilt;
        update();
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
        const QPointF c = r.center();
        const double radius = r.width() / 2;
        QRadialGradient g(c - QPointF(radius / 3, radius / 3), radius * 1.4);
        g.setColorAt(0, Theme::color(&ThemeColors::bgElevated));
        g.setColorAt(1, Theme::color(&ThemeColors::bgControl));
        p.setPen(QPen(Theme::color(&ThemeColors::borderControl), 1));
        p.setBrush(g);
        p.drawEllipse(r);
        // Grid of the tilted layer: the circle becomes an ellipse along the tilt direction
        p.translate(c);
        p.rotate(m_tiltAngle);
        const double squash = std::cos(m_tilt * std::numbers::pi / 180);
        p.scale(1, std::max(0.02, squash));
        p.rotate(-m_angle);
        p.setPen(QPen(Theme::color(&ThemeColors::accent), 1.2 / std::max(0.2, squash)));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(0, 0), radius * 0.86, radius * 0.86);
        for (int k = 0; k < 4; ++k) {
            p.drawLine(QPointF(0, 0), QPointF(radius * 0.86, 0));
            p.rotate(90);
        }
        p.drawLine(QPointF(0, 0), QPointF(0, -radius * 0.86));
    }
    void mousePressEvent(QMouseEvent* e) override { drag(e->position()); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton) {
            drag(e->position());
        }
    }

private:
    void drag(QPointF pos) {
        const QPointF d = pos - QRectF(rect()).center();
        const double radius = width() / 2.0 - 2;
        const double dist = std::min(1.0, std::hypot(d.x(), d.y()) / radius);
        // Tilt axis perpendicular to the drag direction
        const double dir = std::atan2(d.y(), d.x()) * 180 / std::numbers::pi + 90;
        if (onDragged) {
            onDragged(std::remainder(dir, 360.0), dist * 90);
        }
    }
    double m_angle = 0, m_tiltAngle = 0, m_tilt = 0;
};

/// Field for the offset: thumbnail, dragging sets the center.
class PanPad : public QWidget {
public:
    PanPad(const QImage& thumbnail, QWidget* parent) : QWidget(parent), m_thumb(thumbnail) {
        const QSize s = thumbnail.size().scaled(74, 74, Qt::KeepAspectRatio).expandedTo(QSize(8, 8));
        setFixedSize(s + QSize(2, 2));
        setCursor(Qt::CrossCursor);
        setToolTip(QStringLiteral("Drag to move"));
    }
    std::function<void(double, double)> onDragged;
    void setPan(double x, double y) {
        m_x = x;
        m_y = y;
        update();
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        p.fillRect(r, Theme::color(&ThemeColors::bgControl));
        p.drawImage(r, m_thumb);
        p.setPen(QPen(Theme::color(&ThemeColors::borderControl), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r);
        const QPointF c = r.center();
        const QPointF target(c.x() + m_x / 10 * r.width() / 2, c.y() + m_y / 10 * r.height() / 2);
        p.setPen(QPen(Theme::color(&ThemeColors::accent), 1.5));
        p.drawLine(c, target);
        paintIcon(p, QStringLiteral("movePixels"), QRectF(target - QPointF(7, 7), QSizeF(14, 14)),
                  Theme::color(&ThemeColors::textPrimary));
    }
    void mousePressEvent(QMouseEvent* e) override { drag(e->position()); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton) {
            drag(e->position());
        }
    }

private:
    void drag(QPointF pos) {
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        if (onDragged) {
            onDragged(std::clamp((pos.x() - r.center().x()) / (r.width() / 2) * 10, -10.0, 10.0),
                      std::clamp((pos.y() - r.center().y()) / (r.height() / 2) * 10, -10.0, 10.0));
        }
    }
    QImage m_thumb;
    double m_x = 0, m_y = 0;
};

RotateZoomDialog::RotateZoomDialog(core::Document& document, QWidget* parent)
    : ModernDialog(QStringLiteral("Rotate / Zoom"), parent), m_document(document),
      m_layer(document.activeLayerIndex()), m_before(document.layer(m_layer).surface.snapshot()),
      m_source(core::readSurface(document.layer(m_layer).surface)), m_tiling(new QComboBox(this)),
      m_interpolation(new QComboBox(this)) {
    setMinimumWidth(440);
    auto* content = contentLayout();
    auto field = [this](const char* id, const QString& name, double min, double max, double reset, int dec,
                        bool log = false) {
        auto* f = new SliderField(name, min, max, reset, dec, log, this);
        f->field()->setObjectName(QString::fromLatin1(id));
        f->onChanged = [this](double) {
            if (!m_syncing) {
                m_orb->setState(m_angle->value(), m_tiltAngle->value(), m_tilt->value());
                m_pad->setPan(m_panX->value(), m_panY->value());
                schedulePreview();
            }
        };
        return f;
    };
    m_orb = new TiltOrb(this);
    QImage thumb(m_source.width(), m_source.height(), QImage::Format_ARGB32);
    for (int y = 0; y < m_source.height(); ++y) {
        std::memcpy(thumb.scanLine(y), m_source.row(y), std::size_t(m_source.width()) * 4);
    }
    m_pad = new PanPad(thumb.scaled(148, 148, Qt::KeepAspectRatio, Qt::SmoothTransformation), this);

    m_angle = field("angle", QStringLiteral("Rotate"), -180, 180, 0, 2);
    m_tiltAngle = field("tiltAngle", QStringLiteral("Tilt direction"), -180, 180, 0, 2);
    m_tilt = field("tilt", QStringLiteral("Tilt"), 0, 90, 0, 2);
    m_panX = field("panX", QStringLiteral("Pan horizontal"), -10, 10, 0, 2);
    m_panY = field("panY", QStringLiteral("Pan vertical"), -10, 10, 0, 2);
    m_zoom = field("zoom", QStringLiteral("Zoom"), 0.06, 16, 1, 2, true);
    m_quality = field("quality", QStringLiteral("Quality"), 1, 8, 2, 0);

    auto section = [&](const QString& title, QWidget* side, std::initializer_list<QWidget*> rows) {
        content->addWidget(new CaptionLabel(title, this));
        auto* row = new QHBoxLayout;
        row->setSpacing(12);
        if (side) { // fixed column so that all sliders line up
            auto* holder = new QWidget(this);
            holder->setFixedWidth(80);
            auto* holderLayout = new QVBoxLayout(holder);
            holderLayout->setContentsMargins(0, 0, 0, 0);
            holderLayout->addWidget(side, 0, Qt::AlignHCenter | Qt::AlignTop);
            row->addWidget(holder);
        }
        auto* col = new QVBoxLayout;
        col->setSpacing(6);
        for (QWidget* w : rows) {
            col->addWidget(w);
        }
        row->addLayout(col, 1);
        content->addLayout(row);
        content->addSpacing(8);
    };
    section(QStringLiteral("Pan / Rotate"), m_orb, {m_angle, m_tiltAngle, m_tilt});
    section(QStringLiteral("Pan"), m_pad, {m_panX, m_panY});
    section(QStringLiteral("Zoom"), nullptr, {m_zoom});
    section(QStringLiteral("Quality"), nullptr, {m_quality});

    m_tiling->addItems({QStringLiteral("None"), QStringLiteral("Repeat"), QStringLiteral("Reflect")});
    m_tiling->setObjectName(QStringLiteral("tiling"));
    m_interpolation->addItems({QStringLiteral("Nearest Neighbor"), QStringLiteral("Bilinear")});
    m_interpolation->setCurrentIndex(1);
    m_interpolation->setObjectName(QStringLiteral("interpolation"));
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(0);
    grid->setVerticalSpacing(8);
    grid->addWidget(formLabel(QStringLiteral("Tiling"), this), 0, 0);
    grid->addWidget(m_tiling, 0, 1, Qt::AlignLeft);
    grid->addWidget(formLabel(QStringLiteral("Interpolation"), this), 1, 0);
    grid->addWidget(m_interpolation, 1, 1, Qt::AlignLeft);
    grid->setColumnStretch(1, 1);
    content->addLayout(grid);
    addOkCancel();

    m_orb->onDragged = [this](double dir, double tilt) {
        m_tiltAngle->setValue(dir);
        m_tilt->setValue(tilt);
    };
    m_pad->onDragged = [this](double x, double y) {
        m_panX->setValue(x);
        m_panY->setValue(y);
    };
    connect(m_tiling, &QComboBox::currentIndexChanged, this, &RotateZoomDialog::schedulePreview);
    connect(m_interpolation, &QComboBox::currentIndexChanged, this, &RotateZoomDialog::schedulePreview);
    m_previewTimer.setSingleShot(true);
    m_previewTimer.setInterval(40);
    connect(&m_previewTimer, &QTimer::timeout, this, &RotateZoomDialog::preview);
    connect(this, &QDialog::rejected, this, &RotateZoomDialog::restore);
}

core::RotateZoom RotateZoomDialog::params() const {
    core::RotateZoom p;
    p.angle = m_angle->value();
    p.tiltAngle = m_tiltAngle->value();
    p.tilt = m_tilt->value();
    p.panX = m_panX->value();
    p.panY = m_panY->value();
    p.zoom = m_zoom->value();
    p.quality = int(std::lround(m_quality->value()));
    p.tiling = core::RotateZoom::Tiling(m_tiling->currentIndex());
    p.nearest = m_interpolation->currentIndex() == 0;
    return p;
}

void RotateZoomDialog::setParams(const core::RotateZoom& p) {
    m_syncing = true;
    m_angle->setValue(p.angle);
    m_tiltAngle->setValue(p.tiltAngle);
    m_tilt->setValue(p.tilt);
    m_panX->setValue(p.panX);
    m_panY->setValue(p.panY);
    m_zoom->setValue(p.zoom);
    m_quality->setValue(p.quality);
    m_tiling->setCurrentIndex(int(p.tiling));
    m_interpolation->setCurrentIndex(p.nearest ? 0 : 1);
    m_syncing = false;
    m_orb->setState(p.angle, p.tiltAngle, p.tilt);
    m_pad->setPan(p.panX, p.panY);
    preview();
}

void RotateZoomDialog::schedulePreview() { m_previewTimer.start(); }

void RotateZoomDialog::preview() {
    m_previewTimer.stop();
    restore();
    const core::RotateZoom p = params();
    if (!p.isIdentity()) {
        core::writeLayerPixels(m_document, m_layer, core::rotateZoom(m_source, p));
    }
}

void RotateZoomDialog::restore() {
    m_previewTimer.stop();
    core::TiledSurface& surface = m_document.layer(m_layer).surface;
    for (int i = 0; i < surface.tileCount(); ++i) {
        if (surface.tileAt(i) != m_before[std::size_t(i)]) {
            surface.setTileAt(i, m_before[std::size_t(i)]);
        }
    }
    m_document.notifyPixelsChanged(m_layer, m_document.bounds());
}

bool RotateZoomDialog::commit() {
    restore();
    return core::rotateZoomLayer(m_document, params());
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

// --- ColorDialog ------------------------------------------------------------------------------

/// Before/after comparison: new at the top, old at the bottom (click on "old" resets).
class ColorComparison : public QWidget {
public:
    ColorComparison(const QColor& old, QWidget* parent) : QWidget(parent), m_old(old), m_new(old) {
        setFixedSize(56, 112);
        setCursor(Qt::PointingHandCursor);
        setToolTip(QStringLiteral("Top: new color · bottom: previous color (click to restore)"));
    }
    void setNew(const QColor& c) {
        m_new = c;
        update();
    }
    std::function<void()> onReset;

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()), 10, 10);
        p.setClipPath(clip);
        paintColorWithChecker(p, QRectF(0, 0, width(), height() / 2.0), m_new, 0);
        paintColorWithChecker(p, QRectF(0, height() / 2.0, width(), height() / 2.0), m_old, 0);
        p.setClipping(false);
        p.setPen(QPen(Theme::color(&ThemeColors::borderSubtle), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
    }
    void mousePressEvent(QMouseEvent* event) override {
        if (event->position().y() > height() / 2.0 && onReset) {
            onReset();
        }
    }

private:
    QColor m_old;
    QColor m_new;
};

ColorDialog::ColorDialog(const QString& title, const QColor& color, const QVector<QColor>& palette, QWidget* parent)
    : ModernDialog(title, parent), m_editor(new ColorEditor(this)), m_comparison(new ColorComparison(color, this)) {
    setObjectName(QStringLiteral("colorDialog"));
    auto* row = new QHBoxLayout;
    row->setSpacing(20);
    auto* left = new QVBoxLayout;
    left->setSpacing(6);
    left->addWidget(new CaptionLabel(QStringLiteral("New / Old"), this));
    left->addWidget(m_comparison);
    left->addStretch(1);
    row->addLayout(left);
    m_editor->wheelPart()->setFixedSize(212, 196);
    row->addWidget(m_editor->wheelPart(), 0, Qt::AlignTop);
    m_editor->sliderPart()->setFixedWidth(260);
    row->addWidget(m_editor->sliderPart(), 0, Qt::AlignTop);
    contentLayout()->addLayout(row);

    auto* grid = new PaletteGrid(this);
    grid->setColors(palette);
    contentLayout()->addSpacing(8);
    contentLayout()->addWidget(new CaptionLabel(QStringLiteral("Palette"), this));
    contentLayout()->addWidget(grid, 0, Qt::AlignLeft);
    connect(grid, &PaletteGrid::colorClicked, this,
            [this, grid](int index, Qt::MouseButton, Qt::KeyboardModifiers) { setColor(grid->colors()[index]); });

    connect(m_editor, &ColorEditor::colorEdited, this, [this](const QColor& c) { m_comparison->setNew(c); });
    m_comparison->onReset = [this, color] { setColor(color); };
    m_editor->setColor(color);
    addOkCancel();
}

QColor ColorDialog::color() const { return m_editor->color(); }

void ColorDialog::setColor(const QColor& color) {
    m_editor->setColor(color);
    m_comparison->setNew(m_editor->color());
}

} // namespace zen::ui
