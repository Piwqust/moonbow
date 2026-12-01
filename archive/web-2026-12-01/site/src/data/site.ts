// Every word on the site lives here or in src/data/app/*.json (generated from the player's code by
// `npm run extract`). Facts come from the repository: README.md, CHANGELOG.md, src/, qa/perf.
//
// The site describes the `main` branch: the colorist tools, the audio meters' loudness and the torrent
// streaming are in CHANGELOG "Unreleased", not in the 0.4.0 release. Publish it with the release that has
// them: `release.version` and `release.shipped` below say which one that is.
// Media on the screenshots is invented (films, the series "Дом у моря", artists, albums). The moonbow frame
// is the app's own picture (res/images/subtitle-frame.jpg, made in orvey); the other frames are Unsplash
// photos (credits.json). Sound is synthesized.

export const site = {
  name: 'Moonbow',
  url: 'https://moonbow.angleford.co',
  source: 'https://github.com/Piwqust/moonbow',
  releases: 'https://github.com/Piwqust/moonbow/releases/latest',
  issues: 'https://github.com/Piwqust/moonbow/issues/new/choose',
  changelog: 'https://github.com/Piwqust/moonbow/blob/main/CHANGELOG.md',
  license: 'GPL-3.0',
  year: 2026,
  title: 'Moonbow: плеер для Windows, который умеет всё',
  description:
    'Moonbow: бесплатный плеер для Windows 10 и 11, который умеет всё. Кино, музыка и торренты по двойному щелчку, а когда нужно разобраться: видеоскопы и цветокоррекция колориста, приборы звука EBU R128, медиатека.',
};

// Which release carries what the page shows. `shipped: false` until the release with the colorist tools,
// the meters' loudness and the torrents is out; the download page says so while it is false.
export const release = { version: '0.5.0', shipped: false, current: '0.4.0' };

export const nav = [
  { href: '/features/', label: 'Возможности' },
  { href: '/speed/', label: 'Скорость' },
  { href: '/keys/', label: 'Клавиши' },
];

export const download = {
  setup: {
    href: 'https://github.com/Piwqust/moonbow/releases/latest/download/Moonbow-windows-x64-setup.exe',
    label: 'Установщик',
    size: '46 МБ',
    file: 'Moonbow-windows-x64-setup.exe',
  },
  zip: {
    href: 'https://github.com/Piwqust/moonbow/releases/latest/download/Moonbow-windows-x64.zip',
    label: 'Архив zip',
    size: '48 МБ',
    file: 'Moonbow-windows-x64.zip',
  },
  requirements: 'Windows 10 или 11, 64 бита',
};

// Counts come from the player's code (npm run extract): settings.json, actions.json, formats.json.
export const counts = { settings: 238, commands: 79, formats: 84 };

// ---------------------------------------------------------------------------------------------
// The hero.
export const hero = {
  lede: 'Кино, музыка и торренты по двойному щелчку. А когда нужно разобраться, включите колориста или приборы звукорежиссёра: они уже внутри.',
  small: 'Бесплатно · Windows 10 и 11 · открытый код GPL-3.0',
};

export const chapters = [
  { id: 'spectrum', label: 'Разложение' },
  { id: 'grade', label: 'Цвет' },
  { id: 'sound', label: 'Звук' },
  { id: 'more', label: 'Остальное' },
  { id: 'speed', label: 'Скорость' },
  { id: 'compare', label: 'Сравнение' },
  { id: 'faq', label: 'Вопросы' },
];

