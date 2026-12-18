// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Translate.h>

namespace zen::core {

namespace {
Translator& translator() {
    static Translator t;
    return t;
}
} // namespace

void setTranslator(Translator t) { translator() = std::move(t); }

std::string tr(const char* text) { return translator() ? translator()(text) : std::string(text); }

} // namespace zen::core
