// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

#include <zen/core/Document.h>

#include <memory>
#include <string>
#include <vector>

namespace zen::core {

/// History entry for changes to the whole layer stack. Layers share their tiles
/// (copy-on-write), so the snapshot only costs the changed tiles.
class LayerStackHistoryItem final : public HistoryItem {
public:
    LayerStackHistoryItem(std::string name, std::string iconName, std::vector<Layer> before, int activeBefore,
                          std::vector<Layer> after, int activeAfter);

    [[nodiscard]] std::string name() const override { return m_name; }
    [[nodiscard]] std::string iconName() const override { return m_icon; }
    void undo(Document& document) override;
    void redo(Document& document) override;
    [[nodiscard]] std::size_t memoryUsage() const override;

private:
    std::string m_name;
    std::string m_icon;
    std::vector<Layer> m_before;
    std::vector<Layer> m_after;
    int m_activeBefore;
    int m_activeAfter;
};

/// "Image ▸ Color Profile" (IMG-11): embedded profile (empty = sRGB) and, when converting, the
/// converted layers in one history step.
class ColorProfileHistoryItem final : public HistoryItem {
public:
    ColorProfileHistoryItem(std::string name, std::vector<std::uint8_t> iccBefore, std::vector<std::uint8_t> iccAfter,
                            std::vector<Layer> layersBefore = {}, std::vector<Layer> layersAfter = {},
                            int active = 0);

    [[nodiscard]] std::string name() const override { return m_name; }
    [[nodiscard]] std::string iconName() const override { return "winColors"; }
    void undo(Document& document) override;
    void redo(Document& document) override;
    [[nodiscard]] std::size_t memoryUsage() const override;

private:
    void apply(Document& document, const std::vector<std::uint8_t>& icc, const std::vector<Layer>& layers);

    std::string m_name;
    std::vector<std::uint8_t> m_iccBefore;
    std::vector<std::uint8_t> m_iccAfter;
    std::vector<Layer> m_layersBefore;
    std::vector<Layer> m_layersAfter;
    int m_active;
};

/// IMG-11 "Assign": change only the profile, pixels stay ("Assign Color Profile").
void assignColorProfile(Document& document, std::vector<std::uint8_t> icc);
/// IMG-11 "Convert": set the profile and already converted layers ("Convert Color Profile").
void convertColorProfile(Document& document, std::vector<std::uint8_t> icc, std::vector<Layer> converted);

/// "Image ▸ Flatten" (IMG-10). Creates a history entry.
/// Returns false if the image has only one layer.
bool flattenDocument(Document& document);

} // namespace zen::core