// ---------------------------------------------------------------------------------------------
// The signature scene: five stages of one frame. The maths is the player's (src/video/Scopes.cpp).
export const stages = [
  {
    id: 'frame',
    title: 'Кадр',
    text: 'Для плеера это картинка. Для Moonbow это ещё и данные: у каждого из этих точек есть яркость, цвет и своё место.',
  },
  {
    id: 'light',
    title: 'Свет',
    tag: 'вейвформа',
    text: 'Каждая точка осталась в своей колонке и поднялась на высоту своей яркости. Слева тёмный берег, справа луна. Так видно пересвет и провал в чёрное, не глядя на картинку.',
  },
  {
    id: 'channels',
    title: 'Каналы',
    tag: 'парад RGB',
    text: 'Точка разделилась на красный, зелёный и синий. Если канал выше или ниже остальных, в кадре перекос цвета. Колорист выравнивает по этим трём горкам.',
  },
  {
    id: 'colour',
    title: 'Цвет',
    tag: 'вектороскоп',
    text: 'Яркость выброшена, осталась краска: угол это оттенок, расстояние от центра насыщенность. Прямая линия это тон кожи.',
  },
  {
    id: 'gamut',
    title: 'Охват',
    tag: 'CIE 1931',
    text: 'Подкова это всё, что различает глаз. Треугольники это охваты экранов: Rec.709, P3 и Rec.2020. Облако показывает, сколько из этого использует кадр.',
  },
];

// A note under the stages for each frame. Facts about the picture, not about the player.
export const frameNotes: Record<string, string> = {
  moonbow:
    'Лунная радуга кажется глазу белой: цвета в ней слишком мало для глаза в темноте. Приборы его видят. Отсюда и имя плеера.',
  lighthouse:
    'Закат за маяком: синее небо растягивает облако к синему углу, а жёлтый свет фонаря даёт отдельную струйку к жёлтому.',
  own: 'Ваш кадр. Он не покидает этой страницы: всё считается у вас в браузере.',
};

// ---------------------------------------------------------------------------------------------
// The colorist's bench.
export const grade = {
  lede: 'Те же колёса и та же формула, что в окне цветокоррекции Moonbow (moonbow-grade.glsl). Тяните точки, выбирайте луки: картинка, вейвформа и вектороскоп следуют за рукой.',
  looks: [
    { id: 'none', label: 'Без коррекции' },
    { id: 'clean', label: 'Чистый контраст' },
    { id: 'warm', label: 'Тёплая плёнка' },
    { id: 'cool', label: 'Холодный мат' },
  ],
  views: [
    { id: 'none', label: 'Картинка', key: '' },
    { id: 'false', label: 'Ложный цвет', key: 'Ctrl+Shift+E' },
    { id: 'zebra', label: 'Зебры', key: 'Ctrl+Shift+Z' },
    { id: 'clip', label: 'Клиппинг', key: 'Ctrl+Shift+C' },
    { id: 'luma', label: 'Яркость', key: '' },
  ],
  inPlayer: [
    'Видеоскопы в отдельном окне для второго монитора: вейвформа, парад RGB и YCbCr, вектороскоп, гистограмма, CIE 1931.',
    'Ложный цвет, зебры, клиппинг, яркость и отдельные каналы поверх картинки, пипетка, направляющие кадра.',
    'Четыре колеса (lift, gamma, gain, offset), кривые, баланс белого, до и после, отмена и повтор.',
    'LUT .cube на входе и сохранение вашей коррекции как LUT на 33 точки для монтажа или монитора камеры.',
  ],
};

// ---------------------------------------------------------------------------------------------
// The sound bench.
export const sound = {
  lede: 'Нажмите Play: это трек, который слушает Moonbow в окне приборов. Громкость считается по EBU R128 (K-взвешивание, окна 400 мс и 3 с, гейтинг), стерео по сэмплам, а не по картинке из каталога.',
  note: 'Трек сделан в браузере, 20 секунд, 96 ударов в минуту. Приборы читают его так же, как читали бы ваш файл.',
  inPlayer: [
    'Окно приборов (Ctrl+Shift+M): VU-стрелки с калибровкой, громкость EBU R128 (I, M, S, LRA), уровни с индикаторами клиппинга, гониометр, корреляция, баланс и спектр.',
    'Любой прибор отдельным окном: поставьте VU на второй монитор, а плеер оставьте на первом.',
    'Громкость измеряется до регулятора звука: тише не значит «другая запись».',
  ],
};

