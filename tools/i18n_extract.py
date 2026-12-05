import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CALL = re.compile(r'(?<![\w:.])(trf|tr|i18n::translate|SOLAR_TEXT|CommandUsageError)\s*\(')
GROUP = re.compile(r'(?:"(?:[^"\\]|\\.)*"\s*)+')
LITERAL = re.compile(r'"((?:[^"\\]|\\.)*)"')


def unescape(text):
    return bytes(text, 'utf-8').decode('unicode_escape').encode('latin-1').decode('utf-8')


def arguments(source, start):
    depth, quote, parts, current = 0, False, [], ''
    index = start + 1
    while index < len(source):
        character = source[index]
        if quote:
            current += character
            if character == '\\':
                current += source[index + 1]
                index += 1
            elif character == '"':
                quote = False
        elif character == '"':
            quote = True
            current += character
        elif character in '({[':
            depth += 1
            current += character
        elif character in ')}]':
            if depth == 0:
                parts.append(current)
                return parts
            depth -= 1
            current += character
        elif character == ',' and depth == 0:
            parts.append(current)
            current = ''
        else:
            current += character
        index += 1
    return parts


def code_strings():
    found = set()
    for folder in ('src', 'apps', 'include'):
        for path in (ROOT / folder).rglob('*'):
            if path.suffix not in ('.cpp', '.h', '.mm', '.inc') or 'I18nCatalog' in path.name:
                continue
            source = path.read_text(errors='ignore')
            for match in CALL.finditer(source):
                parts = arguments(source, match.end() - 1)
                name = match.group(1)
                text = parts[0] if name in ('SOLAR_TEXT', 'CommandUsageError') else (parts[1] if len(parts) > 1 else '')
                for group in GROUP.findall(text):
                    found.add(''.join(unescape(part) for part in LITERAL.findall(group)))
    return found


def main():
    texts = set(json.loads(subprocess.check_output([sys.argv[1]], text=True), strict=False)) if len(sys.argv) > 1 else set()
    texts |= code_strings()
    texts = {text for text in texts if text.strip()}
    for path in sorted((ROOT / 'i18n').glob('*.json')):
        data = json.loads(path.read_text())
        old = data.get('strings', {})
        data['strings'] = {text: old.get(text, '') for text in sorted(texts)}
        missing = sum(1 for value in data['strings'].values() if not value)
        path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + '\n')
        print(f'{path.name}: {len(texts)} texts, {missing} to translate')


if __name__ == '__main__':
    main()
