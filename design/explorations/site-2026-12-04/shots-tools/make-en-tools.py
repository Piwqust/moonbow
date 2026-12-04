"""Writes the English twins of the shot tools: make-media-en.mjs (English titles, English subtitles first, English
lyrics), capture-en.ps1 and themes-en.ps1 (English interface over that library). Run from this folder."""
import os, re
here = os.path.dirname(os.path.abspath(__file__))

T = {
    "'Видео'": "'Videos'", "'Фильмы'": "'Movies'", "'Сериалы'": "'Series'", "'Музыка'": "'Music'",
    'Последний трамвай': 'The Last Tram', 'Глубина резкости': 'Depth of Field', 'Короткие дни': 'Short Days',
    'Высокая вода': 'High Water', 'Полярная ночь': 'Polar Night', 'Туман над рельсами': 'Fog over the Rails',
    'Город не спит': 'The City Never Sleeps', 'Дом у моря': 'House by the Sea', 'Северный ветер': 'North Wind',
    "'Маяк', 'Шторм', 'Пирс', 'Звездопад', 'Прибой'": "'Lighthouse', 'Storm', 'Pier', 'Starfall', 'Surf'",
    'title=House by the Sea · Маяк': 'title=House by the Sea · Lighthouse',
    'Тишина в эфире': 'Radio Silence', 'Ночной эфир': 'Night Air', 'Позывной': 'Call Sign', 'Помехи': 'Static',
    'Длинная волна': 'Long Wave', 'До рассвета': 'Before Dawn', 'Мира Сол': 'Mira Sol', 'Тёплый камень': 'Warm Stone',
    "'Эхо'": "'Echo'", "'Песок'": "'Sand'", 'Южный ветер': 'South Wind', "'Каньон'": "'Canyon'",
    'Северный свет': 'Northern Light', "'Аврора'": "'Aurora'", 'Холодный фронт': 'Cold Front', 'Белые ночи': 'White Nights',
    'Полоса прибоя': 'Surf Line', "'Пурпур'": "'Purple'", 'Самолёты': 'Planes', 'Выше облаков': 'Above the Clouds',
    'Посадка': 'Landing', 'Тихий час': 'Quiet Hour', "'Сирень'": "'Lilac'", "'Вечер'": "'Evening'",
    "artist: 'Мост'": "artist: 'The Bridge'", "'Мост'": "'Bridge'", 'Красный пролёт': 'Red Span', 'Тросы': 'Cables',
    'Ветер с залива': 'Bay Wind', "'Электроника'": "'Electronic'", "'Инди'": "'Indie'", "'Пост-рок'": "'Post-rock'",
    "'Синти-поп'": "'Synth-pop'", "'Лоу-фай'": "'Lo-fi'", "'Рок'": "'Rock'",
}
LYRICS = """const lines = [
  [4, 'The window light goes out at one o\\'clock'], [11, 'The city\\'s quieter than I first thought'],
  [18, 'I\\'m holding hours made of glass'], [25, 'The sand inside them shows no line at all'],
  [33, 'A pale arc over the black water'], [40, 'Wait long enough and it will turn to colour'],
  [47, 'A pale arc and nothing more'], [54, 'Just you and the quiet of the shore'],
  [63, 'The night goes round just like a record'], [70, 'You\\'re silent, and that\\'s half the answer'],
  [77, 'I\\'m counting frames and not the days'], [84, 'Eight frames, and the harbour lights ablaze'],
  [93, 'A pale arc over the black water'], [100, 'Wait long enough and it will turn to colour'],
  [107, 'A pale arc and nothing more'], [114, 'Just you and the quiet of the shore'],
  [124, 'Glass hours'], [131, 'Glass hours'], [140, ''],
];"""

s = open(os.path.join(here, 'make-media.mjs'), encoding='utf-8').read()
for a, b in T.items():
    s = s.replace(a, b)
