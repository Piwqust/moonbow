<p align="center"><a href="https://moonbow.angleford.co/ru/"><img src="docs/images/ru/banner.jpg" alt="Moonbow: плеер для Windows, который заменит VLC" width="100%"></a></p>

<p align="center">
  <b>Плеер для Windows, который заменит VLC.</b><br>
  Фильмы, сериалы, музыка, торренты и субтитры в одном окне. Бесплатно и с открытым кодом.<br><br>
  <a href="https://github.com/Piwqust/moonbow/releases/latest/download/Moonbow-windows-x64-setup.exe"><b>Скачать для Windows</b></a> ·
  <a href="https://moonbow.angleford.co/ru/">Сайт</a> ·
  <a href="README.md">English</a>
</p>

---

Moonbow играет через [libmpv](https://mpv.io) (движок mpv), а вокруг него свой интерфейс на C++ и Direct2D для
Windows 10 и 11. Фильм 1080p открывается за 0,42 секунды после двойного щелчка, примерно в четыре раза быстрее VLC на
том же компьютере ([замер](qa/perf/compare)).

| | |
|---|---|
| <img src="docs/images/ru/hero.jpg" alt="Фильм с субтитрами"> | <img src="docs/images/ru/series.jpg" alt="Сезон сериала"> |
| **Фильм.** Кадр, субтитры, которые не прыгают, и полоса управления, которая прячется сама. | **Сериал.** Сезоны по порядку и место, где вы остановились в каждой серии. |
| <img src="docs/images/ru/music-lyrics.jpg" alt="Музыка с текстом песни"> | <img src="docs/images/ru/palette.jpg" alt="Поиск команд по Ctrl+K"> |
| **Музыка.** Обложка и синхронный текст песни, по словам, как караоке. | **Ctrl+K.** Любая команда и настройка по названию. |
| <img src="docs/images/ru/falsecolor.jpg" alt="Ложный цвет поверх кадра"> | <img src="docs/images/ru/home-light.jpg" alt="Медиатека в светлой теме"> |
| **Колорист.** Ложный цвет, зебры, видеоскопы и цветокоррекция. | **Пять оформлений.** Тёмное, светлое, чёрный OLED, высокий контраст и сепия. |

## Что внутри

- **Воспроизведение.** Все форматы mpv, аппаратное декодирование, HDR, 4K, музыка без пауз и кроссфейд, повтор A-B
  (с сохранением в MP4 или GIF), картинка в картинке, отдельные окна, пропуск заставок и титров, цвет под ваш экран.
- **Медиатека.** Фильмы, сериалы по сезонам с «Продолжить просмотр», музыка по альбомам и исполнителям, слежение за
  папками, обложки аудио в Проводнике.
- **Торренты.** Добавьте `.torrent` или magnet-ссылку, и она играет: на диск ничего не пишется. SOCKS5-прокси для
  провайдеров, которые режут BitTorrent.
- **Субтитры.** Поиск и загрузка из OpenSubtitles, пять стилей (стандартный, тень, плашка, жёлтый, классический), двойные субтитры.
- **Музыка.** Синхронные тексты из `.lrc` и LRCLIB, караоке по словам, волна песни на полосе перемотки, Last.fm,
  каталог интернет-радио.
- **Звук.** Индикаторы громкости EBU R128, выравнивание громкости без перекодирования, усиление диалогов, VU-стрелки,
  спектр, гониометр.
- **Колорист.** Вейвформа, парад, вектороскоп, гистограмма и CIE; ложный цвет, зебры, разметка кадра, колёса, кривые
  и LUT `.cube`, до и после.
- **Управление.** Поиск команд по Ctrl+K, пульт с телефона по Wi-Fi (QR-код и PIN), глобальные клавиши медиа,
  JSON-канал для скриптов.
- **Приватность.** Ни телеметрии, ни учётной записи. Всё сетевое выключено, пока вы не включите, кроме ежедневной
  проверки обновлений, её тоже можно выключить.

## Moonbow и VLC

| Без плагинов, на 1 декабря 2026 | Moonbow | VLC 3.0.24 |
|---|---|---|
| Первый кадр фильма 1080p | **0,42 с** | 1,58 с |
| Торрент и magnet-ссылка | играет сразу | сторонний плагин |
| Сериалы по сезонам, «Продолжить» | есть | нет |
| Синхронные тексты песен | есть | нет |
| Видеоскопы и громкость EBU R128 | есть | нет |
| Любая команда по названию (Ctrl+K) | есть | нет |
| Память без открытого файла | 105 МБ | **15 МБ** |
| Платформы | только Windows | **Windows, macOS, Linux** |

Скорость: медианы из [qa/perf/compare](qa/perf/compare), замер 21 ноября 2026 на Moonbow 0.2.0. Нашли ошибку?
[Напишите в Issues](https://github.com/Piwqust/moonbow/issues).

## Установка

1. **Установщик:** [`Moonbow-windows-x64-setup.exe`](https://github.com/Piwqust/moonbow/releases/latest/download/Moonbow-windows-x64-setup.exe)
   (около 47 МБ), для текущего пользователя, без прав администратора.
2. **Портативная версия:** [`Moonbow-windows-x64.zip`](https://github.com/Piwqust/moonbow/releases/latest/download/Moonbow-windows-x64.zip):
   настройки и история лежат в `Data\` рядом с `Moonbow.exe`.
3. **Scoop:**
   ```powershell
   scoop bucket add moonbow https://github.com/Piwqust/moonbow
   scoop install moonbow
   ```

Сборки пока не подписаны платным сертификатом, поэтому SmartScreen спросит при первом запуске: «Подробнее», затем
«Выполнить в любом случае». У каждого файла релиза рядом лежит `.sha256`, обновления подписаны ключом Moonbow.

## Клавиши

| Действие | Клавиша | Действие | Клавиша |
|---|---|---|---|
| Все команды | `Ctrl+K` | Пауза / продолжить | `Пробел` |
| Полный экран | `F` | Перемотка на 10 с | `←` `→` |
| Картинка в картинке | `Ctrl+Shift+P` | Снимок кадра | `Ctrl+Shift+S` |
| Следующие субтитры | `V` | Индикаторы звука | `Ctrl+Shift+M` |
| Видеоскопы | `Ctrl+Shift+W` | Цветокоррекция | `Ctrl+Shift+A` |

Все 82 команды и их клавиши есть в плеере по `F1`.

## Сборка из исходников

Windows 10 или 11 x64 и Visual Studio 2022 с нагрузкой «Разработка классических приложений на C++»:

```powershell
powershell -ExecutionPolicy Bypass -File tools\fetch-libmpv.ps1 -Tag 20261017
powershell -ExecutionPolicy Bypass -File tools\fetch-libtorrent.ps1
cmd /c build.bat
cmd /c tests\build-tests.bat
```

Устройство кода: [ARCHITECTURE.md](ARCHITECTURE.md). Внешний вид: [design/DESIGN.md](design/DESIGN.md), скины:
[design/SKINS.md](design/SKINS.md). Сайт лежит в [site/](site/README.md).

## Сообщить о проблеме

Откройте [issue](https://github.com/Piwqust/moonbow/issues/new/choose), можно по-русски
([CONTRIBUTING.md](CONTRIBUTING.md)). Журналы и отчёты о сбоях хранятся у вас в `%APPDATA%\Moonbow\logs\` и сами никуда
не отправляются: **Настройки → Общие → Диагностика → Журналы и отчёты о сбоях** открывает их.

<p align="center">GNU General Public License v3.0 · <a href="LICENSE">LICENSE</a> · <a href="THIRD_PARTY_NOTICES.md">Сторонние компоненты</a></p>
