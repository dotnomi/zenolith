// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>
#include <zen/core/ImageOperations.h>
#include <zen/core/RotateZoom.h>
#include <zen/core/TiledSurface.h>
#include <zen/io/FileType.h>

#include <QDialog>
#include <QImage>
#include <QStringList>
#include <QTimer>

#include <thread>

#include <functional>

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
    /// `result` for buttons that do not close the dialog (e.g. "Reset").
    static constexpr int kKeepOpen = -1000;
    /// Adds a button to the footer. The first primary one becomes the default (Enter).
    QPushButton* addButton(const QString& text, bool primary, int result);
    /// OK + Cancel.
    void addOkCancel();
    /// Widget at the left end of the footer (e.g. a note or a count).
    void setFooterWidget(QWidget* widget);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    bool m_frameless;
    QLabel* m_title;
    QLabel* m_subtitle;
    QVBoxLayout* m_content;
    QHBoxLayout* m_buttons;
    QHBoxLayout* m_footer = nullptr;
    int m_footerHeight = 64;
};

/// Question or message. Returns the index of the chosen button, -1 on cancel (Esc).
int showMessage(QWidget* parent, const QString& title, const QString& text, const QStringList& buttons,
                int primaryIndex = 0);

/// Save prompt on close: 0 = Save, 1 = Don't Save, -1 = Cancel.
int askSaveChanges(QWidget* parent, const QString& documentName);

/// SHELL-12: several unsaved images at once. 0 = save all, 1 = discard, -1 = cancel.
/// A click on a thumbnail calls `show(index)` (show the image in the main window).
struct UnsavedImage {
    QString name;
    QImage thumbnail;
};
int askSaveImages(QWidget* parent, const QList<UnsavedImage>& images, int selected,
                  const std::function<void(int)>& show);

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

/// DLG-ROTZOOM "Rotate / Zoom" (LAY-08) with live preview on the active layer.
class RotateZoomDialog : public ModernDialog {
    Q_OBJECT
public:
    RotateZoomDialog(core::Document& document, QWidget* parent);
    [[nodiscard]] core::RotateZoom params() const;
    void setParams(const core::RotateZoom& params);
    /// After exec(): revert the preview and apply it as a history step.
    bool commit();

private:
    void schedulePreview();
    void preview();
    void restore();

    core::Document& m_document;
    int m_layer;
    std::vector<core::TilePtr> m_before;
    core::ImageBuffer m_source;
    class SliderField* m_angle;
    class SliderField* m_tiltAngle;
    class SliderField* m_tilt;
    class SliderField* m_panX;
    class SliderField* m_panY;
    class SliderField* m_zoom;
    class SliderField* m_quality;
    class TiltOrb* m_orb;
    class PanPad* m_pad;
    QComboBox* m_tiling;
    QComboBox* m_interpolation;
    QTimer m_previewTimer;
    bool m_syncing = false;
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
    /// "More >>": show sliders for RGB, HSV and transparency (remembered).
    void setExpanded(bool expanded);
    [[nodiscard]] bool isExpanded() const;

private:
    class ColorEditor* m_editor;
    class ColorComparison* m_comparison;
    QPushButton* m_more;
};

/// DLG-SAVEOPT as in the original: on the left the settings generated from the property schema with
/// "Defaults", on the right the preview of the encoded (and re-read) image with
/// file size. Encoding runs in a background thread.
/// IMG-11 "Image ▸ Color Profile" as in the original 5.2: current profile, new profile (sRGB, Adobe RGB
/// (1998), Display P3, Rec. 2020, ProPhoto RGB or from file), save profile; Convert
/// converts the pixels, Assign only changes the profile.
class ColorProfileDialog : public ModernDialog {
    Q_OBJECT

public:
    enum class Choice { Cancel, Convert, Assign };
    ColorProfileDialog(const QByteArray& current, QWidget* parent);
    [[nodiscard]] Choice choice() const { return m_choice; }
    /// Chosen profile (ICC); empty = sRGB (without embedded profile).
    [[nodiscard]] QByteArray chosenProfile() const;
    /// Bundled profiles: name and ICC (sRGB = empty).
    [[nodiscard]] static QList<QPair<QString, QByteArray>> builtinProfiles();
    /// Name of a profile (empty = sRGB).
    [[nodiscard]] static QString profileName(const QByteArray& icc);
    void selectProfile(const QString& name); ///< for tests

private:
    void updateButtons();

    QByteArray m_current;
    class QComboBox* m_combo;
    QPushButton* m_convert;
    QPushButton* m_assign;
    QList<QByteArray> m_profiles; ///< parallel to m_combo
    Choice m_choice = Choice::Cancel;
};

class SaveOptionsDialog : public ModernDialog {
    Q_OBJECT

public:
    SaveOptionsDialog(const io::FileType& type, const core::Document& document, io::PropertyValues initial,
                      QWidget* parent);
    ~SaveOptionsDialog() override;

    [[nodiscard]] io::PropertyValues values() const;
    [[nodiscard]] class PropertyForm* form() const { return m_form; }
    /// Waits until the preview for the current state is finished (tests).
    bool waitForPreview(int timeoutMs = 10000);

private:
    void schedule();
    void startEncode();
    void showResult(int generation, qint64 size, const QImage& image, const QString& error);

    const io::FileType& m_type;
    const core::Document& m_document;
    class PropertyForm* m_form;
    QLabel* m_sizeChip;
    QLabel* m_preview;
    QTimer m_timer;
    std::thread m_worker;
    int m_generation = 0;
    int m_shown = -1;
};

/// DLG-ABOUT
class AboutDialog : public ModernDialog {
    Q_OBJECT

public:
    explicit AboutDialog(QWidget* parent);
    /// Result of exec(): "What's New" chosen.
    static constexpr int kShowNews = 2;
};

/// Memory size as text ("7.9 MB").
[[nodiscard]] QString formatBytes(double bytes);

} // namespace zen::ui
