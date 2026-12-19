// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <functional>
#include <string>

namespace zen::core {

/// Translation for texts the core produces as data (layer names). The UI
/// sets the translator at startup; without it the English source texts stay.
using Translator = std::function<std::string(const char* german)>;
void setTranslator(Translator translator);
[[nodiscard]] std::string tr(const char* german);

} // namespace zen::core
