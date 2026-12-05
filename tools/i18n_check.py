import json
import re
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOKENS = re.compile(r'§.|\{\d+\}|\n')


def check(path):
    problems = []
    strings = json.loads(path.read_text())['strings']
    for english, translation in strings.items():
        if not translation:
            problems.append(f'missing: {english!r}')
        elif Counter(TOKENS.findall(english)) != Counter(TOKENS.findall(translation)):
            problems.append(f'codes differ: {english!r} -> {translation!r}')
    return problems


def main():
    codes = sys.argv[1:] or [p.stem for p in (ROOT / 'i18n').glob('*.json')]
    failed = False
    for code in codes:
        problems = check(ROOT / 'i18n' / f'{code}.json')
        print(f'{code}: {len(problems)} problems')
        for problem in problems[:40]:
            print('  ' + problem)
        failed = failed or bool(problems)
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
