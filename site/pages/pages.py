"""The site's pages: slug, names in both languages, the one line the nav panel shows, and the panel icon.
The order is the nav's. A page's source is pages/<slug>.src.html."""

ICONS = {
    'video': '<rect x="3" y="5" width="18" height="14" rx="2"/><path d="m10 9 5 3-5 3z"/>',
    'library': '<rect x="4" y="4" width="4" height="16" rx="1"/><rect x="10" y="4" width="4" height="16" rx="1"/><path d="m16.5 5 3.5 15"/>',
    'music': '<path d="M9 18V6l10-2v12"/><circle cx="6.5" cy="18" r="2.5"/><circle cx="16.5" cy="16" r="2.5"/>',
    'subtitles': '<rect x="3" y="5.5" width="18" height="13" rx="2"/><path d="M7 14.5h4M13 14.5h4M7 11h10"/>',
    'torrents': '<path d="M6 4v8a6 6 0 0 0 12 0V4"/><path d="M6 8h3M15 8h3"/>',
    'colorist': '<circle cx="12" cy="12" r="8"/><circle cx="12" cy="12" r="2.5"/><path d="M12 4v5.5M18.9 16l-4.8-2.8M5.1 16l4.8-2.8"/>',
    'control': '<rect x="3" y="6" width="18" height="12" rx="2"/><path d="M7 10h.01M11 10h.01M15 10h.01M7 14h10"/>',
    'looks': '<circle cx="12" cy="12" r="8"/><path d="M12 4a8 8 0 0 0 0 16z" fill="currentColor"/>',
    'privacy': '<path d="M12 3 5 6v5c0 4.5 3 8 7 10 4-2 7-5.5 7-10V6z"/><path d="m9 12 2 2 4-4"/>',
}

# slug: (Russian name, English name, Russian line, English line)
PLAYER = {
    'video': ('Видео', 'Video', 'HDR, RTX-апскейл, превью на перемотке', 'HDR, RTX upscaling, previews on the seek bar'),
    'library': ('Медиатека и сериалы', 'Library and series', 'Сезоны, «Продолжить», пропуск заставки', 'Seasons, Continue Watching, skip intro'),
    'music': ('Музыка и звук', 'Music and sound', 'Тексты песен, VU-стрелки, EBU R128', 'Lyrics, VU meters, EBU R128'),
    'subtitles': ('Субтитры', 'Subtitles', 'OpenSubtitles, стили, двое субтитров', 'OpenSubtitles, styles, two at once'),
    'torrents': ('Торренты', 'Torrents', 'Magnet-ссылка играет без загрузки', 'A magnet link plays without a download'),
    'colorist': ('Колорист', 'Colorist', 'Видеоскопы, ложный цвет, LUT', 'Video scopes, false colour, LUTs'),
    'control': ('Управление', 'Control', '82 команды, пульт с телефона, JSON', '82 commands, phone remote, JSON'),
    'looks': ('Оформление', 'Looks', 'Пять тем, свои скины, отдельные окна', 'Five themes, own skins, separate windows'),
    'privacy': ('Приватность', 'Privacy', 'Что уходит в сеть и что нет', 'What goes online and what never does'),
}
OTHER = {
    'download': ('Установка', 'Install'),
    'roadmap': ('Планы', 'Roadmap'),
}
SLUGS = list(PLAYER) + list(OTHER)


def name(slug, lang):
    if slug == 'home':
        return 'Moonbow'
    row = PLAYER.get(slug) or OTHER[slug]
    return row[0] if lang == 'ru' else row[1]