// ---------------------------------------------------------------------------------------------
// Everything else: the other bands of the spectrum.
export type Band = {
  id: string;
  title: string;
  lead: string;
  facts: { h: string; p: string }[];
  shot?: string;
  alt?: string;
};
export const bands: Band[] = [
  {
    id: 'cinema',
    title: 'Кино',
    lead: 'Двойной щелчок, и фильм идёт. Дальше всё, ради чего раньше ставили три программы.',
    shot: 'player-seek',
    alt: 'Плеер: над полосой перемотки превью кадра и название главы',
    facts: [
      { h: 'Полоса перемотки', p: 'Превью кадров над ней, главы, петля A-B, щелчок попадает ровно в кадр.' },
      { h: 'Сериалы', p: 'Пропуск заставки по звуку даже без глав, «следующая серия» на титрах, дорожки и субтитры помнятся.' },
      { h: 'Картинка', p: 'Апскейл NVIDIA RTX и Intel, RTX Video HDR, тональная компрессия HDR, свои шейдеры .glsl, DVD и Blu-ray с меню из образа.' },
      { h: 'Звук', p: 'AC3, DTS-HD и TrueHD на ресивер как есть, монопольный WASAPI, громкость до 200 %.' },
      { h: 'Субтитры', p: 'Стили выбираются на живом кадре, вторые субтитры сверху, поиск в OpenSubtitles и автозагрузка.' },
    ],
  },
  {
    id: 'music',
    title: 'Музыка',
    lead: 'Экран с обложкой, текст идёт вместе с песней, а на полосе перемотки настоящая волна трека.',
    shot: 'music-lyrics',
    alt: 'Экран музыки: обложка альбома и синхронный текст песни',
    facts: [
      { h: 'Тексты', p: 'Синхронные, по словам, из .lrc рядом с файлом, из тегов или LRCLIB, если разрешите.' },
      { h: 'Переходы', p: 'Без пауз между треками, плавный переход от 1 до 12 секунд.' },
      { h: 'Теги', p: 'Свой быстрый разбор MP3, FLAC, Ogg, Opus, M4A, WAV, AIFF, APE и WavPack. Обложки в Проводнике.' },
      { h: 'Вокруг', p: 'Last.fm и ListenBrainz, статус в Discord, подкасты и аудиокниги продолжаются с места.' },
    ],
  },
  {
    id: 'torrents',
    title: 'Торренты',
    lead: 'Бросьте magnet-ссылку или .torrent на окно, и это играет. На диск ничего не пишется.',
    shot: 'torrent',
    alt: 'Страница торрента: раздача из шести серий',
    facts: [
      { h: 'В памяти', p: 'Что играет, то держится в памяти, по умолчанию до 512 МБ. Остановили, и оно ушло.' },
      { h: 'Сезоны', p: 'Страница с сериями, названия и постеры по желанию из TVmaze и TMDB, «Продолжить: S04E02».' },
      { h: 'Субтитры и дорожки', p: 'Субтитры из раздачи подхватываются сами, отдельные дорожки звука попадают в меню.' },
      { h: 'Честно', p: 'Как любой клиент, Moonbow виден другим участникам и отдаёт им части. Если провайдер режет BitTorrent, в настройках есть SOCKS5-прокси.' },
    ],
  },
  {
    id: 'library',
    title: 'Медиатека',
    lead: 'Ваши файлы остаются где лежали. Moonbow только помнит, где вы остановились.',
    shot: 'library-home',
    alt: 'Главная медиатеки: продолжить просмотр с остатком времени',
    facts: [
      { h: 'Продолжить', p: 'С остатком времени у каждого, следующая серия, недавние и частые папки.' },
      { h: 'Сериалы', p: 'По сезонам, и аниме без номера сезона тоже: «[Group] Show - 05 (1080p)».' },
      { h: 'Музыка', p: 'Песни, альбомы с шапкой, исполнители, жанры, плейлисты, история.' },
      { h: 'Поиск', p: 'В любом порядке слов, значки «Новое» и «Битый файл», постеры из TMDB со своим ключом.' },
    ],
  },
  {
    id: 'control',
    title: 'Управление',
    lead: 'Любое действие по названию, любая часть плеера в своём окне, любая клавиша ваша.',
    facts: [
      { h: 'Ctrl+K', p: 'Палитра команд: действия, настройки, треки, главы, закладки, переход по таймкоду.' },
      { h: 'Окна', p: 'Управление, полоса перемотки, обложка, текст, очередь, приборы: каждое отдельным окном, и раскладка запоминается.' },
      { h: 'Вид', p: 'Тёмная, светлая и системная тема, скины из JSON с перезагрузкой на лету, свой набор кнопок панели.' },
      { h: 'Настройки', p: 'Переключатель «Основные / Все». Основные это 40 пунктов с объяснением, все 238 для тех, кто любит ковыряться.' },
    ],
  },
];

