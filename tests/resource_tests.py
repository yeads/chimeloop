from pathlib import Path
from runpy import run_path
from tempfile import TemporaryDirectory

root = Path(__file__).resolve().parents[1]
generate = run_path(str(root / 'tools' / 'resources.py'))['generate']

with TemporaryDirectory() as tmp:
    resources = Path(tmp)
    for filename, text in [('Strings.resx', 'Ring 🔔'), ('Strings.en.resx', 'English')]:
        (resources / filename).write_text(
            f'<root><data name="Example"><value>{text}</value></data></root>',
            encoding='utf-8',
        )
    output = generate(resources)
    assert r'{L"",L"Example",L"Ring \U0001f514"},' in output
    assert '{L"en",L"Example",L"English"},' in output
    assert output.split('supported_languages[] = {\n')[1] == '    L"en",\n};\n'

assert generate(root / 'resources') == (root / 'native' / 'translations.inc').read_text(encoding='utf-8')
print('Resource generation tests passed')
