import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / 'i18n'
TARGET = ROOT / 'src' / 'core' / 'I18nCatalog.inc'


def literal(text):
    return json.dumps(text, ensure_ascii=False)


def main():
    languages = [('en', 'English')]
    catalogs = []
    for path in sorted(SOURCE.glob('*.json')):
        code = path.stem
        if code == 'en':
            continue
        data = json.loads(path.read_text())
        languages.append((code, data['name']))
        entries = ',\n'.join(f'        {{{literal(k)}, {literal(v)}}}' for k, v in sorted(data['strings'].items()) if v)
        catalogs.append(f'    {{{literal(code)}, Catalog{{\n{entries}\n    }}}}')
    lines = ['const std::vector<Language> kLanguages{' + ', '.join(f'{{{literal(c)}, {literal(n)}}}' for c, n in languages) + '};',
             'const std::unordered_map<std::string, Catalog> kCatalogs{\n' + ',\n'.join(catalogs) + '\n};', '']
    TARGET.write_text('\n'.join(lines))
    print(f'{TARGET.relative_to(ROOT)}: {len(languages) - 1} languages')


if __name__ == '__main__':
    main()
