// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractButton>
#include <QLabel>
#include <QPointer>
#include <QWidget>

class QAction;
class QHBoxLayout;

namespace zen::ui {

/// Icon button in the modern style.
///  - Ghost:  without background, hover highlights, active = bgSelected + accent icon
///  - Tool:   tool button, active = accent area with white icon
///  - Window: round window button (minimize, maximize, close)
///  - Segment: part of a SegmentGroup, active = raised area
class IconButton : public QAbstractButton {
    Q_OBJECT

public:
    enum class Variant { Ghost, Tool, Window, Segment };

    IconButton(const QString& iconName, Variant variant = Variant::Ghost, QWidget* parent = nullptr);

    void setIconName(const QString& name);
    [[nodiscard]] QString iconName() const { return m_iconName; }
    void setButtonSize(int size);
    void setIconSize(int size);
    /// Takes over text (tooltip), shortcut, state and triggering of a QAction.
    void setAction(QAction* action);
    [[nodiscard]] QAction* action() const { return m_action; }

    [[nodiscard]] QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void syncFromAction();

    QString m_iconName;
    Variant m_variant;
    int m_size;
    int m_iconSize;
    bool m_hover = false;
    QPointer<QAction> m_action;
};

/// Group of segment buttons in a shared, rounded area.
class SegmentGroup : public QWidget {
    Q_OBJECT

public:
    explicit SegmentGroup(QWidget* parent = nullptr);
    IconButton* addButton(const QString& iconName, QAction* action = nullptr);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QHBoxLayout* m_layout;
};

/// Chip: filled area with optional icon, label, value and arrow (context bar).
class Chip : public QAbstractButton {
    Q_OBJECT

public:
    explicit Chip(QWidget* parent = nullptr);

    void setIconName(const QString& name);
    void setLabel(const QString& label);
    void setValue(const QString& value);
    void setAccent(bool accent); ///< tool chip: bgSelected + accent color
    void setShowChevron(bool show);
    void setCompact(bool compact); ///< smaller height (status bar)

    [[nodiscard]] QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QString m_iconName;
    QString m_label;
    QString m_value;
    bool m_accent = false;
    bool m_chevron = true;
    bool m_compact = false;
    bool m_hover = false;
};

/// Switch (instead of a checkbox).
class Switch : public QAbstractButton {
    Q_OBJECT

public:
    explicit Switch(QWidget* parent = nullptr);
    [[nodiscard]] QSize sizeHint() const override { return {36, 20}; }

protected:
    void paintEvent(QPaintEvent* event) override;
};

/// Section heading in dialogs ("PIXEL SIZE").
class CaptionLabel : public QLabel {
    Q_OBJECT

public:
    explicit CaptionLabel(const QString& text, QWidget* parent = nullptr);
};

/// Vertical separator (16 px) between button groups.
class Divider : public QWidget {
    Q_OBJECT

public:
    explicit Divider(QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* event) override;
};

/// Round color swatch with rounded corners (primary/secondary color, palette).
void paintSwatch(class QPainter& p, const QRectF& rect, const QColor& color, qreal radius);

} // namespace zen::ui