// ---------------------------------------------------------------------------------------------
// The photo finish (design/lab/photofinish, rules in design/explorations/2026-11-28-photofinish-rules.md).
// Times in seconds from the process start, medians of qa/perf/compare/results-2026-11-21: first = the first
// frame of a 1080p H.264 film. They change only with a new measurement.
export const race = {
  date: '21.11.2026',
  machine: 'Intel Core i9-14900K, NVIDIA GeForce RTX 4080, Windows 11, монитор 3840×2160, 240 Гц, HDR',
  source: 'https://github.com/Piwqust/moonbow/tree/main/qa/perf/compare',
  span: 3.1,
  players: [
    { id: 'moonbow', name: 'Moonbow', version: '0.2.0', window: 0.07, first: 0.42 },
    { id: 'vlc', name: 'VLC', version: '3.0.24', window: 1.094, first: 1.583 },
    { id: 'mpc', name: 'MPC-HC', version: '2.8.5', window: 1.518, first: 2.398 },
  ],
};

// Honest rows: where the others win, it says so.
export const costs = [
  { label: 'Память без файла', v: ['105 МБ', '15 МБ', '11 МБ'], best: 2 },
  { label: 'Память на 1080p', v: ['243 МБ', '164 МБ', '234 МБ'], best: 1 },
  { label: 'Процессор на 1080p, одно ядро', v: ['8,0 %', '3,4 %', '2,1 %'], best: 2 },
  { label: 'Процессор на 4K 60 к/с', v: ['7,6 %', '7,9 %', '7,8 %'], best: -1 },
  { label: 'Перемотка во время фильма', v: ['0,10 с, точно в кадр', '0,15 с, точно в кадр', '0,04 с, мимо до 0,6 с'], best: -1 },
  { label: 'Потерянные кадры на 1080p', v: ['нет', 'нет', 'нет'], best: -1 },
  { label: 'Ошибка цвета, из 255', v: ['0,5', '1', '1'], best: 0 },
];

// ---------------------------------------------------------------------------------------------
// The comparison sheet. Out of the box, no plugins or extensions, as of 1 December 2026.
// ✓ = built in, text = what there is instead, — = nothing. VLC 3.0.24 (22.09.2026), MPC-HC 2.8.5 (06.11.2026).
export const compare = {
  date: '1 декабря 2026',
  versions: ['Moonbow (ветка main)', 'VLC 3.0.24', 'MPC-HC 2.8.5'],
  groups: [
    {
      title: 'Проверять',
      rows: [
        { label: 'Видеоскопы: вейвформа, парад, вектороскоп, гистограмма, CIE', v: ['yes', 'no', 'no'] },
        { label: 'Ложный цвет, зебры, клиппинг поверх картинки', v: ['yes', 'no', 'no'] },
        { label: 'Колёса lift, gamma, gain, кривые, LUT .cube', v: ['yes', 'ползунки', 'ползунки'] },
        { label: 'Громкость EBU R128: M, S, I, LRA', v: ['yes', 'no', 'no'] },
        { label: 'Гониометр, корреляция, баланс', v: ['yes', 'no', 'no'] },
        { label: 'VU-стрелки и спектр', v: ['yes', 'визуализации', 'no'] },
      ],
    },
    {
      title: 'Вокруг файла',
      rows: [
        { label: 'Торрент и magnet-ссылка без плагина', v: ['yes', 'сторонний плагин', 'no'] },
        { label: 'Сериалы по сезонам, «продолжить»', v: ['yes', 'ждут в VLC 4', 'помнит место'] },
        { label: 'Синхронные тексты песен из .lrc', v: ['yes', 'no', 'no'] },
        { label: 'Поиск и загрузка субтитров', v: ['yes', 'расширение', 'yes'] },
        { label: 'Любое действие по названию, Ctrl+K', v: ['yes', 'no', 'no'] },
        { label: 'Бесплатно, открытый код', v: ['GPL-3.0', 'GPL-2.0', 'GPL-3.0'] },
      ],
    },
    {
      title: 'Где Moonbow уступает',
      rows: [
        { label: 'Платформы', v: ['только Windows', 'везде', 'только Windows'] },
        { label: 'Возраст', v: ['с ноября 2026', 'с 2001', 'с 2003'] },
      ],
    },
  ],
  footnote:
    'Из коробки: без плагинов, расширений и своих шейдеров. Ползунки яркости, контраста и насыщенности есть и у VLC, и у MPC-HC. VLC 4.0 с медиатекой пока в разработке. Если нашли ошибку в таблице, напишите в Issues, поправим.',
};

