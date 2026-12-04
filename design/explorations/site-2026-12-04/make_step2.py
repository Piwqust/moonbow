"""Builds ../2026-12-04-site-step2.src.html from the prototype screenshots; run from design/explorations."""
P = 'site-2026-12-04'
ROOT = r'C:\Users\wheny\Desktop\CODE\lumen-player\design\explorations' + '\\' + P + '\\'
dirs = [
    ("A", "Кадр", "a-kadr", "A24 + Raycast",
     "Один плеер вместо VLC, MPC-HC и всех остальных.",
     "Весь первый экран и есть Moonbow во весь экран: настоящий кадр и настоящая полоса управления. Поверх огромное слово, оно меняется вместе с кадром: Кино. Сериалы. Музыка. Субтитры. Ctrl+K. Всё. Каждое слово показывает возможность на настоящем снимке плеера.",
     "Ниже список «что ещё есть» огромными серыми строками, при наведении строка загорается белым.",
     [("1", "Кино"), ("2", "Сериалы"), ("3", "Музыка"), ("next", "Ниже: список возможностей")]),
    ("B", "Лунная радуга", "b-raduga", "Dia + Raycast",
     "Плеер для Windows, после которого VLC не нужен.",
     "Тёплый жёлтый свет, огромное имя Moonbow с засечками по центру, над ним бледная лунная радуга, которая медленно переливается. Под именем одна кнопка, ниже поднимается окно плеера.",
     "Ниже три числа тем же шрифтом: 0,42 с до первого кадра, 238 настроек, 0 ₽.",
     [("1", "Появление"), ("3", "Готовый первый экран"), ("next", "Ниже: три числа")]),
    ("C", "Плитки", "c-plitki", "Butter + Teenage Engineering + Loopsii",
     "Играет всё. Умеет остальное.",
     "Двенадцать белых предметов из глины по кругу вокруг заголовка, каждый означает одну возможность: магнит для торрентов, CC для субтитров, пластинка для музыки, ножницы для вырезания фрагмента. Плитки сами переезжают на пустые места, как в пятнашках; при наведении предмет приподнимается и подписывается.",
     "Предметы нарисованы в orvey для этой страницы, их можно перерисовать в любом стиле.",
     [("1", "Первый экран"), ("3", "Плитки переехали"), ("hover", "Наведение: подпись")]),
]
o = ['<!-- title: Сайт Moonbow: три живых первых экрана; accent: blue; feedback: on -->',
     '<style>.shots3{display:grid;grid-template-columns:repeat(2,1fr);gap:10px}.shots3 figure{margin:0}.shots3 img{width:100%;border-radius:10px;border:1px solid var(--border);display:block}.shots3 figcaption{margin-top:4px}.msg{font-size:24px;letter-spacing:-0.015em;margin:4px 0 10px}</style>',
     '<div class="doc"><header class="topbar"><div class="brand" style="margin:0;padding:0;height:auto"><span class="brand-mark"><i data-i="play"></i></span><span>Moonbow</span></div><div class="crumbs" style="margin-left:8px"><span class="sep">/</span><span>Сайт</span><span class="sep">/</span><span>Шаг 2, 4 декабря 2026</span></div><div class="row ml-auto"><button class="btn ghost icon sm" data-action="theme"><i data-i="moon"></i></button></div></header><div class="page">',
     '<section class="hero"><span class="eyebrow">Шаг 2 · выберите A, B или C</span><h1 class="display">Три первых экрана из ваших референсов</h1>',
     '<p class="lead" style="max-width:72ch">Вы отметили A24, Dia, Loopsii, Butter, Teenage Engineering и Raycast. Общее у них: всё по центру, огромный заголовок, один яркий ход и осязаемые предметы. Это уже не схемы, а свёрстанные страницы с движением: лучше открыть их вживую, пути под каждым вариантом. На снимках анимация остановлена.</p></section>',
     '<div class="callout info"><i data-i="info"></i><div class="muted">У каждого варианта свой посыл, потому что прежний («быстрее, стабильнее, умеет больше») тоже не понравился. Посылы можно менять местами: например, вид C со словами из A. Снимки плеера настоящие (окна Moonbow из ветки main); числа 0,42 с и 238 взяты из замера на версии 0.2.0 и счёта на 1 декабря, до публикации их перемерю.</div></div>']
for L, name, f, refs, msg, idea, more, shots in dirs:
    o.append(f'<section class="section"><div class="frame" data-pick="{L} · {name}"><div class="card" style="padding:20px">')
    o.append(f'<div class="row between"><span class="h3"><b>{L}</b> · {name}</span><span class="badge outline">из {refs}</span></div>')
    o.append(f'<div class="msg">«{msg}»</div><p class="small" style="margin:0 0 6px">{idea}</p><p class="small muted" style="margin:0 0 14px">{more}</p><div class="shots3">')
    for s, cap in shots:
        o.append(f'<figure><img src="{P}/shots/{f}-{s}.jpg" data-w="1100" alt="{name}: {cap}"><figcaption class="xs muted">{cap}</figcaption></figure>')
    o.append(f'</div><p class="xs muted" style="margin-top:12px">Живой прототип: <code>{ROOT}{f}.html</code></p></div></div></section>')
o.append('</div></div>')
open('2026-12-04-site-step2.src.html', 'w', encoding='utf-8').write('\n'.join(o))
