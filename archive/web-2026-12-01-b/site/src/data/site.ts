export type Locale = 'ru' | 'en';

export const site = {
  name: 'Moonbow',
  wordmark: 'moonbow',
  url: 'https://moonbow.angleford.co',
  source: 'https://github.com/Piwqust/moonbow',
  releases: 'https://github.com/Piwqust/moonbow/releases/latest',
  issues: 'https://github.com/Piwqust/moonbow/issues/new/choose',
  changelog: 'https://github.com/Piwqust/moonbow/blob/main/CHANGELOG.md',
  license: 'GPL-3.0',
  licenseUrl: 'https://github.com/Piwqust/moonbow/blob/main/LICENSE',
  year: 2026,
  release: {
    current: '0.4.0',
    next: '0.5.0',
  },
  counts: {
    settings: 317,
    commands: 92,
    formats: 84,
  },
  download: {
    setup: 'https://github.com/Piwqust/moonbow/releases/latest/download/Moonbow-windows-x64-setup.exe',
    zip: 'https://github.com/Piwqust/moonbow/releases/latest/download/Moonbow-windows-x64.zip',
    scoopBucket: 'scoop bucket add moonbow https://github.com/Piwqust/moonbow',
    scoopInstall: 'scoop install moonbow',
    setupSizeRu: '46\u00A0МБ',
    setupSizeEn: '46\u00A0MB',
    zipSizeRu: '48\u00A0МБ',
    zipSizeEn: '48\u00A0MB',
  },
};

export const benchmark = {
  dateRu: '21.11.2026',
  dateEn: 'Nov 21, 2026',
  machine: 'Intel Core i9-14900K · NVIDIA GeForce RTX 4080 · Windows 11 · 4K 240 Hz',
  sourceUrl: 'https://github.com/Piwqust/moonbow/tree/main/qa/perf/compare',
  bars: [
    {
      labelRu: 'Окно на экране',
      labelEn: 'Window on screen',
      badgeRu: 'в 15× быстрее VLC',
      badgeEn: '15× faster than VLC',
      rows: [
        { name: 'Moonbow 0.2', value: 0.07, textRu: '0,07\u00A0с', textEn: '0.07\u00A0s', pct: 2.8, accent: true },
        { name: 'VLC 3.0.24', value: 1.094, textRu: '1,09\u00A0с', textEn: '1.09\u00A0s', pct: 43.8, accent: false },
        { name: 'MPC-HC 2.8.5', value: 1.518, textRu: '1,52\u00A0с', textEn: '1.52\u00A0s', pct: 60.7, accent: false },
      ],
    },
    {
      labelRu: 'Первый кадр 1080p H.264',
      labelEn: 'First frame, 1080p H.264',
      badgeRu: 'в 3,8× быстрее VLC',
      badgeEn: '3.8× faster than VLC',
      rows: [
        { name: 'Moonbow 0.2', value: 0.42, textRu: '0,42\u00A0с', textEn: '0.42\u00A0s', pct: 16.8, accent: true },
        { name: 'VLC 3.0.24', value: 1.583, textRu: '1,58\u00A0с', textEn: '1.58\u00A0s', pct: 63.3, accent: false },
        { name: 'MPC-HC 2.8.5', value: 2.398, textRu: '2,40\u00A0с', textEn: '2.40\u00A0s', pct: 95.9, accent: false },
      ],
    },
    {
      labelRu: 'Первый кадр 4K 60 к/с HEVC',
      labelEn: 'First frame, 4K 60 fps HEVC',
      badgeRu: 'в 5,5× быстрее MPC-HC',
      badgeEn: '5.5× faster than MPC-HC',
      rows: [
        { name: 'Moonbow 0.2', value: 0.43, textRu: '0,43\u00A0с', textEn: '0.43\u00A0s', pct: 17.2, accent: true },
        { name: 'VLC 3.0.24', value: 1.62, textRu: '1,62\u00A0с', textEn: '1.62\u00A0s', pct: 64.8, accent: false },
        { name: 'MPC-HC 2.8.5', value: 2.35, textRu: '2,35\u00A0с', textEn: '2.35\u00A0s', pct: 94.0, accent: false },
      ],
    },
  ],
  honestRowsRu: [
    { label: 'Память без открытого файла', v: ['105\u00A0МБ', '15\u00A0МБ', '11\u00A0МБ'], best: 2 },
    { label: 'Память на 1080p', v: ['243\u00A0МБ', '164\u00A0МБ', '234\u00A0МБ'], best: 1 },
    { label: 'Процессор на 1080p (одно ядро)', v: ['8,0\u00A0%', '3,4\u00A0%', '2,1\u00A0%'], best: 2 },
    { label: 'Процессор на 4K 60 к/с', v: ['7,6\u00A0%', '7,9\u00A0%', '7,8\u00A0%'], best: 0 },
    { label: 'Перемотка во время фильма', v: ['0,10\u00A0с, точно в кадр', '0,15\u00A0с, точно в кадр', '0,04\u00A0с, мимо до 0,6\u00A0с'], best: 0 },
    { label: 'Ошибка цвета (из 255)', v: ['0,5', '1', '1'], best: 0 },
  ],
  honestRowsEn: [
    { label: 'Memory with no file open', v: ['105\u00A0MB', '15\u00A0MB', '11\u00A0MB'], best: 2 },
    { label: 'Memory on 1080p', v: ['243\u00A0MB', '164\u00A0MB', '234\u00A0MB'], best: 1 },
    { label: 'CPU on 1080p (one core)', v: ['8.0\u00A0%', '3.4\u00A0%', '2.1\u00A0%'], best: 2 },
    { label: 'CPU on 4K 60 fps', v: ['7.6\u00A0%', '7.9\u00A0%', '7.8\u00A0%'], best: 0 },
    { label: 'Seek during playback', v: ['0.10\u00A0s, frame-exact', '0.15\u00A0s, frame-exact', '0.04\u00A0s, up to 0.6\u00A0s off'], best: 0 },
    { label: 'Colour error (of 255)', v: ['0.5', '1', '1'], best: 0 },
  ],
};

