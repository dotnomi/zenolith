// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>
#include <zen/core/Selection.h>
#include <zen/core/Transform.h>
#include <zen/effects/Property.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace zen::effects {

/// Menu an entry belongs to: "Adjustments" or a submenu of "Effects".
struct EffectInfo {
    std::string id;          ///< stable, e.g. "gaussian-blur"
    std::string inventoryId; ///< feature ID, e.g. "FX-BLUR-03"
    std::string name;        ///< name without "…"; also the history entry
    std::string category;    ///< "Adjustments" or submenu, e.g. "Blurs"
    bool hasDialog = true;   ///< menu text with "…"
    std::string shortcut;    ///< Qt notation, e.g. "Ctrl+Shift+G"
    std::string icon;        ///< resources/icons (empty = none)
};

/// Environment of a run.
struct EffectEnvironment {
    core::ColorBgra primary = core::ColorBgra::black();
    core::ColorBgra secondary = core::ColorBgra::white();
    core::Size imageSize;
    core::Rect bounds; ///< selection rectangle or the whole image
};

/// A piece of work: compute rows of `rect` from `src` into `dst`.
struct RenderContext {
    const core::ImageBuffer& src;
    core::ImageBuffer& dst;
    core::Rect rect;
    const PropertyValues& values;
    const EffectEnvironment& env;
    const void* prepared; ///< result of Effect::prepare (or nullptr)
    const std::atomic<bool>* cancel;

    [[nodiscard]] bool cancelled() const { return cancel && cancel->load(std::memory_order_relaxed); }
};

class Effect {
public:
    virtual ~Effect() = default;
    [[nodiscard]] virtual EffectInfo info() const = 0;
    [[nodiscard]] virtual PropertySchema schema() const { return {}; }
    /// Once per run before rendering (e.g. histogram, noise tables). Runs in the worker.
    [[nodiscard]] virtual std::shared_ptr<const void> prepare(const core::ImageBuffer& /*src*/,
                                                              const PropertyValues& /*values*/,
                                                              const EffectEnvironment& /*env*/) const {
        return nullptr;
    }
    /// Computes ctx.rect; called in parallel for separate row bands.
    virtual void render(const RenderContext& ctx) const = 0;
};

class EffectRegistry {
public:
    void add(std::unique_ptr<Effect> effect);
    [[nodiscard]] const Effect* byId(const std::string& id) const;
    [[nodiscard]] const std::vector<std::unique_ptr<Effect>>& all() const { return m_effects; }
    /// All built-in adjustments and effects.
    [[nodiscard]] static const EffectRegistry& builtin();

private:
    std::vector<std::unique_ptr<Effect>> m_effects;
};

/// Applies `effect` to `src`. `dst` receives a copy of `src` in which the selection area (or
/// the whole image) has been computed; outside the selection everything stays the same.
/// Returns false if `cancel` was set. `threads` = 0: all cores.
bool runEffect(const Effect& effect, const core::ImageBuffer& src, core::ImageBuffer& dst,
               const PropertyValues& values, EffectEnvironment env, const core::Selection& selection,
               const std::atomic<bool>* cancel = nullptr, int threads = 0);

/// A menu entry as in the original 5.2, even if it is not implemented yet.
struct CatalogEntry {
    std::string inventoryId;
    std::string name;
    std::string category; ///< "Adjustments" or a submenu of "Effects"
    bool hasDialog = true;
    std::string shortcut;
};
/// Adjustments in menu order, then all effects (alphabetical within each submenu).
[[nodiscard]] const std::vector<CatalogEntry>& effectCatalog();
/// Submenus of "Effects" in menu order.
[[nodiscard]] const std::vector<std::string>& effectCategories();

/// Applies an effect to the active layer (within the selection) and adds a history step
/// named after the effect. Returns false if nothing changed.
bool applyEffect(core::Document& document, const Effect& effect, const PropertyValues& values,
                 const EffectEnvironment& env);

// Registration per file
void registerAdjustments(EffectRegistry& registry);
void registerBlurEffects(EffectRegistry& registry);
void registerPhotoEffects(EffectRegistry& registry);
void registerDistortEffects(EffectRegistry& registry);
void registerRenderEffects(EffectRegistry& registry);
void registerArtisticEffects(EffectRegistry& registry);

} // namespace zen::effects
