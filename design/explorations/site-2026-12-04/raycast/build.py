"""index.src.html + actions.json -> index.html (the command list inlined so the page opens from disk)."""
import json, os
here = os.path.dirname(os.path.abspath(__file__))
src = open(os.path.join(here, 'index.src.html'), encoding='utf-8').read()
actions = json.load(open(os.path.join(here, 'actions.json'), encoding='utf-8'))
out = src.replace('/*ACTIONS*/[]', json.dumps(actions, ensure_ascii=False))
assert out != src, 'placeholder not found'
open(os.path.join(here, 'index.html'), 'w', encoding='utf-8').write(out)
print('index.html,', len(actions), 'actions')
