// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/io/SaveOptions.h>

#include <zen/core/Compositor.h>

#include <algorithm>
#include <string>

namespace zen::io::saveopt {

Property bitDepth(const std::vector<int>& depths) {
    std::vector<std::string> labels{"Auto-detect"};
    for (int d : depths) {
        labels.push_back(std::to_string(d) + "-Bit");
    }
    return Property::choice("bitDepth", "Bit depth", labels, 0);
}

int chosenDepth(const PropertyValues& v, const std::vector<int>& depths) {
    const int i = v.choice("bitDepth");
    return i <= 0 || i > int(depths.size()) ? 0 : depths[std::size_t(i - 1)];
}

std::vector<int> indexedEntries(const std::vector<int>& depths) {
    std::vector<int> out;
    for (std::size_t i = 0; i < depths.size(); ++i) {
        if (depths[i] <= 8) {
            out.push_back(int(i) + 1);
        }
    }
    return out;
}

void addQuantizer(PropertySchema& schema, bool threshold, const std::string& choiceId,
                  const std::vector<int>& enabledFor) {
    auto gate = [&](Property p) {
        return choiceId.empty() ? std::move(p) : std::move(p).enabledFor(choiceId, enabledFor);
    };
    schema.push_back(gate(Property::choice("quantizer", "Quantization algorithm", {"Median Cut", "Octree"}, 1)));
    schema.push_back(gate(Property::integer("dither", "Dithering level", 0, 8, 7)));
    if (threshold) {
        schema.push_back(gate(Property::integer("threshold", "Transparency threshold", 0, 255, 128)));
        schema.push_back(gate(Property::note("Pixels with an alpha value below the threshold become fully transparent.")));
    }
}

core::QuantizeOptions quantizeOptions(const PropertyValues& v, int maxColors, bool transparency) {
    core::QuantizeOptions o;
    o.maxColors = maxColors;
    o.method = v.choice("quantizer") == 0 ? core::QuantizeMethod::MedianCut : core::QuantizeMethod::Octree;
    o.ditherLevel = v.integer("dither");
    o.alphaThreshold = v.has("threshold") ? v.integer("threshold") : 128;
    o.allowTransparency = transparency;
    return o;
}

Property convertToSrgb() { return Property::flag("srgb", "Convert to sRGB", true); }

void packIndices(const std::uint8_t* indices, int width, int bits, std::uint8_t* out) {
    if (bits == 8) {
        std::copy(indices, indices + width, out);
        return;
    }
    const int perByte = 8 / bits;
    const std::size_t bytes = packedRowBytes(width, bits);
    std::fill(out, out + bytes, std::uint8_t(0));
    for (int x = 0; x < width; ++x) {
        const int shift = 8 - bits * (x % perByte + 1);
        out[x / perByte] |= std::uint8_t((indices[x] & ((1 << bits) - 1)) << shift);
    }
}

void flattenOnWhite(std::vector<core::ColorBgra>& pixels) {
    for (auto& c : pixels) {
        if (c.a != 255) {
            core::ColorBgra opaque = core::ColorBgra::white();
            core::blendNormal(&opaque, &c, 1, 255);
            c = opaque;
        }
    }
}

} // namespace zen::io::saveopt