// ---------------------------------------------------------------------------------------------
export const faq = [
  {
    q: 'Что такое Moonbow?',
    a: 'Бесплатный плеер для Windows 10 и 11 с открытым кодом (GPL-3.0). Он играет через libmpv, движок mpv, а вокруг сделан свой интерфейс: медиатека, торренты, инструменты колориста, приборы звука, субтитры, тексты песен.',
  },
  {
    q: 'Мне нужно быть колористом или звукорежиссёром?',
    a: 'Нет. Инструменты колориста выключены, пока вы не включите их в настройках (Настройки, Колорист). Приборы звука открываются отдельным окном по Ctrl+Shift+M. Без них Moonbow просто быстрый и тихий плеер.',
  },
  {
    q: 'Чем это отличается от VLC, MPC-HC и mpv?',
    a: 'Видеоскопы, цветокоррекция, приборы по EBU R128, торренты, сериалы по сезонам и тексты песен встроены и работают из коробки. Взамен Moonbow моложе (первый релиз в ноябре 2026), занимает больше памяти на холостом ходу и есть только на Windows. Таблица выше с версиями и датой.',
  },
  {
    q: 'Торренты: что с диском и приватностью?',
    a: 'Ничего не пишется на диск: что играет, держится в памяти, по умолчанию до 512 МБ. Как любой торрент-клиент, Moonbow показывает ваш IP другим участникам раздачи и отдаёт им части того, что играет. Если провайдер режет BitTorrent, в настройках есть SOCKS5-прокси. Сам Moonbow ничего не ищет и не раздаёт: вы добавляете файлы и ссылки сами.',
  },
  {
    q: 'Что уходит в сеть?',
    a: 'Раз в день проверка версии на GitHub, её можно выключить. Всё остальное выключено, пока вы не включите: тексты LRCLIB, субтитры OpenSubtitles, постеры TMDB, Last.fm, Discord. Телеметрии и учётной записи нет.',
  },
  {
    q: 'Почему SmartScreen предупреждает?',
    a: 'Сборка пока не подписана сертификатом. Нажмите «Подробнее», затем «Выполнить в любом случае». Каждый файл на странице релиза лежит рядом с .sha256, обновления подписаны ключом Moonbow.',
  },
  {
    q: 'А macOS и Linux?',
    a: 'Нет. Moonbow построен на Win32, Direct2D и DirectComposition для 64-битной Windows 10 и 11.',
  },
  {
    q: 'Он правда умеет всё?',
    a: 'Нет такой программы. Но на «а можно…» у Moonbow чаще всего есть настройка, окно или команда: 238 настроек, 79 команд, 84 формата файлов, и всё это находится по Ctrl+K. Чего не нашли, напишите в Issues.',
  },
];

// ---------------------------------------------------------------------------------------------
// Frames on the page. `src` is served from src/assets/frames; credit shows in the colophon.
export const frames = [
  {
    id: 'moonbow',
    label: 'Лунная радуга',
    credit: 'кадр сделан в orvey для Moonbow',
    alt: 'Ночное озеро, над ним бледная лунная радуга и полная луна, человек на деревянном пирсе',
  },
  {
    id: 'lighthouse',
    label: 'Маяк',
    credit: 'фото: Joshua Hibbert, Unsplash',
    alt: 'Белый маяк с красной крышей на фоне синего закатного неба',
  },
];

export { default as credits } from './credits.json';
