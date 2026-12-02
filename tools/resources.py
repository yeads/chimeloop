from pathlib import Path
import xml.etree.ElementTree as ET


def literal(value):
    escapes = {'\\': '\\\\', '"': '\\"', '\n': '\\n', '\r': '\\r', '\t': '\\t'}
    result = []
    for char in value:
        code = ord(char)
        if code > 0xffff:
            result.append(f'\\U{code:08x}')
        elif code > 127:
            result.append(f'\\u{code:04x}')
        else:
            result.append(escapes.get(char, char))
    return 'L"' + ''.join(result) + '"'


def generate(resources):
    lines = [
        '/* Generated from resources/Strings*.resx. */',
        'static const struct translation { const wchar_t *language, *key, *value; } translations[] = {',
    ]
    languages = set()
    for path in sorted(resources.glob('Strings*.resx')):
        language = path.stem.removeprefix('Strings').lstrip('.')
        if language:
            languages.add(language)
        for entry in ET.parse(path).getroot().findall('data'):
            key = entry.attrib['name']
            value = entry.findtext('value', '')
            lines.append('{%s,%s,%s},' % (literal(language), literal(key), literal(value)))
    lines.append('};')
    lines.append('static const wchar_t *const supported_languages[] = {')
    lines.extend('    ' + literal(language) + ',' for language in sorted(languages))
    lines.append('};')
    return '\n'.join(lines) + '\n'


if __name__ == '__main__':
    root = Path(__file__).resolve().parents[1]
    (root / 'native' / 'translations.inc').write_text(generate(root / 'resources'), encoding='utf-8')
