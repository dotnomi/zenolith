// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Property.h>

#include <QHash>
#include <QImage>
#include <QWidget>

#include <functional>

class QLabel;
class QVBoxLayout;

namespace zen::ui {

/// Form generated from a property schema: slider with number field and
/// "Reset", angle wheel, center field, choice, checkbox, color, "Randomize",
/// hints and tabs. Shared by effect and save dialogs.
class PropertyForm : public QWidget {
    Q_OBJECT

public:
    /// thumbnail: thumbnail for center fields (may be empty).
    PropertyForm(core::PropertySchema schema, core::PropertyValues values, QImage thumbnail, QWidget* parent);

    [[nodiscard]] const core::PropertyValues& values() const { return m_values; }
    [[nodiscard]] const core::PropertySchema& schema() const { return m_schema; }
    /// Sets a number value via the corresponding field (like user input).
    void setNumber(const QString& id, double value);
    /// All fields to the default values of the schema ("Defaults").
    void resetToDefaults();
    /// Field for an ID (for tests and special cases).
    [[nodiscard]] QWidget* field(const QString& id) const { return m_fields.value(id); }

signals:
    void changed();

private:
    void build();
    QWidget* createField(const core::Property& p, QWidget* parent);
    void updateEnabled();
    void emitChanged();

    core::PropertySchema m_schema;
    core::PropertyValues m_values;
    QImage m_thumbnail;
    QHash<QString, std::function<void(double)>> m_setters;
    QHash<QString, QWidget*> m_fields;
    bool m_linking = false;
};

/// Small gray caption above a field.
[[nodiscard]] QLabel* fieldCaption(const QString& text, QWidget* parent);

} // namespace zen::ui
