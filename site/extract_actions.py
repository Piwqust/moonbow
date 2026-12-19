"""Pulls the real command list (name, group, first shortcut) from src/app/Actions.cpp, in Russian via i18n/ru.json.
Run from the repo root; writes actions.json next to this file."""
import json, re, os

src = open('src/app/Actions.cpp', encoding='utf-8').read()
ru = json.load(open('i18n/ru.json', encoding='utf-8'))
keys = {'VK_RIGHT': '→', 'VK_LEFT': '←', 'VK_UP': '↑', 'VK_DOWN': '↓', 'VK_SPACE': 'Пробел', 'VK_RETURN': 'Enter',
        'VK_ESCAPE': 'Esc', 'VK_HOME': 'Home', 'VK_PRIOR': 'PgUp', 'VK_NEXT': 'PgDn', 'VK_F1': 'F1', 'VK_F11': 'F11',
        'VK_OEM_PLUS': '+', 'VK_OEM_MINUS': '−', 'VK_OEM_COMMA': ',', 'VK_OEM_2': '/', 'VK_OEM_5': '\\', 'VK_OEM_PERIOD': '.', 'VK_OEM_4': '[', 'VK_OEM_6': ']', 'VK_BACK': 'Backspace', 'VK_DELETE': 'Del'}
mods = {'kNone': [], 'kCtrl': ['Ctrl'], 'kShift': ['Shift'], 'kAlt': ['Alt'], 'kCtrlShift': ['Ctrl', 'Shift']}
out = []
for m in re.finditer(r'\{Action::\w+, "([\w.]+)", L"([^"]+)", L"([^"]+)", \{(.*?)\}\},\n', src):
    aid, name, group, sc = m.groups()
    if group == 'Jump to position':
        continue
    first = re.match(r"\{'?([^',]+)'?, (\w+)\}", sc.strip())
    shortcut = ''
    if first:
        k, mod = first.groups()
        shortcut = '+'.join(mods.get(mod, []) + [keys.get(k, k)])
    out.append({'id': aid, 'name': ru.get(name, name), 'group': ru.get(group, group), 'name_en': name, 'group_en': group, 'key': shortcut})
here = os.path.dirname(os.path.abspath(__file__))
json.dump(out, open(os.path.join(here, 'actions.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
print(len(out), 'actions;', sum(1 for a in out if a['name'] == ru.get(a['name'], None) or True), 'written')
print(json.dumps(out[:8], ensure_ascii=False))
missing = [a['name'] for a in out if re.search('[A-Za-z]{4,}', a['name'])]
print('untranslated:', missing[:20])
