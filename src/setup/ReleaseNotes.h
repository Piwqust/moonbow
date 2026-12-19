#pragma once
// What each version brings: the setup shows it before an update, Moonbow once after one.
// When the version in res/app.rc goes up, add its entry on top: one plain line per change.

#include "Installer.h"

#include <string>
#include <vector>

namespace setup {

struct ReleaseNote {
    const wchar_t* version;
    const wchar_t* en;  // lines split by \n
    const wchar_t* ru;
};

inline constexpr ReleaseNote kReleaseNotes[] = {
    {L"0.8.0",
     L"The first start asks how much Moonbow you want: only the player, one with a library, or everything.\n"
     L"Parts you don't need switch off for good: Settings → General → What's in Moonbow.\n"
     L"Play on TV: DLNA TVs and speakers, Chromecast. What the TV can't play is converted on the way.\n"
     L"Podcasts: follow shows, see what is new, go on from where you stopped.\n"
     L"Edit tags and covers, of one song or of many at once.\n"
     L"Ctrl and the wheel zoom to the pointer; 360° video, noise reduction, Ctrl+C copies the frame.\n"
     L"Save as MP4, MP3 or GIF (Ctrl+S); go to a time (Ctrl+G); put the PC to sleep after the film.\n"
     L"The key layouts of VLC and Media Player Classic: Settings → Controls.",
     L"Первый запуск спрашивает, сколько Moonbow вам нужно: только плеер, с медиатекой или всё сразу.\n"
     L"Лишние части выключаются совсем: «Настройки → Общие → Что есть в Moonbow».\n"
     L"Показ на телевизоре: DLNA и Chromecast. Что телевизор не умеет, перекодируется на ходу.\n"
     L"Подкасты: подписки, новые выпуски сверху, каждый продолжается с места остановки.\n"
     L"Правка тегов и обложек: у одной песни или сразу у многих.\n"
     L"Ctrl + колесо приближает к курсору; видео 360°, подавление шума, Ctrl+C копирует кадр.\n"
     L"Сохранение в MP4, MP3 и GIF (Ctrl+S), переход ко времени (Ctrl+G), сон компьютера после фильма.\n"
     L"Раскладки клавиш VLC и Media Player Classic: «Настройки → Управление»."},
    {L"0.7.0",
     L"Drag the seek bar and the picture follows the pointer frame by frame, silently, until you let go.\n"
     L"A click on the seek bar reaches its exact frame more than twice as fast; Shift-click takes the nearest keyframe.\n"
     L"Dragging to the very end no longer opens the next file before you let go.\n"
     L"The first video from the library starts sooner, and a file plays at once, however big its folder is.\n"
     L"Playlists with tens of thousands of entries open without a stall.\n"
     L"The Color report (Ctrl+Shift+H) lists your own picture settings, so a forgotten hue is easy to find.",
     L"Тяните ползунок по шкале: картинка идёт за курсором кадр за кадром и без звука, пока не отпустите.\n"
     L"Клик по шкале находит точный кадр вдвое быстрее; Shift + клик берёт ближайший ключевой кадр.\n"
     L"Если дотянуть ползунок до самого конца, следующий файл не откроется, пока вы его держите.\n"
     L"Первое видео из медиатеки открывается быстрее, а файл играет сразу, даже если папка огромная.\n"
     L"Плейлисты на десятки тысяч записей открываются без задержки.\n"
     L"«Отчёт о цвете» (Ctrl+Shift+H) показывает ваши настройки картинки: забытый оттенок легко найти."},
    {L"0.6.0",
     L"The loudness of your whole music library is measured in the background; every song plays at your level.\n"
     L"Skip intros and credits, found by sound, and Moonbow can skip them by itself.\n"
     L"Save the A-B loop as an MP4 or a GIF, and start videos in a small window.\n"
     L"Find internet radio stations by name, country and genre; a cut stream comes back by itself.\n"
     L"Pauses when the headphones come out or another app plays sound; checks itself after the PC wakes up.\n"
     L"Colors fit the screen they are on; the Color report (Ctrl+Shift+H) says what Moonbow does.\n"
     L"A frozen window leaves a report, two failed starts end in a safe start, scans run in a helper process.\n"
     L"Mark a series by hand, and step through subtitle lines with Shift+, Shift+. and R.",
     L"Громкость всей музыкальной библиотеки измеряется в фоне, и каждая песня играет на вашем уровне.\n"
     L"Пропуск заставки и титров: их находят по звуку, а Moonbow может пропускать их сам.\n"
     L"Отрезок между метками A и B сохраняется как MP4 или GIF; видео можно запускать в маленьком окне.\n"
     L"Поиск интернет-радио по названию, стране и жанру; оборванный поток подключается снова сам.\n"
     L"Пауза, когда вынули наушники или другая программа начала звучать; после сна плеер проверяет себя.\n"
     L"Цвета подстраиваются под экран; «Отчёт о цвете» (Ctrl+Shift+H) говорит, что делает Moonbow.\n"
     L"Зависание оставляет отчёт, два неудачных старта ведут к безопасному, замеры идут в отдельном процессе.\n"
     L"Что считать сериалом, можно указать вручную; строки субтитров листаются Shift+запятая, Shift+точка и R."},
    {L"0.5.0",
     L"Torrents play as they download: drop a .torrent or a magnet link, nothing is saved to your drive.\n"
     L"A torrent's page shows the poster, the description and its episodes; a SOCKS5 proxy where BitTorrent is cut.\n"
     L"Colorist tools: video scopes, false colour, frame guides, a colour picker, grading and before / after.\n"
     L"Settings have one Basic / All switch; keyboard and mouse share one page.\n"
     L"The end of a song or video is heard in full before the next one starts.\n"
     L"Less memory and processor time, also while paused or minimized.\n"
     L"Safer playlists, setup and uninstall.",
     L"Торренты играют, пока скачиваются: перетащите .torrent или magnet-ссылку, на диск ничего не сохраняется.\n"
     L"У торрента своя страница с постером, описанием и сериями; SOCKS5-прокси, если провайдер режет BitTorrent.\n"
     L"Инструменты колориста: видеоскопы, ложные цвета, рамки кадра, пипетка, цветокоррекция и «до / после».\n"
     L"В настройках один переключатель «Основные / Все»; клавиатура и мышь на одной странице.\n"
     L"Конец песни или видео звучит целиком, прежде чем начнётся следующее.\n"
     L"Меньше памяти и нагрузки на процессор, в том числе на паузе и в свёрнутом окне.\n"
     L"Безопаснее плейлисты, установка и удаление."},
    {L"0.4.0",
     L"Skip intro works without chapters: Moonbow finds the opening two episodes share by sound, on this computer.\n"
     L"Anime and other series numbered without a season are recognized; Series Settings… fixes a folder by hand.\n"
     L"Missing subtitles can download by themselves, with your own free OpenSubtitles key.\n"
     L"Scrobbling to Last.fm and ListenBrainz, and the song you play in your Discord profile.\n"
     L"Podcasts and audiobooks go on where you stopped.\n"
     L"DVD and Blu-ray discs with their menus; smoother motion on AMD Radeon; less power on battery.\n"
     L"VU meters read 3 dB lower by default.",
     L"«Пропустить заставку» работает и без глав: Moonbow находит общую заставку двух серий по звуку, на этом компьютере.\n"
     L"Сериалы и аниме с номерами без сезона распознаются; «Настройки сериала…» поправляют папку вручную.\n"
     L"Недостающие субтитры могут скачиваться сами, с вашим бесплатным ключом OpenSubtitles.\n"
     L"Скробблинг в Last.fm и ListenBrainz, а в профиле Discord видно, что играет.\n"
     L"Подкасты и аудиокниги продолжаются с места остановки.\n"
     L"DVD и Blu-ray с меню; плавнее движение на AMD Radeon; меньше расход на батарее.\n"
     L"VU-индикаторы по умолчанию показывают на 3 дБ меньше."},
    {L"0.3.0",
     L"Any part of the player opens in a window of its own: the cover, the seek bar, the lyrics, each audio meter.\n"
     L"Right-click in the player › Separate windows; they stay where you put them, on any screen.\n"
     L"Redrawn VU meters that grow with the window and read 3 dB lower.\n"
     L"Right-click a part of the music view or a button on the control bar to hide it.\n"
     L"A double click on the music view goes fullscreen.",
     L"Любую часть плеера можно открыть в отдельном окне: обложку, полосу перемотки, текст песни, каждый индикатор.\n"
     L"Правый щелчок в плеере › Отдельные окна; окна остаются там, где вы их поставили, на любом экране.\n"
     L"Новые VU-индикаторы растут вместе с окном и показывают на 3 дБ меньше.\n"
     L"Правый щелчок по части экрана музыки или по кнопке на панели скрывает её.\n"
     L"Двойной щелчок по экрану музыки включает полный экран."},
    {L"0.2.0",
     L"Moonbow updates itself: a new version downloads in the background and installs when you close Moonbow.\n"
     L"Settings › General › Updates shows the version, checks now and turns updates off.\n"
     L"Every update is signed and checked before it runs.",
     L"Moonbow обновляется сам: новая версия скачивается в фоне и ставится, когда вы закрываете Moonbow.\n"
     L"В Настройки › Общие › Обновления видна версия, там же можно проверить сейчас или выключить обновления.\n"
     L"Каждое обновление подписано и проверяется перед запуском."},
    {L"0.1.0",
     L"The first beta: videos and music in one fast, quiet player.\n"
     L"A library that remembers where you stopped, with playlists and bookmarks.\n"
     L"Song lyrics, subtitles and a sound visualizer.\n"
     L"Its own setup: update to any version and go back to any kept one.",
     L"Первая бета: видео и музыка в одном быстром и тихом плеере.\n"
     L"Медиатека помнит, где вы остановились, есть плейлисты и закладки.\n"
     L"Тексты песен, субтитры и визуализация звука.\n"
     L"Свой установщик: обновление на любую версию и возврат к любой сохранённой."},
};

// The lines of the versions after `from` up to and including `to`, newest first.
inline std::vector<std::wstring> NotesBetween(const std::wstring& from, const std::wstring& to, bool russian) {
    std::vector<std::wstring> lines;
    for (const ReleaseNote& n : kReleaseNotes) {
        if (CompareVersions(n.version, to) > 0 || (!from.empty() && CompareVersions(n.version, from) <= 0)) continue;
        std::wstring_view text = russian ? n.ru : n.en;
        while (!text.empty()) {
            const size_t end = text.find(L'\n');
            lines.emplace_back(text.substr(0, end));
            text.remove_prefix(end == std::wstring_view::npos ? text.size() : end + 1);
        }
    }
    return lines;
}

}  // namespace setup