export const copy = {
  ru: {
    meta: {
      title: 'Moonbow: плеер, который начинается с тишины и открывается в студию',
      description:
        'Нативный плеер для Windows 10 и 11 с приборами колориста, VU-метрами, EBU R128 и торрентами в памяти. Быстрее VLC и MPC-HC, бесплатный и с открытым кодом.',
    },
    nav: [
      { href: '/features/', label: 'Возможности' },
      { href: '/speed/', label: 'Скорость' },
      { href: '/keys/', label: 'Клавиши' },
    ],
    navCta: 'Скачать',
    langSwitch: { href: '/en/', label: 'EN' },
    hero: {
      h1Top: 'Сначала просто плеер.',
      h1Sub: 'Потом целая студия.',
      lede:
        'Открывает фильм за долю секунды в спокойном чёрно-белом окне. Когда нужно глубже, внутри уже ждут видеоскопы колориста, аналоговые VU-метры и EBU\u00A0R128, торренты из памяти, музыка с текстами и пульт на телефоне.',
      ctaDownload: 'Скачать для Windows',
      ctaGithub: 'Исходники на GitHub',
      meta: 'Windows 10 и 11 (x64) · C++20 · Direct2D · libmpv · Бесплатно · GPL-3.0',
      modes: [
        {
          id: 'cinema',
          label: '01 · Кино',
          telemetry: '00:04:37:12 · D3D11VA zero-copy · 0\u00A0% CPU на паузе',
          caption: 'Чёрно-белый интерфейс отступает в тень. Раскадровка над полосой перемотки, главы, петля A-B, закладки и пропуск заставок по звуку.',
        },
        {
          id: 'colorist',
          label: '02 · Колорист',
          telemetry: '16-bit кадр · Вейвформа · Парад · Вектороскоп · CIE 1931',
          caption: 'Проверяйте цвет и экспозицию прямо поверх фильма: вейвформа, ложный цвет, зебры, 4 колеса, кривые и сохранение .cube LUT.',
        },
        {
          id: 'audio',
          label: '03 · Звук и VU',
          telemetry: '−13,4 LUFS · LRA 1,6 LU · 0 VU = −6 dBFS · Гониометр',
          caption: 'Отдельная стойка звукорежиссёра: калиброванные VU-стрелки, громкость EBU\u00A0R128, фазовый гониометр и 56-полосный спектр.',
        },
        {
          id: 'music',
          label: '04 · Музыка',
          telemetry: 'Синхронный .lrc · Gapless · Кроссфейд · WASAPI Exclusive',
          caption: 'Обложка, построчная и пословная заливка текста, сканер громкости, скробблинг Last.fm / ListenBrainz и статус Discord.',
        },
        {
          id: 'torrents',
          label: '05 · Торренты',
          telemetry: 'Буфер в RAM 512\u00A0МБ · 0\u00A0байт на диск · Субтитры внутри',
          caption: 'Бросьте magnet-ссылку или .torrent: сериал раскладывается по сериям, играет из оперативной памяти и очищается после закрытия.',
        },
      ],
    },
    statement: {
      lead: 'Раньше на Windows приходилось выбирать: интерфейс из 2005 года, красивый плеер с двумя кнопками или тяжёлый комбайн.',
      rest: ' Moonbow делает вид, что он минималистичный плеер, ровно до тех пор, пока вы не нажмёте горячую клавишу.',
      facts: [
        { num: '0,42\u00A0с', label: 'До первого кадра 1080p. Само окно появляется через 0,07\u00A0с.' },
        { num: '0\u00A0байт', label: 'Записывается на SSD при просмотре торрента. Буфер живёт в RAM.' },
        { num: '317', label: 'Настроек в коде, но на старте открыты только 40 понятных пунктов.' },
      ],
    },
    chapters: {
      colorist: {
        code: '01:30 · РЕЖИМ КОЛОРИСТА · CTRL+SHIFT+W / A',
        title: 'Анализ кадра, как в грейдинг-студии',
        strong: 'Включается одним тумблером.',
        rest: ' Снимает кадр на паузе в 16 битах без размытия, строит вейвформу, парад RGB/YCbCr, вектороскоп с линией кожи и диаграмму CIE\u00A01931. Поверх видео работают ложный цвет, зебры, клиппинг, рамки кадра и 4 цветовых колеса.',
        tabBench: 'Живой стенд',
        tabApp: 'Скриншоты из Moonbow',
        frames: [
          { id: 'moonbow', label: 'Лунная радуга' },
          { id: 'lighthouse', label: 'Маяк' },
        ],
        uploadLabel: 'Свой кадр',
        looks: [
          { id: 'none', label: 'Оригинал' },
          { id: 'clean', label: 'Контраст' },
          { id: 'warm', label: 'Тёплая плёнка' },
          { id: 'cool', label: 'Холодный мат' },
        ],
        views: [
          { id: 'none', label: 'Картинка' },
          { id: 'false', label: 'Ложный цвет' },
          { id: 'zebra', label: 'Зебры' },
          { id: 'clip', label: 'Клиппинг' },
          { id: 'luma', label: 'Яркость' },
        ],
        before: 'До',
        after: 'После',
        hint: 'Двигайте шторку или крутите колёса. Вейвформа и вектороскоп пересчитываются в браузере по точным формулам Moonbow.',
      },
      audio: {
        code: '02:15 · ЗВУК И МУЗЫКА · CTRL+SHIFT+M',
        title: 'Слышать мало. Увидьте громкость и сцену',
        strong: 'Стойка приборов работает до регулятора громкости.',
        rest: ' Измеряет громкость по стандарту EBU\u00A0R128 (I, M, S, LRA), фазовую корреляцию, баланс и калиброванные аналоговые VU-стрелки. А рядом живёт полноценный музыкальный плеер.',
        play: 'Слушать',
        reset: 'Сброс',
        note: 'Демо-трек синтезируется у вас в браузере и молчит, пока вы не нажмёте «Слушать».',
        musicTab1: 'Музыка и тексты',
        musicTab2: 'Окно стойки',
        musicSpecs: [
          { title: 'Синхронные тексты (.lrc и LRCLIB)', desc: 'Пословная заливка караоке, ручной сдвиг тайминга и режим «Только текст» для ТВ.' },
          { title: 'Нормализация EBU R128 и усиление речи', desc: 'Неразрушающее выравнивание громкости между треками, Dialogue boost и громкость до 200\u00A0%.' },
          { title: 'Прямой вывод и бесшовный кроссфейд', desc: 'WASAPI Exclusive, bitstream AC3/DTS-HD/TrueHD на ресивер, gapless и переход 1–12 с.' },
          { title: 'Свой быстрый парсер тегов', desc: 'Мгновенное чтение MP3, FLAC, Opus, M4A, APE, WavPack и обложки в Проводнике.' },
        ],
      },
      workspaces: {
        code: '03:00 · ВОКРУГ ВОСПРОИЗВЕДЕНИЯ',
        title: 'Один плеер для сериалов, торрентов и автоматизации',
        strong: 'Всё лишнее спрятано, пока вы не позовёте.',
        rest: ' Бросьте magnet-ссылку, вынесите очередь или VU-метры на второй монитор, откройте пульт с телефона по QR-коду или переключитесь на светлую тему.',
        items: [
          {
            id: 'torrent',
            num: '01',
            title: 'Торренты из оперативной памяти',
            sub: 'Magnet и .torrent без износа SSD · Сезоны и субтитры',
            caption: 'Активное видео держится в кольцевом буфере RAM (по умолчанию 512\u00A0МБ). Сериалы сразу собираются в список серий, с поддержкой SOCKS5-прокси и UPnP.',
          },
          {
            id: 'library',
            num: '02',
            title: 'Умная медиатека и сериалы',
            sub: 'Прогресс серий · Умные подборки · Живое слежение за папками',
            caption: 'Файлы не перемещаются. Moonbow сам пропускает заставки по звуковой дорожке, запоминает выбранные аудио/субтитры на сериал и продолжает просмотр с нужной секунды.',
          },
          {
            id: 'palette',
            num: '03',
            title: 'Ctrl+K, открепляемые окна и LAN-пульт',
            sub: '92 команды · Named Pipe IPC · QR-пульт с PIN · Скины JSON',
            caption: 'Выносите любую панель отдельным окном поверх всех окон, делайте контакт-листы 4×4 PNG и вырезайте клипы без перекодирования.',
          },
          {
            id: 'calm',
            num: '04',
            title: 'Спокойный интерфейс на каждый день',
            sub: 'Основные (40) / Все (317) · Светлая, тёмная и OLED-темы',
            caption: 'Никакой перегруженной панели инструментов. Только нужные кнопки (настраиваются правым кликом) и экспорт профилей настроек.',
          },
        ],
      },
      speed: {
        code: '03:45 · СКОРОСТЬ И ЧЕСТНЫЙ ОТЧЁТ',
        title: 'Сравнение без скрытых звёздочек',
        strong: 'Нативный C++20, Win32 и Direct2D.',
        rest: ' Окно рисуется ещё до пробуждения видеодвижка, а на паузе загрузка процессора равна нулю. Ниже реальные замеры против VLC 3.0.24 и MPC-HC 2.8.5.',
        linkText: 'Полный разбор замеров и методика',
      },
      download: {
        code: '04:15 · УСТАНОВКА И ОТКРЫТЫЙ КОД',
        title: 'Бесплатно. Локально. Без телеметрии.',
        lead: 'Никаких аккаунтов, рекламы и скрытых отправок. Сетевые функции (OpenSubtitles, TMDB, LRCLIB, Last.fm, Discord) выключены, пока вы сами не введёте ключ.',
        ctaPrimary: 'Скачать установщик (46\u00A0МБ)',
        ctaZip: 'Portable ZIP (48\u00A0МБ)',
        scoopBtn: 'scoop install moonbow',
        bullets: [
          'Свой офлайн-установщик с сохранением прежних версий и откатом в один клик',
          'Портативный режим: файл portable.txt рядом с exe хранит всю библиотеку на флешке',
          'Текущий релиз 0.4.0. Функции колориста, EBU R128 и торренты уже готовы в ветке main для сборки 0.5.0',
        ],
      },
    },
    compare: {
      cols: ['Возможность', 'Moonbow (main)', 'VLC 3.0.24', 'MPC-HC 2.8.5'],
      groups: [
        {
          title: 'Анализ и студия',
          rows: [
            { label: 'Видеоскопы: вейвформа, парад, вектороскоп, гистограмма, CIE 1931', v: ['Да', 'Нет', 'Нет'] },
            { label: 'Ложный цвет, зебры, клиппинг, пипетка цвета и рамки кадра', v: ['Да', 'Нет', 'Нет'] },
            { label: 'Цветокоррекция: 4 колеса, кривые, вход и экспорт .cube LUT', v: ['Да', 'Ползунки', 'Ползунки'] },
            { label: 'Стойка звука: EBU R128 (I, M, S, LRA), VU-стрелки и гониометр', v: ['Да', 'Нет', 'Нет'] },
          ],
        },
        {
          title: 'Медиа и управление',
          rows: [
            { label: 'Стриминг торрентов и magnet-ссылок только в RAM', v: ['Да', 'Плагин', 'Нет'] },
            { label: 'Сериалы по сезонам, «Продолжить» и пропуск заставки по звуку', v: ['Да', 'В планах (4.0)', 'Только позиция'] },
            { label: 'Пословные тексты .lrc, gapless и плавный кроссфейд', v: ['Да', 'Нет', 'Нет'] },
            { label: 'Палитра Ctrl+K, открепляемые окна, LAN QR-пульт и IPC', v: ['Да', 'Нет', 'Нет'] },
          ],
        },
        {
          title: 'Где конкуренты легче и старше',
          rows: [
            { label: 'Операционные системы', v: ['Только Windows', 'Win, Mac, Linux', 'Только Windows'] },
            { label: 'Память на холостом ходу', v: ['105\u00A0МБ', '15\u00A0МБ', '11\u00A0МБ'] },
            { label: 'Возраст проекта', v: ['с 2026', 'с 2001', 'с 2003'] },
          ],
        },
      ],
    },
    faq: {
      title: 'Частые вопросы',
      items: [
        {
          q: 'Мне нужно разбираться в колористике и LUFS?',
          a: 'Нет. Настройки колориста и аудиоприборы скрыты по умолчанию. Если вам нужен быстрый и чистый плеер для фильмов и музыки, вы их даже не увидите, пока не включите сами.',
        },
        {
          q: 'Что уже в релизе 0.4.0, а что в ветке main?',
          a: 'Релиз 0.4.0 включает медиатеку, сериалы, пропуск заставок по звуку, пословные тексты песен, DVD/Blu-ray из .iso, открепляемые окна и скины. Режим колориста, расширенные приборы EBU R128, торренты в RAM, LAN-пульт и JSON IPC готовы в ветке main для релиза 0.5.0.',
        },
        {
          q: 'Торренты точно не пишут видео на диск?',
          a: 'Точно. Воспроизведение идёт через кольцевой буфер в оперативной памяти (512\u00A0МБ по умолчанию) и очищается при остановке. Как и любой BitTorrent-клиент, плеер видим другим пирам; при необходимости в настройках есть SOCKS5-прокси.',
        },
        {
          q: 'Почему Windows SmartScreen показывает предупреждение?',
          a: 'У бесплатного open-source проекта пока нет дорогого EV-сертификата подписи кода. Нажмите «Подробнее», затем «Выполнить в любом случае». У каждого релиза на GitHub есть хеши SHA-256 и открытый исходный код.',
        },
        {
          q: 'Будут ли версии для macOS или Linux?',
          a: 'Нет. Скорость запуска 0,07\u00A0с и нулевой простой достигаются за счёт прямой работы с Win32, Direct2D, DirectWrite и DirectComposition без кроссплатформенных прослоек.',
        },
      ],
    },
    footer: {
      tagline: 'Бесплатный нативный медиаплеер для Windows 10 и 11 с открытым кодом.',
      cols: [
        {
          title: 'Плеер',
          links: [
            { label: 'Колорист', href: '/#colorist' },
            { label: 'Звук и VU', href: '/#audio' },
            { label: 'Модули и торренты', href: '/#workspaces' },
            { label: 'Скорость', href: '/speed/' },
            { label: 'Клавиши', href: '/keys/' },
          ],
        },
        {
          title: 'Справочник',
          links: [
            { label: 'Все 317 настроек', href: '/features/' },
            { label: 'Сравнение', href: '/#speed' },
            { label: 'Вопросы', href: '/#faq' },
            { label: 'История изменений', href: site.changelog, ext: true },
          ],
        },
        {
          title: 'Открытый код',
          links: [
            { label: 'GitHub', href: site.source, ext: true },
            { label: 'Релизы', href: site.releases, ext: true },
            { label: 'Сообщить о баге', href: site.issues, ext: true },
            { label: 'English', href: '/en/' },
          ],
        },
      ],
    },
  },
  en: {
    meta: {
      title: 'Moonbow: starts as a quiet player, opens into a studio',
      description:
        'Native Windows 10 & 11 media player in C++20 and Direct2D with colorist scopes, calibrated VU & EBU R128 meters, RAM torrent streaming, and detachable workspaces.',
    },
    nav: [
      { href: '/features/', label: 'Features' },
      { href: '/speed/', label: 'Speed' },
      { href: '/keys/', label: 'Keys' },
    ],
    navCta: 'Download',
    langSwitch: { href: '/', label: 'RU' },
    hero: {
      h1Top: 'Starts as a quiet player.',
      h1Sub: 'Opens into a studio.',
      lede:
        'Launches any film in a fraction of a second inside a calm monochrome window. Whenever you want more, colorist video scopes, calibrated analog VU and EBU\u00A0R128 meters, RAM-only torrents, synced lyrics, and a LAN phone remote are already inside.',
      ctaDownload: 'Download for Windows',
      ctaGithub: 'View on GitHub',
      meta: 'Windows 10 & 11 (x64) · C++20 · Direct2D · libmpv · Free · GPL-3.0',
      modes: [
        {
          id: 'cinema',
          label: '01 · Cinema',
          telemetry: '00:04:37:12 · D3D11VA zero-copy · 0\u00A0% CPU paused',
          caption: 'Monochrome chrome steps out of the way. Hover seekbar thumbnails, chapters, A-B loop, bookmarks, and audio-fingerprint intro skip.',
        },
        {
          id: 'colorist',
          label: '02 · Colorist',
          telemetry: '16-bit pause · Waveform · Parade · Vectorscope · CIE 1931',
          caption: 'Inspect color and exposure on the spot: waveform, false color, zebras, 4 color wheels, RGB curves, and 33-point .cube LUT export.',
        },
        {
          id: 'audio',
          label: '03 · VU & Audio',
          telemetry: '−13.4 LUFS · LRA 1.6 LU · 0 VU = −6 dBFS · Goniometer',
          caption: 'A real broadcast audio rack: calibrated analog VU needles, EBU\u00A0R128 loudness, stereo phase goniometer, and 56-band spectrum.',
        },
        {
          id: 'music',
          label: '04 · Music',
          telemetry: 'Word-synced .lrc · Gapless · Crossfade · WASAPI Exclusive',
          caption: 'Album view with word-by-word synced lyrics, EBU R128 loudness normalization, Last.fm / ListenBrainz scrobbling, and Discord Rich Presence.',
        },
        {
          id: 'torrents',
          label: '05 · Torrents',
          telemetry: '512\u00A0MB RAM buffer · 0\u00A0bytes on SSD · Embedded subtitles',
          caption: 'Drop a magnet link or .torrent onto the window: seasons expand by episode, stream straight from RAM, and leave zero files on disk.',
        },
      ],
    },
    statement: {
      lead: 'On Windows you used to pick one: a 2005 interface that plays everything, a sleek player with two buttons, or bloated adware.',
      rest: ' Moonbow stays effortlessly minimal until you press a shortcut and unlock the studio underneath.',
      facts: [
        { num: '0.42\u00A0s', label: 'To the first 1080p frame. The window itself opens in 0.07\u00A0s.' },
        { num: '0\u00A0bytes', label: 'Written to your SSD while streaming torrents. Everything buffers in RAM.' },
        { num: '317', label: 'Settings under the hood, tucked cleanly behind 40 everyday controls.' },
      ],
    },
    chapters: {
      colorist: {
        code: '01:30 · COLORIST MODE · CTRL+SHIFT+W / A',
        title: 'Frame diagnostics like a grading suite',
        strong: 'Disabled until you ask for it.',
        rest: ' Reads paused frames in 16-bit precision without scaling blur, rendering waveform, RGB/YCbCr parade, vectorscope with skin-tone line, and CIE\u00A01931 gamut, plus false color, zebras, clipping, frame guides, and 4 color wheels.',
        tabBench: 'Live bench',
        tabApp: 'Screenshots in Moonbow',
        frames: [
          { id: 'moonbow', label: 'Moonbow' },
          { id: 'lighthouse', label: 'Lighthouse' },
        ],
        uploadLabel: 'Your frame',
        looks: [
          { id: 'none', label: 'Original' },
          { id: 'clean', label: 'Contrast' },
          { id: 'warm', label: 'Warm film' },
          { id: 'cool', label: 'Cool matte' },
        ],
        views: [
          { id: 'none', label: 'Picture' },
          { id: 'false', label: 'False color' },
          { id: 'zebra', label: 'Zebras' },
          { id: 'clip', label: 'Clipping' },
          { id: 'luma', label: 'Luma' },
        ],
        before: 'Before',
        after: 'After',
        hint: 'Drag the split line or turn the color wheels. Both waveform and vectorscope compute live using Moonbow’s exact shader math.',
      },
      audio: {
        code: '02:15 · AUDIO & MUSIC · CTRL+SHIFT+M',
        title: 'Hearing is half the story. Measure the mix.',
        strong: 'Meters read pre-fader audio.',
        rest: ' Real K-weighted EBU\u00A0R128 loudness (I, M, S, LRA), phase correlation, balance, and calibrated analog VU meters, paired with a full music view.',
        play: 'Play',
        reset: 'Reset',
        note: 'Synthesized locally in your browser; silent until you press Play.',
        musicTab1: 'Music & lyrics',
        musicTab2: 'Metering rack',
        musicSpecs: [
          { title: 'Synced lyrics (.lrc & LRCLIB)', desc: 'Word-by-word karaoke fill, manual offset memory per track, and full-screen Lyrics-Only mode.' },
          { title: 'EBU R128 scanner & Dialogue boost', desc: 'Non-destructive loudness normalization, speech clarity filter, and up to 200\u00A0% volume gain.' },
          { title: 'WASAPI Exclusive & gapless crossfade', desc: 'TrueHD / DTS-HD / AC3 receiver passthrough, zero-gap playback, and 1 to 12 second crossfades.' },
          { title: 'Custom fast tag parser', desc: 'Instant scanning across MP3, FLAC, Opus, M4A, APE, WavPack, plus Windows Explorer thumbnails.' },
        ],
      },
      workspaces: {
        code: '03:00 · BEYOND PLAYBACK',
        title: 'One player for shows, torrents, and automation',
        strong: 'Depth without screen clutter.',
        rest: ' Stream magnet links from RAM, pop instruments onto a second display, steer playback from your phone via QR code, or switch JSON skins live.',
        items: [
          {
            id: 'torrent',
            num: '01',
            title: 'RAM-only torrent streaming',
            sub: 'Magnet & .torrent with zero SSD writes · Seasons & subtitles',
            caption: 'Active streams stay inside a 512\u00A0MB RAM ring buffer and vanish when you stop. Seasons organize automatically with internal subtitles, audio dubs, SOCKS5 proxy, and UPnP.',
          },
          {
            id: 'library',
            num: '02',
            title: 'Smart library & series tracking',
            sub: 'Season progress · Smart Views · Live folder watching',
            caption: 'Never moves or renames your files. Skips intros by local audio fingerprinting, carries audio/subtitle preferences across episodes, and resumes right where you stopped.',
          },
          {
            id: 'palette',
            num: '03',
            title: 'Ctrl+K palette, detached windows & LAN remote',
            sub: '92 commands · Named Pipe IPC · QR phone remote · JSON skins',
            caption: 'Detach any panel into an always-on-top floating window, export 4×4 PNG contact sheets, or cut lossless A-B video clips.',
          },
          {
            id: 'calm',
            num: '04',
            title: 'Calm everyday mode',
            sub: 'Basic (40) / All (317) settings · Light, dark & OLED skins',
            caption: 'Keep only the buttons you actually use on the control bar, export/import settings profiles, and filter modified options.',
          },
        ],
      },
      speed: {
        code: '03:45 · BENCHMARKS & TRADE-OFFS',
        title: 'Speed measured from outside the window',
        strong: 'Native C++20, Win32, and Direct2D.',
        rest: ' The window paints before libmpv finishes waking up, and paused video takes 0\u00A0% CPU. Below are median measurements alongside VLC 3.0.24 and MPC-HC 2.8.5.',
        linkText: 'Full benchmark & methodology',
      },
      download: {
        code: '04:15 · INSTALL & SOURCE',
        title: 'Free. Local by default. Open source.',
        lead: 'No accounts, no ads, no telemetry. Online lookups (OpenSubtitles, TMDB, LRCLIB, Last.fm, Discord) stay off unless you explicitly enable them.',
        ctaPrimary: 'Download Installer (46\u00A0MB)',
        ctaZip: 'Portable ZIP (48\u00A0MB)',
        scoopBtn: 'scoop install moonbow',
        bullets: [
          'Custom offline native installer with built-in multi-version rollback',
          'True portable mode: drop portable.txt next to Moonbow.exe to keep data beside it',
          'Current release is 0.4.0. Colorist tools, expanded EBU R128, and RAM torrents are complete on main for 0.5.0',
        ],
      },
    },
    compare: {
      cols: ['Capability', 'Moonbow (main)', 'VLC 3.0.24', 'MPC-HC 2.8.5'],
      groups: [
        {
          title: 'Studio & diagnostics',
          rows: [
            { label: 'Video scopes: waveform, parade, vectorscope, histogram, CIE 1931', v: ['Yes', 'No', 'No'] },
            { label: 'False color, zebras, channel clipping, picker & frame guides', v: ['Yes', 'No', 'No'] },
            { label: 'Grading: 4 wheels, RGB curves, input & 33-pt .cube LUT export', v: ['Yes', 'Sliders', 'Sliders'] },
            { label: 'Audio rack: EBU R128 (I, M, S, LRA), analog VU & goniometer', v: ['Yes', 'No', 'No'] },
          ],
        },
        {
          title: 'Media & control',
          rows: [
            { label: 'RAM-only torrent & magnet streaming', v: ['Yes', 'Plugin', 'No'] },
            { label: 'Series by season, Continue Watching & audio intro skip', v: ['Yes', 'VLC 4 planned', 'Resume only'] },
            { label: 'Word-synced .lrc lyrics, gapless & crossfade', v: ['Yes', 'No', 'No'] },
            { label: 'Ctrl+K palette, detached windows, LAN QR remote & JSON IPC', v: ['Yes', 'No', 'No'] },
          ],
        },
        {
          title: 'Honest trade-offs',
          rows: [
            { label: 'Platforms', v: ['Windows only', 'Win, Mac, Linux', 'Windows only'] },
            { label: 'Idle memory', v: ['105\u00A0MB', '15\u00A0MB', '11\u00A0MB'] },
            { label: 'Project age', v: ['2026', '2001', '2003'] },
          ],
        },
      ],
    },
    faq: {
      title: 'Questions and answers',
      items: [
        {
          q: 'Do I need to understand grading scopes or LUFS?',
          a: 'No. Colorist tools and audio meters stay hidden by default. If you just want a fast, quiet player for movies and music, nothing extra gets in your way.',
        },
        {
          q: 'Which features are in 0.4.0 vs main?',
          a: 'Tagged release 0.4.0 ships the smart library, series grouping, audio intro skip, word-synced lyrics, DVD/Blu-ray ISO menus, detached windows, and JSON skins. Colorist scopes/grading, expanded EBU R128 meters, RAM torrents, LAN QR remote, and Named Pipe IPC are complete on main for 0.5.0.',
        },
        {
          q: 'Do torrent streams write anything to disk?',
          a: 'No media data is written to your SSD or HDD. Playback uses a RAM ring buffer (512\u00A0MB default) and clears on stop. Peers see your IP while streaming; a SOCKS5 proxy is built into Network settings.',
        },
        {
          q: 'Why does Windows SmartScreen warn on the beta installer?',
          a: 'The open-source project does not yet pay for an EV code-signing certificate. Click More info, then Run anyway. Every GitHub release includes SHA-256 checksums and full source.',
        },
        {
          q: 'Will macOS or Linux versions be released?',
          a: 'No. Moonbow’s 0.07\u00A0s window launch and zero-copy DirectComposition pipeline rely directly on native Windows APIs.',
        },
      ],
    },
    footer: {
      tagline: 'Free, open-source native media player for Windows 10 and 11.',
      cols: [
        {
          title: 'Player',
          links: [
            { label: 'Colorist', href: '/en/#colorist' },
            { label: 'VU & Audio', href: '/en/#audio' },
            { label: 'Workspaces & Torrents', href: '/en/#workspaces' },
            { label: 'Speed', href: '/speed/' },
            { label: 'Keys', href: '/keys/' },
          ],
        },
        {
          title: 'Reference',
          links: [
            { label: 'All 317 settings', href: '/features/' },
            { label: 'Comparison', href: '/en/#speed' },
            { label: 'FAQ', href: '/en/#faq' },
            { label: 'Changelog', href: site.changelog, ext: true },
          ],
        },
        {
          title: 'Open source',
          links: [
            { label: 'GitHub', href: site.source, ext: true },
            { label: 'Releases', href: site.releases, ext: true },
            { label: 'Report an issue', href: site.issues, ext: true },
            { label: 'Русский', href: '/' },
          ],
        },
      ],
    },
  },
} as const;
