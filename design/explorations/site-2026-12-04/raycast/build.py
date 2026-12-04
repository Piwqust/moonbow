"""index.src.html + actions.json + keywords.json -> index.html (the command list inlined so the page opens from disk)."""
import json, os
here = os.path.dirname(os.path.abspath(__file__))
src = open(os.path.join(here, 'index.src.html'), encoding='utf-8').read()
actions = json.load(open(os.path.join(here, 'actions.json'), encoding='utf-8'))
kw = json.load(open(os.path.join(here, 'keywords.json'), encoding='utf-8'))
for a in actions:
    if a['id'] in kw:
        a['kw'] = kw[a['id']]
out = src.replace('/*ACTIONS*/[]', json.dumps(actions, ensure_ascii=False))
assert out != src, 'placeholder not found'
open(os.path.join(here, 'index.html'), 'w', encoding='utf-8').write(out)
print('index.html,', len(actions), 'actions,', sum('kw' in a for a in actions), 'with keywords')
