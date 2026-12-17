#!/usr/bin/env python3
"""Checks app/resources/i18n/<lang>.json against the tr("...") texts of the code (docs/46).

    python scripts/i18n-check.py [pt-BR]

Lists the texts with no translation (new ones to translate; switcher terms such as Cut or Fade stay in
English on purpose), translations of texts the code no longer has, and translations whose %1 / %n differ
from the English (the message would break on screen). Exit code 1 only for the last.
"""
import glob, json, os, re, sys

sys.stdout.reconfigure(encoding="utf-8")
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
lang = sys.argv[1] if len(sys.argv) > 1 else 'pt-BR'
pat = re.compile(r'\btr\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)')
texts = {}
for f in sorted(glob.glob(os.path.join(root, 'app', 'src', '*.[ch]pp')) + glob.glob(os.path.join(root, 'app', 'controller', '*.[ch]pp'))):
    t = open(f, encoding='utf-8').read()
    for m in pat.finditer(t):
        s = ''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1)))
        if '\\' in s:
            s = s.encode('utf-8').decode('unicode_escape').encode('latin-1').decode('utf-8')
        texts.setdefault(s, f'{os.path.basename(f)}:{t.count(chr(10), 0, m.start()) + 1}')
done = json.load(open(os.path.join(root, 'app', 'resources', 'i18n', lang + '.json'), encoding='utf-8'))
args = lambda s: sorted(re.findall(r'%(?:\d+|n)', s))
missing = [s for s in texts if s not in done and re.search('[A-Za-z]{3}', s)]
unused = [s for s in done if s not in texts]
broken = [s for s in done if s in texts and args(s) != args(done[s])]
print(f'{len(texts)} texts in the code, {len(done)} translated')
for title, items in (('not translated', missing), ('no longer in the code', unused), ('%1 / %n differ', broken)):
    if items:
        print(f'\n{title} ({len(items)}):')
        for s in items:
            print(f'  {texts.get(s, "-")}  {json.dumps(s, ensure_ascii=False)}')
sys.exit(1 if broken else 0)
