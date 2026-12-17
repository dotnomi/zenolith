#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generates a C++ header (zen/ui/Tokens.h) from src/ui/tokens.json.

Usage (by CMake):  gen_tokens.py <tokens.json> <output.h>

Colors become 0xAARRGGBB, numbers stay numbers. The header is Qt-free
so that non-UI modules (e.g. tests) can use the values too.
"""
from __future__ import annotations

import json
import re
import sys
from pathlib import Path


def color_literal(value: str) -> str | None:
    value = value.strip()
    m = re.fullmatch(r"#([0-9a-fA-F]{6})", value)
    if m:
        return f"0xFF{m.group(1).upper()}u"
    m = re.fullmatch(r"rgba\((\d+),\s*(\d+),\s*(\d+),\s*([\d.]+)\)", value)
    if m:
        r, g, b = (int(m.group(i)) for i in (1, 2, 3))
        a = round(float(m.group(4)) * 255)
        return f"0x{a:02X}{r:02X}{g:02X}{b:02X}u"
    return None


def number_decl(name: str, value) -> str:
    if isinstance(value, bool):
        return f"inline constexpr bool {name} = {'true' if value else 'false'};"
    if isinstance(value, int):
        return f"inline constexpr int {name} = {value};"
    if isinstance(value, float):
        return f"inline constexpr double {name} = {value};"
    return f'inline constexpr const char* {name} = "{value}";'


def main() -> int:
    src, dst = Path(sys.argv[1]), Path(sys.argv[2])
    tok = json.loads(src.read_text(encoding="utf-8"))
    themes = tok["themes"]
    keys = list(themes["light"].keys())
    for name, theme in themes.items():
        if list(theme.keys()) != keys:
            raise SystemExit(f"Theme '{name}' has different keys than 'light'")

    out: list[str] = [
        # REUSE-IgnoreStart
        "// SPDX-License-Identifier: GPL-3.0-or-later",
        # REUSE-IgnoreEnd
        "// Generated automatically from src/ui/tokens.json by tools/scripts/gen_tokens.py.",
        "// Do not edit by hand.",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace zen::ui::tokens {",
        "",
        "struct ThemeColors {",
    ]
    for k in keys:
        v = themes["light"][k]
        ctype = "std::uint32_t" if isinstance(v, str) else "double"
        out.append(f"    {ctype} {k};")
    out += ["};", ""]
    for name, theme in themes.items():
        out.append(f"inline constexpr ThemeColors k{name.capitalize()}{{")
        for k in keys:
            v = theme[k]
            lit = color_literal(v) if isinstance(v, str) else repr(float(v))
            if lit is None:
                raise SystemExit(f"Unknown color value {v!r} in {name}.{k}")
            out.append(f"    .{k} = {lit},")
        out += ["};", ""]
    for section in ("metrics", "font", "motion"):
        out.append(f"namespace {section} {{")
        for k, v in tok[section].items():
            out.append(number_decl(k, v))
        out += [f"}} // namespace {section}", ""]
    out.append("} // namespace zen::ui::tokens")
    text = "\n".join(out) + "\n"
    if not dst.exists() or dst.read_text(encoding="utf-8") != text:
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_text(text, encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
