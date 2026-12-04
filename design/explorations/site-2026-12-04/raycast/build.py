"""index.src.html -> index.html: inlines the command list, the mode screenshots (as data URIs, so WebGL can read
them when the page is opened from disk) and sections.js."""
import base64, json, os
here = os.path.dirname(os.path.abspath(__file__))
src = open(os.path.join(here, 'index.src.html'), encoding='utf-8').read()
actions = json.load(open(os.path.join(here, 'actions.json'), encoding='utf-8'))
kw = json.load(open(os.path.join(here, 'keywords.json'), encoding='utf-8'))
for a in actions:
    if a['id'] in kw:
        a['kw'] = kw[a['id']]
images = {}
for f in sorted(os.listdir(os.path.join(here, 'modes'))):
    if f.endswith('.jpg'):
        images[f[:-4]] = 'data:image/jpeg;base64,' + base64.b64encode(open(os.path.join(here, 'modes', f), 'rb').read()).decode()
for f in sorted(os.listdir(os.path.join(here, 'modes-m'))):
    if f.endswith('.jpg'):
        images[f[:-4] + '_m'] = 'data:image/jpeg;base64,' + base64.b64encode(open(os.path.join(here, 'modes-m', f), 'rb').read()).decode()
out = src
for ph, val in [('/*ACTIONS*/[]', json.dumps(actions, ensure_ascii=False)), ('/*IMAGES*/{}', json.dumps(images)),
                ('/*SECTIONS_JS*/', open(os.path.join(here, 'sections.js'), encoding='utf-8').read())]:
    assert ph in out, ph
    out = out.replace(ph, val)
for k in ('scopes', 'grade'):
    out = out.replace(f'src="modes/{k}.jpg" data-inline="{k}"', f'src="{images[k]}"')
open(os.path.join(here, 'index.html'), 'w', encoding='utf-8').write(out)
print('index.html', round(len(out) / 1e6, 2), 'MB,', len(actions), 'actions,', len(images), 'images')
