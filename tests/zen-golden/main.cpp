// SPDX-License-Identifier: GPL-3.0-or-later
// zen-golden: compares a result image with a reference.
//
//   zen-golden <reference> <result> [--max-delta N] [--max-ratio R] [--diff file.png]
//
// Exit code 0 = within tolerance, 1 = difference, 2 = error.
#include <zen/core/Compositor.h>
#include <zen/io/FileAccess.h>
#include <zen/io/FileTypeRegistry.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

std::unique_ptr<zen::core::Document> load(const zen::io::FileTypeRegistry& registry, const char* path) {
    const zen::io::Bytes data = zen::io::readFile(path);
    const zen::io::FileType* type = registry.detect(data, path);
    if (!type) {
        throw zen::io::FormatError(std::string("Unknown format: ") + path);
    }
    return type->load(data);
}

int usage() {
    std::fprintf(stderr, "Usage: zen-golden <reference> <result> [--max-delta N] [--max-ratio R] [--diff file.png]\n");
    return 2;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 3) {
        return usage();
    }
    int maxDelta = 0;
    double maxRatio = 0.0;
    const char* diffPath = nullptr;
    for (int i = 3; i < argc; ++i) {
        if (std::strcmp(argv[i], "--max-delta") == 0 && i + 1 < argc) {
            maxDelta = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--max-ratio") == 0 && i + 1 < argc) {
            maxRatio = std::atof(argv[++i]);
        } else if (std::strcmp(argv[i], "--diff") == 0 && i + 1 < argc) {
            diffPath = argv[++i];
        } else {
            return usage();
        }
    }
    try {
        const auto registry = zen::io::FileTypeRegistry::createDefault();
        const auto reference = load(registry, argv[1]);
        const auto result = load(registry, argv[2]);
        if (reference->size() != result->size()) {
            std::printf("Size differs: %dx%d instead of %dx%d\n", result->size().width, result->size().height,
                        reference->size().width, reference->size().height);
            return 1;
        }
        const auto a = zen::core::flatten(*reference);
        const auto b = zen::core::flatten(*result);
        std::vector<zen::core::ColorBgra> diff(a.size());
        int worst = 0;
        std::size_t differing = 0;
        double sum = 0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            const int d = std::max({std::abs(a[i].b - b[i].b), std::abs(a[i].g - b[i].g), std::abs(a[i].r - b[i].r),
                                    std::abs(a[i].a - b[i].a)});
            worst = std::max(worst, d);
            sum += d;
            if (d > maxDelta) {
                ++differing;
            }
            const auto v = static_cast<std::uint8_t>(std::min(255, d * 8));
            diff[i] = d > maxDelta ? zen::core::ColorBgra{0, 0, 255, 255} : zen::core::ColorBgra{v, v, v, 255};
        }
        const double ratio = a.empty() ? 0.0 : double(differing) / double(a.size());
        std::printf("max_delta=%d mean_delta=%.4f ratio=%.6f (tolerance: delta %d, ratio %.6f)\n", worst,
                    a.empty() ? 0.0 : sum / double(a.size()), ratio, maxDelta, maxRatio);
        if (diffPath) {
            const auto doc = zen::io::documentFromPixels(reference->size(), diff.data(), 96, 96);
            zen::io::writeFileAtomic(diffPath, registry.byId("png")->save(*doc, {}));
        }
        return ratio <= maxRatio ? 0 : 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Error: %s\n", e.what());
        return 2;
    }
}