s = re.sub(r"const lines = \[\n.*?\n\];", LYRICS, s, count=1, flags=re.S)
s = s.replace("const out = opt('out', path.join(root, 'media'));", "const out = opt('out', path.join(root, 'media-en'));")
# English subtitles become track 0, so the English interface shows them by default
s = s.replace("'-map', '4:s', '-map', '5:s'", "'-map', '5:s', '-map', '4:s'")
s = s.replace("'-metadata:s:s:0', 'language=rus', '-metadata:s:s:0', 'title=Русские',\n    '-metadata:s:s:1', 'language=eng', '-metadata:s:s:1', 'title=English',",
              "'-metadata:s:s:0', 'language=eng', '-metadata:s:s:0', 'title=English',\n    '-metadata:s:s:1', 'language=rus', '-metadata:s:s:1', 'title=Русские',")
s = s.replace("tmp = path.join(root, 'work')", "tmp = path.join(root, 'work-en')")
left = sorted(set(re.findall(r'[А-Яа-яЁё][А-Яа-яЁё ]+', s)))
open(os.path.join(here, 'make-media-en.mjs'), 'w', encoding='utf-8').write(s)
print('Cyrillic left in make-media-en.mjs:', left)

def ps(src, dst, extra):
    t = open(os.path.join(here, src), encoding='utf-8-sig').read()
    for a, b in {'Видео\\Фильмы\\': 'Videos\\Movies\\', 'Видео\\Сериалы\\': 'Videos\\Series\\', 'Музыка\\': 'Music\\',
                 'Дом у моря': 'House by the Sea', 'Северный ветер': 'North Wind', 'Высокая вода': 'High Water',
                 'Последний трамвай': 'The Last Tram', 'Полярная ночь': 'Polar Night', 'дом у моря': 'house by the sea'}.items():
        t = t.replace(a, b)
    t = t.replace('. "$PSScriptRoot\\session.ps1"', '. "$PSScriptRoot\\session.ps1"\n' + extra, 1)
    open(os.path.join(here, dst), 'w', encoding='utf-8-sig').write(t)

EN = '$Media = Join-Path $env:TEMP "moonbow-site2\\media-en"\n$ShotsOut = Join-Path $PSScriptRoot "..\\raycast\\shots-raw-en"\n$script:Lang = "en"'
ps('capture.ps1', 'capture-en.ps1', EN)
t = open(os.path.join(here, 'capture-en.ps1'), encoding='utf-8-sig').read()
t = t.replace('param([string]$Only = "", [string]$Language = "ru", [string]$OutDir = "")', 'param([string]$Only = "", [string]$Language = "en", [string]$OutDir = "")')
open(os.path.join(here, 'capture-en.ps1'), 'w', encoding='utf-8-sig').write(t)
ps('themes.ps1', 'themes-en.ps1', EN)
t = open(os.path.join(here, 'capture-instruments.ps1'), encoding='utf-8-sig').read()
t = t.replace('$Inst = Join-Path $env:TEMP "moonbow-site2\\Фильмы"', '$Inst = Join-Path $env:TEMP "moonbow-site2\\Movies"')
t = t.replace('param([string]$Only = "", [string]$Language = "ru", [string]$OutDir = "")', 'param([string]$Only = "", [string]$Language = "en", [string]$OutDir = "")')
t = t.replace('. "$PSScriptRoot\\session.ps1"', '. "$PSScriptRoot\\session.ps1"\n$ShotsOut = Join-Path $PSScriptRoot "..\\raycast\\shots-raw-en"', 1)
open(os.path.join(here, 'capture-instruments-en.ps1'), 'w', encoding='utf-8-sig').write(t)
for f in ('capture-en.ps1', 'themes-en.ps1', 'capture-instruments-en.ps1'):
    print(f, sorted(set(re.findall(r'[А-Яа-яЁё][А-Яа-яЁё ]+', open(os.path.join(here, f), encoding='utf-8-sig').read())))[:12])
