// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/effects/Effect.h>

#include <zen/core/RotateZoom.h>
#include <zen/core/TileDiffHistoryItem.h>

#include <algorithm>
#include <thread>

namespace zen::effects {

void EffectRegistry::add(std::unique_ptr<Effect> effect) { m_effects.push_back(std::move(effect)); }

const Effect* EffectRegistry::byId(const std::string& id) const {
    for (const auto& e : m_effects) {
        if (e->info().id == id) {
            return e.get();
        }
    }
    return nullptr;
}

const EffectRegistry& EffectRegistry::builtin() {
    static const EffectRegistry registry = [] {
        EffectRegistry r;
        registerAdjustments(r);
        registerBlurEffects(r);
        registerPhotoEffects(r);
        registerDistortEffects(r);
        registerRenderEffects(r);
        registerArtisticEffects(r);
        return r;
    }();
    return registry;
}

const std::vector<CatalogEntry>& effectCatalog() {
    static const std::vector<CatalogEntry> kCatalog = {
        {"ADJ-10", "Invert Alpha", "Adjustments", false, "Ctrl+Alt+I"},
        {"ADJ-01", "Auto-Level", "Adjustments", false, "Ctrl+Shift+L"},
        {"ADJ-11", "Exposure", "Adjustments", true, ""},
        {"ADJ-06", "Invert Colors", "Adjustments", false, "Ctrl+Shift+I"},
        {"ADJ-05", "Hue / Saturation", "Adjustments", true, "Ctrl+Shift+U"},
        {"ADJ-03", "Brightness / Contrast", "Adjustments", true, "Ctrl+Shift+T"},
        {"ADJ-04", "Curves", "Adjustments", true, "Ctrl+Shift+M"},
        {"ADJ-12", "Highlights / Shadows", "Adjustments", true, ""},
        {"ADJ-02", "Black and White", "Adjustments", false, "Ctrl+Shift+G"},
        {"ADJ-09", "Sepia", "Adjustments", true, "Ctrl+Shift+E"},
        {"ADJ-13", "Temperature / Tint", "Adjustments", true, ""},
        {"ADJ-08", "Posterize", "Adjustments", true, "Ctrl+Shift+P"},
        {"ADJ-07", "Levels", "Adjustments", true, "Ctrl+L"},
        {"FX-COL-01", "Ordered Dithering", "Color", true, ""},
        {"FX-COL-02", "Quantize / Dither", "Color", true, ""},
        {"FX-PHOTO-06", "Straighten", "Photo", true, ""},
        {"FX-PHOTO-01", "Glow", "Photo", true, ""},
        {"FX-PHOTO-04", "Soften Portrait", "Photo", true, ""},
        {"FX-PHOTO-02", "Red Eye Removal", "Photo", true, ""},
        {"FX-PHOTO-03", "Sharpen", "Photo", true, ""},
        {"FX-PHOTO-05", "Vignette", "Photo", true, ""},
        {"FX-ART-03", "Pencil Sketch", "Artistic", true, ""},
        {"FX-ART-04", "Stained Glass", "Artistic", true, ""},
        {"FX-ART-05", "Linocut", "Artistic", true, ""},
        {"FX-ART-06", "Mosaic", "Artistic", true, ""},
        {"FX-ART-02", "Oil Painting", "Artistic", true, ""},
        {"FX-ART-07", "Pointillism", "Artistic", true, ""},
        {"FX-ART-08", "Ink Sketch", "Artistic", true, ""},
        {"FX-OBJ-02", "Drop Shadow", "Object", true, ""},
        {"FX-NOISE-01", "Add Noise", "Noise", true, ""},
        {"FX-NOISE-03", "Reduce Noise", "Noise", true, ""},
        {"FX-REND-02", "Julia Fractal", "Render", true, ""},
        {"FX-REND-03", "Mandelbrot Fractal", "Render", true, ""},
        {"FX-REND-05", "Turbulence", "Render", true, ""},
        {"FX-REND-01", "Clouds", "Render", true, ""},
        {"FX-STYL-02", "Emboss", "Stylize", true, ""},
        {"FX-STYL-04", "Engrave", "Stylize", true, ""},
        {"FX-STYL-05", "Halftone", "Stylize", true, ""},
        {"FX-STYL-01", "Edge Detect", "Stylize", true, ""},
        {"FX-STYL-03", "Outline", "Stylize", true, ""},
        {"FX-BLUR-04", "Motion Blur", "Blurs", true, ""},
        {"FX-BLUR-01", "Bokeh", "Blurs", true, ""},
        {"FX-BLUR-03", "Gaussian Blur", "Blurs", true, ""},
        {"FX-BLUR-09", "Median", "Blurs", true, ""},
        {"FX-BLUR-06", "Surface Blur", "Blurs", true, ""},
        {"FX-BLUR-10", "Box Blur", "Blurs", true, ""},
        {"FX-BLUR-05", "Radial Blur", "Blurs", true, ""},
        {"FX-BLUR-11", "Unfocus", "Blurs", true, ""},
        {"FX-BLUR-02", "Fragment", "Blurs", true, ""},
        {"FX-BLUR-08", "Zoom Blur", "Blurs", true, ""},
        {"FX-DIST-02", "Dents", "Distort", true, ""},
        {"FX-DIST-04", "Pixelate", "Distort", true, ""},
        {"FX-DIST-06", "Tile Reflection", "Distort", true, ""},
        {"FX-DIST-08", "Crystallize", "Distort", true, ""},
        {"FX-DIST-09", "Spherize", "Distort", true, ""},
        {"FX-DIST-03", "Frosted Glass", "Distort", true, ""},
        {"FX-DIST-10", "Morphology", "Distort", true, ""},
        {"FX-DIST-05", "Polar Inversion", "Distort", true, ""},
        {"FX-DIST-07", "Twist", "Distort", true, ""},
        {"FX-DIST-11", "Waves", "Distort", true, ""},
        {"FX-DIST-01", "Bulge", "Distort", true, ""},
    };
    return kCatalog;
}

const std::vector<std::string>& effectCategories() {
    static const std::vector<std::string> kCategories = {
        "Color", "Photo", "Artistic", "Object", "Noise", "Render", "Stylize",
        "Blurs", "Distort"};
    return kCategories;
}

bool runEffect(const Effect& effect, const core::ImageBuffer& src, core::ImageBuffer& dst,
               const PropertyValues& values, EffectEnvironment env, const core::Selection& selection,
               const std::atomic<bool>* cancel, int threads) {
    dst = src;
    env.imageSize = src.size;
    const core::Rect image = core::Rect::fromSize(src.size);
    env.bounds = selection.isEmpty() ? image : selection.bounds().intersected(image);
    if (env.bounds.isEmpty()) {
        return true;
    }
    const std::shared_ptr<const void> prepared = effect.prepare(src, values, env);
    if (cancel && cancel->load()) {
        return false;
    }

    // Row bands; the threads fetch the next free band.
    constexpr int kBand = 32;
    const int bands = (env.bounds.height + kBand - 1) / kBand;
    std::atomic<int> next{0};
    auto worker = [&] {
        for (int b = next.fetch_add(1); b < bands; b = next.fetch_add(1)) {
            if (cancel && cancel->load(std::memory_order_relaxed)) {
                return;
            }
            const int top = env.bounds.y + b * kBand;
            const core::Rect rect{env.bounds.x, top, env.bounds.width, std::min(kBand, env.bounds.bottom() - top)};
            effect.render(RenderContext{src, dst, rect, values, env, prepared.get(), cancel});
        }
    };
    const unsigned hw = std::max(1U, std::thread::hardware_concurrency());
    const int count = std::clamp(threads > 0 ? threads : int(hw), 1, std::max(1, bands));
    std::vector<std::thread> pool;
    pool.reserve(std::size_t(count - 1));
    for (int i = 1; i < count; ++i) {
        pool.emplace_back(worker);
    }
    worker();
    for (std::thread& t : pool) {
        t.join();
    }
    if (cancel && cancel->load()) {
        return false;
    }

    // Outside a shaped selection (ellipse, lasso), restore the initial state.
    if (!selection.isEmpty() && !selection.isRectangle()) {
        for (int y = env.bounds.top(); y < env.bounds.bottom(); ++y) {
            int x = env.bounds.left();
            for (const core::Span& s : selection.row(y)) {
                for (; x < std::min(s.x0, env.bounds.right()); ++x) {
                    dst.at(x, y) = src.at(x, y);
                }
                x = std::max(x, s.x1);
            }
            for (; x < env.bounds.right(); ++x) {
                dst.at(x, y) = src.at(x, y);
            }
        }
    }
    return true;
}

bool applyEffect(core::Document& document, const Effect& effect, const PropertyValues& values,
                 const EffectEnvironment& env) {
    const int index = document.activeLayerIndex();
    core::TiledSurface& surface = document.layer(index).surface;
    const auto before = surface.snapshot();
    const core::ImageBuffer src = core::readSurface(surface);
    core::ImageBuffer dst;
    runEffect(effect, src, dst, values, env, document.selection());
    core::writeLayerPixels(document, index, dst);
    const EffectInfo info = effect.info();
    auto item = core::TileDiffHistoryItem::create(info.name, info.category == "Adjustments" ? "adjustment" : "effect",
                                                  index, before, surface);
    if (!item) {
        return false;
    }
    document.history().push(std::move(item));
    return true;
}

} // namespace zen::effects
