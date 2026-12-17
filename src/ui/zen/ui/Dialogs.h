// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>
#include <zen/core/ImageOperations.h>
#include <zen/io/FileType.h>

#include <QDialog>
#include <QStringList>
#include <QTimer>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLineEdit;
class QRadioButton;
class QDoubleSpinBox;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class QVBoxLayout;

namespace zen::ui {

class IconButton;

/// Base frame of all dialogs: title with subtitle, content with 20 px
/// padding, separated footer with buttons on the right. Without a system title bar
/// frameless with rounded corners.
class ModernDialog : public QDialog {
    Q_OBJECT

public:
    ModernDialog(const QString& title, QWidget* parent);

    void setSubtitle(const QString& subtitle);
    [[nodiscard]] QVBoxLayout* contentLayout() const { return m_content; }
    /// Adds a button to the footer. The first primary one becomes the default (Enter).
    QPushButton* addButton(const QString& text, bool primary, int result);
    /// OK + Cancel.
    void addOkCancel();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    bool m_frameless;
    QLabel* m_title;
    QLabel* m_subtitle;
    QVBoxLayout* m_content;
    QHBoxLayout* m_buttons;
    int m_footerHeight = 64;
};

/// Question or message. Returns the index of the chosen button, -1 on cancel (Esc).
int showMessage(QWidget* parent, const QString& title, const QString& text, const QStringList& buttons,
                int primaryIndex = 0);

/// Save prompt on close: 0 = Save, 1 = Don't Save, -1 = Cancel.
int askSaveChanges(QWidget* parent, const QString& documentName);

/// DLG-FLATTEN: true = flatten.
bool askFlatten(QWidget* parent);

void showError(QWidget* parent, const QString& title, const QString& text);

/// DLG-NEW
class NewImageDialog : public ModernDialog {
    Q_OBJECT

public:
    NewImageDialog(core::Size initial, double dpi, QWidget* parent);

    [[nodiscard]] core::Size imageSize() const;
    [[nodiscard]] double dpi() const;

protected:
    /// For "Resize" and "Canvas Size", which use the same fields.
    NewImageDialog(const QString& title, core::Size initial, double dpi, bool linked, QWidget* parent);
    void setImageSize(core::Size size);
    void setFieldsEnabled(bool enabled);
    /// After every change of the pixel dimensions (e.g. update the percent field).
    virtual void pixelSizeChanged() {}

private:
    void onPixelsChanged(bool widthChanged);
    void onPrintChanged(bool widthChanged);
    void onResolutionChanged();
    void syncPrintFromPixels();
    void updateSubtitle();
    [[nodiscard]] double pixelsPerUnit() const; ///< pixels per chosen print unit

    QSpinBox* m_width;
    QSpinBox* m_height;
    QDoubleSpinBox* m_resolution;
    QComboBox* m_resolutionUnit;
    QComboBox* m_printUnit;
    QDoubleSpinBox* m_printWidth;
    QDoubleSpinBox* m_printHeight;
    IconButton* m_linkPixels;
    IconButton* m_linkPrint;
    double m_aspect = 1.0;
    bool m_updating = false;
};

/// DLG-RESIZE: Image ▸ Resize. By percentage or absolute, interpolation, gamma correction.
class ResizeImageDialog : public NewImageDialog {
    Q_OBJECT
public:
    ResizeImageDialog(core::Size current, double dpi, QWidget* parent);
    [[nodiscard]] core::ResamplingMode resamplingMode() const;
    [[nodiscard]] bool gammaCorrect() const;

protected:
    void pixelSizeChanged() override;

private:
    core::Size m_original;
    QRadioButton* m_byPercent;
    QDoubleSpinBox* m_percent;
    QComboBox* m_resampling;
    QCheckBox* m_gamma;
    bool m_syncing = false;
};

/// DLG-CANVAS: Image ▸ Canvas Size. Like DLG-RESIZE, plus anchor (3 × 3) and fill.
class CanvasSizeDialog : public NewImageDialog {
    Q_OBJECT
public:
    CanvasSizeDialog(core::Size current, double dpi, core::ColorBgra primary, core::ColorBgra secondary,
                     QWidget* parent);
    [[nodiscard]] core::Anchor anchor() const;
    void setAnchor(core::Anchor anchor);
    /// nullopt = transparent
    [[nodiscard]] std::optional<core::ColorBgra> fill() const;

protected:
    void pixelSizeChanged() override;

private:
    core::Size m_original;
    QRadioButton* m_byPercent;
    QDoubleSpinBox* m_percent;
    QComboBox* m_anchorCombo;
    QButtonGroup* m_anchorButtons;
    QComboBox* m_fill;
    core::ColorBgra m_primary;
    core::ColorBgra m_secondary;
    bool m_syncing = false;
};

/// DLG-LAYERPROPS: name, visible, blend mode, opacity with live preview in the image.
/// Cancel restores the initial state; OK creates a history entry.
class LayerPropertiesDialog : public ModernDialog {
    Q_OBJECT
public:
    LayerPropertiesDialog(core::Document& document, int layerIndex, QWidget* parent);
    [[nodiscard]] core::LayerProperties properties() const;
    /// Applies the result (after exec()): revert the preview and set it as a history step.
    bool commit();

private:
    void preview();

    core::Document& m_document;
    int m_index;
    core::LayerProperties m_original;
    QLineEdit* m_name;
    QSlider* m_opacitySlider;
    QSpinBox* m_opacity;
    QComboBox* m_blend;
    QCheckBox* m_visible;
};

/// DLG-COLOR: pick a color with color wheel, sliders, hex, transparency and palette.
/// Shows old and new color side by side; Cancel leaves the color unchanged.
/// Still open ⚠︎: "Less/More" toggle and screen color picker (needs the desktop portal).
class ColorDialog : public ModernDialog {
    Q_OBJECT

public:
    ColorDialog(const QString& title, const QColor& color, const QVector<QColor>& palette, QWidget* parent);
    [[nodiscard]] QColor color() const;
    void setColor(const QColor& color);

private:
    class ColorEditor* m_editor;
    class ColorComparison* m_comparison;
};

/// DLG-SAVEOPT: generated from a format's property schema, with file size.
class SaveOptionsDialog : public ModernDialog {
    Q_OBJECT

public:
    SaveOptionsDialog(const io::FileType& type, const core::Document& document, io::PropertyValues initial,
                      QWidget* parent);

    [[nodiscard]] io::PropertyValues values() const { return m_values; }

private:
    void updateFileSize();

    const io::FileType& m_type;
    const core::Document& m_document;
    io::PropertyValues m_values;
    QLabel* m_sizeChip;
    QTimer m_timer;
};

/// DLG-ABOUT
class AboutDialog : public ModernDialog {
    Q_OBJECT

public:
    explicit AboutDialog(QWidget* parent);
};

/// Memory size as text ("7.9 MB").
[[nodiscard]] QString formatBytes(double bytes);

} // namespace zen::ui
