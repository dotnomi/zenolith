// SPDX-License-Identifier: GPL-3.0-or-later
// What the plugin API contains, generated from sdk/api/plugin-api.json (api_data.cpp).
#pragma once

#include <cstddef>

namespace zen::plugins::api {

/// One part of the API: type, constant, host function or plugin function.
struct ApiSymbol {
    const char* name;
    const char* kind; ///< "type", "constant", "host_function", "plugin_function"
    const char* since;
    bool deprecated;
    const char* replacement; ///< "" = none
    const char* reason;
    const char* deprecatedApi;     ///< API version that deprecated it
    const char* deprecatedRelease; ///< Zenolith release that deprecated it
    int releasesLeft;              ///< stable releases until it may be removed (0 = with the next major API)
};

/// Something that was part of the API and is gone.
struct RemovedSymbol {
    const char* name;
    const char* kind;
    const char* removedIn; ///< API version
    const char* replacement;
    const char* reason;
};

extern const int kMajor;
extern const int kMinor;
extern const ApiSymbol kSymbols[];
extern const std::size_t kSymbolCount;
extern const RemovedSymbol kRemoved[];
extern const std::size_t kRemovedCount;
extern const char* const kRequiredPluginFunctions[];
extern const std::size_t kRequiredPluginFunctionCount;

} // namespace zen::plugins::api
