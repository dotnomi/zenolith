// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/effects/Effect.h>
#include <zen/ui/Dialogs.h>

#include <QHash>
#include <QTimer>

#include <atomic>
#include <functional>
#include <thread>

namespace zen::ui {

/// Effect dialog generated from the property schema with live preview on
/// the canvas. Rendering runs in a background thread; every change cancels the
/// running pass. Cancel restores the layer.
class EffectDialog : public ModernDialog {
    Q_OBJECT

public:
    EffectDialog(const effects::Effect& effect, core::Document& document, effects::PropertyValues initial,
                 effects::EffectEnvironment env, QWidget* parent);
    ~EffectDialog() override;

    [[nodiscard]] const effects::PropertyValues& values() const { return m_values; }
    /// Sets a number value via the corresponding field (like user input).
    void setNumber(const QString& id, double value);
    /// Waits until the preview for the current state is finished (tests).
    bool waitForPreview(int timeoutMs = 5000);
    /// After exec(): revert the preview and apply it as a history step.
    bool commit();

private:
    void build();
    void buildCurves();
    void buildLevels();
    [[nodiscard]] QImage sourceThumbnail() const;
    void valueChanged();
    void schedulePreview();
    void startRender();
    void stopWorker();
    void restore();
    void applyResult(int generation, bool ok, const core::ImageBuffer& result);

    const effects::Effect& m_effect;
    core::Document& m_document;
    effects::PropertySchema m_schema;
    effects::PropertyValues m_values;
    effects::EffectEnvironment m_env;
    int m_layer;
    std::vector<core::TilePtr> m_before;
    core::ImageBuffer m_source;
    QHash<QString, std::function<void(double)>> m_setters;
    class PropertyForm* m_form = nullptr;
    QTimer m_previewTimer;
    std::thread m_worker;
    std::atomic<bool> m_cancel{false};
    int m_generation = 0;
    int m_shown = -1;
    bool m_rendering = false; ///< worker is currently rendering (result arrives via applyResult)
};

/// Opens the dialog (if needed) and applies the effect; remembers the values for
/// "Repeat". Returns true if a history step was created.
bool runEffectInteractive(const effects::Effect& effect, core::Document& document,
                          const effects::EffectEnvironment& env, QWidget* parent, bool repeat = false);

/// Last applied effect with a dialog (for Effects ▸ Repeat), otherwise nullptr.
[[nodiscard]] const effects::Effect* lastEffect();

} // namespace zen::ui
