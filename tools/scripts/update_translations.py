#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Collects the translatable English texts and updates i18n/zenolith_<lang>.ts.

Replacement for lupdate (not a build dependency). It collects
  * tx("…") calls in src/ui and src/app (also concatenated literals, optionally with a literal
    context as second argument),
  * user-facing texts as plain literals in all sources, because the Qt-free libraries return names
    and messages as std::string that the UI translates with tx() (tools, effects, history, file
    types, error messages).
Existing translations are kept; texts no longer found are marked "vanished", new ones are added
as "unfinished". Entries with a <comment> (context) are kept as long as their text exists.

Usage: tools/scripts/update_translations.py [--check] [lang …]   (default: de)
"""
import pathlib
import re
import sys
import xml.etree.ElementTree as ET
from xml.sax.saxutils import escape

ROOT = pathlib.Path(__file__).resolve().parents[2]
CONTEXT = "zen"
LITERAL = r'"(?:[^"\\]|\\.)*"'
TX = re.compile(r'\b(?:tx|trNoop)\(\s*((?:' + LITERAL + r'\s*)+)(?:,\s*(' + LITERAL + r'))?\s*[,)]')
PLAIN = re.compile(LITERAL)
GROUP = re.compile(r'(?:' + LITERAL + r'\s*)+')
SKIP_CALLS = re.compile(r'(QStringLiteral|QLatin1String|QLatin1StringView|QByteArrayLiteral|qWarning|qInfo|qDebug|'
                        r'qCritical|qFatal|QFINDTESTDATA|setObjectName|lineIcon|catalogInfo|byId|findChild|u8|'
                        r'static_assert|PNG_LIBPNG_VER_STRING|setValue|value|choice|integer|flag|number|doubleValue|'
                        r'point|beginGroup|getenv|fopen|memcmp|strcmp|starts_with|ends_with|find|rfind|compare|png_|'
                        r'TIFF|WebP|jpeg_|english)\s*\(\s*$')

ESCAPES = {'n': '\n', 't': '\t', '\\': '\\', '"': '"', "'": "'", '0': '\0', 'r': '\r'}


def unescape(body: str) -> str:
    return re.sub(r'\\(.)', lambda m: ESCAPES.get(m.group(1), m.group(0)), body)


def literal_text(group: str) -> str:
    return ''.join(unescape(m[1:-1]) for m in PLAIN.findall(group))


def looks_like_ui(text: str) -> bool:
    """Heuristic for user-facing English texts among plain literals."""
    text = text.replace('&', '')  # menu mnemonics like "&Image"
    if not re.search(r'[A-Za-z]{2}', text):
        return False
    if re.fullmatch(r'[a-z0-9_.\-/:*%#+]+', text):  # identifiers, paths, file extensions
        return False
    if re.fullmatch(r'[a-z][A-Za-z0-9]*', text) or re.fullmatch(r'[A-Z0-9]+([-_][A-Z0-9]+)+', text):
        return False
    if re.fullmatch(r'(Ctrl|Shift|Alt|Del|F\d+)([+][\w]+)*', text):
        return False
    if ' ' not in text and (re.search(r'[.+]', text) or re.match(r'[A-Z][a-z]+[A-Z]', text) or
                            re.fullmatch(r'[A-Z0-9]+', text)) and not text.endswith(('.', ':')):
        return False  # class names (PDN), abbreviations like HSV, RGB
    if text.startswith(('PaintDotNet.', 'ColorBgra ', 'MessageEnd', 'stop:', 'System.', '%d\t')) or \
            text in ('Zenolith', 'Noto Sans'):
        return False
    if text.startswith(('$exif', '<', '"', 'image/', 'application/', 'http', 'Exif', 'XML:', 'II', 'MM')):
        return False
    if re.fullmatch(r'\d+ [A-Z][a-z]+', text) or re.search(r'\w \([A-Z][a-z]', text) or \
            re.fullmatch(r'%\d [A-Za-z]+', text):
        return True  # "10 Percent", "BC4 (Linear, Unsigned)"
    return bool(re.match(r'[(“…]?[A-Z][a-zé]', text) or re.search(r'[a-z]{2,} [a-zA-Z]', text) or
                re.search(r'[äöüÄÖÜß]', text))


def strip_comments(src: str) -> str:
    # drop raw strings R"(…)" (style sheets)
    src = re.sub(r'R"([^(\s]*)\((.*?)\)\1"', lambda m: '\n' * m.group(0).count('\n'), src, flags=re.S)
    # neutralise character literals ('"', '\'') first, otherwise strings get mixed up
    src = re.sub(r"'(?:[^'\\\n]|\\.){1,4}'", lambda m: ' ' * len(m.group(0)), src)
    out, i, n = [], 0, len(src)
    while i < n:  # remove comments while respecting strings
        if src.startswith('//', i):
            j = src.find('\n', i)
            i = n if j < 0 else j
        elif src.startswith('/*', i):
            j = src.find('*/', i + 2)
            j = n if j < 0 else j + 2
            out.append('\n' * src.count('\n', i, j))
            i = j
        elif src[i] == '"':
            m = re.compile(LITERAL).match(src, i)
            j = m.end() if m else i + 1
            out.append(src[i:j])
            i = j
        else:
            out.append(src[i])
            i += 1
    return ''.join(out)


Key = tuple[str, str]  # (text, context)


def collect() -> dict[Key, str]:
    """(text, context) → first location."""
    found: dict[Key, str] = {}
    for path in sorted((ROOT / 'src').rglob('*')):
        if path.suffix not in ('.cpp', '.h'):
            continue
        src = strip_comments(path.read_text(encoding='utf-8'))
        rel = path.relative_to(ROOT).as_posix()
        spans = []
        for m in TX.finditer(src):
            text = literal_text(m.group(1))
            context = literal_text(m.group(2)) if m.group(2) else ''
            spans.append((m.start(1), m.end(2) if m.group(2) else m.end(1)))
            if re.search(r'[A-Za-z]', text) or text in ('%1 …', '%1…'):
                where = f'{rel}:{src.count(chr(10), 0, m.start()) + 1}'
                found.setdefault((text, ''), where)
                if context:
                    found.setdefault((text, context), where)
        for m in GROUP.finditer(src):
            if any(a <= m.start() < b for a, b in spans):
                continue
            before = src[max(0, m.start() - 40):m.start()]
            if SKIP_CALLS.search(before) or before.rstrip().endswith('#include'):
                continue
            if re.search(r'\btx\([^;"]*,\s*$', src[max(0, m.start() - 160):m.start()]):
                continue  # context argument of tx(variable, "context")
            text = literal_text(m.group(0))  # concatenated literals form one text
            if looks_like_ui(text):
                found.setdefault((text, ''), f'{rel}:{src.count(chr(10), 0, m.start()) + 1}')
    return found


def load_ts(path: pathlib.Path) -> dict[Key, tuple[str, str]]:
    if not path.exists():
        return {}
    result = {}
    for message in ET.parse(path).getroot().iter('message'):
        key = (message.findtext('source') or '', message.findtext('comment') or '')
        t = message.find('translation')
        result[key] = ((t.text or '') if t is not None else '', (t.get('type') or '') if t is not None else '')
    return result


def write_ts(path: pathlib.Path, lang: str, found: dict[Key, str], old: dict[Key, tuple[str, str]]) -> tuple[int, int]:
    texts = {text for text, _ in found}
    # context entries maintained by hand stay while their text exists (calls with a variable context)
    for (text, context), (translation, kind) in old.items():
        if context and text in texts and (text, context) not in found and translation:
            found[(text, context)] = found[(text, '')]
    lines = ['<?xml version="1.0" encoding="utf-8"?>', '<!DOCTYPE TS>',
             f'<TS version="2.1" language="{lang}" sourcelanguage="en">', '<context>', f'    <name>{CONTEXT}</name>']
    missing = 0
    for key in sorted(found, key=lambda k: (found[k], k)):
        text, context = key
        translation, kind = old.get(key, ('', 'unfinished'))
        if kind in ('vanished', 'obsolete'):
            kind = '' if translation else 'unfinished'
        if not translation:
            if context:
                continue  # a context without its own translation falls back to the plain entry
            kind = 'unfinished'
            missing += 1
        file, line = found[key].rsplit(':', 1)
        attr = f' type="{kind}"' if kind else ''
        lines += ['    <message>', f'        <location filename="../{file}" line="{line}"/>',
                  f'        <source>{escape(text)}</source>']
        if context:
            lines.append(f'        <comment>{escape(context)}</comment>')
        lines += [f'        <translation{attr}>{escape(translation)}</translation>', '    </message>']
    for (text, context), (translation, _) in sorted(old.items()):
        if (text, context) not in found and translation:
            lines += ['    <message>', f'        <source>{escape(text)}</source>']
            if context:
                lines.append(f'        <comment>{escape(context)}</comment>')
            lines += [f'        <translation type="vanished">{escape(translation)}</translation>', '    </message>']
    lines += ['</context>', '</TS>', '']
    path.write_text('\n'.join(lines), encoding='utf-8')
    return len(found), missing


def main() -> int:
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    check = '--check' in sys.argv
    found = collect()
    status = 0
    for lang in args or ['de']:
        path = ROOT / 'i18n' / f'zenolith_{lang}.ts'
        old = load_ts(path)
        if check:
            missing = [k for k in found if not k[1] and (not old.get(k, ('', ''))[0] or old[k][1] == 'unfinished')]
            print(f'{lang}: {len(found)} texts, {len(missing)} untranslated')
            for text, _ in missing[:50]:
                print('  ', repr(text), found[(text, '')])
            status |= bool(missing)
            continue
        total, missing = write_ts(path, lang, found, dict(old))
        print(f'{path.relative_to(ROOT)}: {total} texts, {missing} untranslated')
    return status


if __name__ == '__main__':
    sys.exit(main())
