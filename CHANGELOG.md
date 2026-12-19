# Changelog

What changes for the person using Moonbow, newest first. The release notes on GitHub are taken from here.
The day-by-day development journal (in Russian) is in [`changelog/`](changelog/README.md).

## Unreleased

### Stickers, Lottie and SVG
- **Animated Telegram stickers (`.tgs`), Lottie (`.json`, `.lottie`) and animated SVG** open like any video. They repeat, and
  everything works on them: seeking with a preview, speed, frame by frame, A-B, Save as GIF or MP4.
- **Drawn for your screen**, with a checkerboard where the animation is see-through. The folder's other animations line up in the
  queue.
- **Any `.json` can be dropped on Moonbow**: it plays only those that are a Lottie. Nothing in a file is fetched from the network.
- SVG, and Lottie with text or effects, need the WebView2 that comes with Windows 11 and with Edge.

### Several files in a grid
- **`G` or the right click shows the queue as a grid:** up to 16 videos and animations play side by side, each repeating.
  "Open files in a grid…" in the Moonbow menu picks them at once.
- **A click gives a picture the sound and the controls.** Pause, speed and seeking go to all of them, so takes can be compared
  frame by frame. A double click keeps only that picture, `Esc` or `G` leaves the grid.

### Smoother
- **Zooming with Ctrl and the wheel glides** to where you point instead of jumping, and is drawn with every refresh of the
  screen; so are dragging a zoomed picture and looking around in a 360° video.
- **High quality no longer stops the video** for up to a second at every new zoom or window size.

### The control bar as a small card
- **Card, as on a Mac** in Settings → Interface → Control bar style, or the right click on the bar: a small panel over the
  picture instead of the bar under it, for films and for music. The film gets the whole window.
- **Drag it anywhere** by its empty space. It sticks to the middle and to the edges (not while Alt is held), a pulled edge
  makes it wider and brings more buttons, a double click puts it back, and it can be locked. The place is remembered and
  fits every window and fullscreen.
- **Three shapes:** two rows as in QuickTime, one row, or the timeline alone. **Three backgrounds:** the picture blurred
  behind it, see-through, or solid, with a slider for how dense it is.

## 0.8.0 (2026-12-19)

What VLC and Media Player Classic could do and Moonbow could not, one row, key or gesture each. And a first start that
asks how much of all this you want.

### As much Moonbow as you need
- **The first start asks one question:** only the player, the player with a library, or everything. "Choose part by part"
  has a switch for films, music, playlists, the TV, radio and podcasts, torrents, the audio meters and the colorist's
  tools, and a window beside them shows what you get.
- **Only the player** has no sidebar and no library: drop a file or open one, and the last unfinished films wait under the
  buttons.
- **A part you leave out is gone** from the sidebar, the menus, the command search and Settings, and does nothing in the
  background. What it stored stays.
- **Change your mind at any time:** Settings → General → What's in Moonbow, or the right click on a section. After an
  update everything stays as it was.

### On your TV
- **Play on TV** (the gear in the player, or the right click): DLNA TVs and speakers and Chromecast in your network.
  Moonbow stays the remote control: pause, seeking, the volume, the queue and the keys work as always, and one button
  brings the film back to the PC at the same place.
- **What the TV can't play is converted on the way**, on the graphics card when it can: other formats, HDR for a screen
  without it, the sound track you chose. Subtitles go along as a part of the picture.

### Podcasts
- **Follow shows** in Network → Podcasts: the covers, what is new on top, and every episode goes on from where you
  stopped. Paste the address of a feed, or find a show by name in Apple's directory (off until you turn it on).

### Tags
- **Edit tags…** in the menu of a song, or of many at once: title, artist, album, year, genre, number and the cover, in
  MP3, FLAC, M4A, MP4, Ogg and Opus. The sound is never touched, and a file is replaced only when the new one is whole.

### Picture
- **Ctrl and the wheel zoom to the pointer**, and a zoomed picture moves when you drag it.
- **Fill the window, Stretch and 360° video** in Video → Zoom. In a 360° video you drag the picture to look around, and
  Ctrl with the wheel narrows the view. It needs the default video output (gpu-next).
- **Reduce noise** in Video → Picture.
- **Copy the frame** to the clipboard: `Ctrl+C`.
- **Match the screen to the video in fullscreen** (Settings → Video, off): the screen switches to a refresh rate the film
  fits evenly and goes back when you leave fullscreen.

### Saving
- **Save as MP4, MP3 or GIF…** (`Ctrl+S`, the app menu) saves the whole file or its A-B part, also as FLAC or an exact
  copy. It shows the percent and can be stopped, and it never writes over the file it reads.

### Playback
- **After this file:** go on, stop, close the player, put the PC to sleep or turn it off. The PC waits 30 seconds, and you
  can cancel. It takes the place of "Stop after this item".
- **Go to time** (`Ctrl+G`): type `1:23:45`, `+90s` or `45%`, or pick a chapter. **Show the time** (`T`) also says when the
  film ends.
- **Pause a video while Moonbow is minimized** (Settings → Playback, off), and **Pause and hide Moonbow** (`Shift+Esc`).
- **Move the file to the Recycle Bin** (`Shift+Del`) asks first, then the queue goes on.
- **Open a camera** in the Add menu: webcams, capture cards and virtual cameras.

### Sound and subtitles
- **Key** in the Audio panel moves the sound up or down by semitones at the same speed.
- **The next or the previous line is heard now** (`Alt+PgDn`, `Alt+PgUp`) lines the subtitles up in one press.
  `Alt+↑` and `Alt+↓` move them up and down.

### Keys and command line
- **The key layouts of VLC and Media Player Classic** beside YouTube's (Settings → Controls).
- **`--start=1:30`, `--fullscreen`, `--play-and-exit` and `--enqueue`** on the command line; VLC's `--start-time` works too.
- **Fixed: "Add to the Moonbow queue" in Explorer** opened the file in place of the one playing.
- **Fixed: Continue Watching** could be up to five seconds behind when another file was opened over a film, or miss a
  film that had just been opened.

## 0.7.0 (2026-12-17)

### Seeking
- **The picture follows the pointer while you drag the seek bar.** Move slowly and you see the frame under the pointer;
  sweep across a film and the pictures keep coming; stop, and the exact frame is there. Until now a drag jumped from
  keyframe to keyframe, up to 10 seconds away from the pointer, with snippets of sound in between, and a quick sweep
  often showed nothing new until you stopped. Now it is silent until you let go, and Esc still takes you back to where
  you were.
- **A click reaches its exact frame more than twice as fast:** 54 ms instead of 130 in a 1080p film, 133 instead of 310
  in 4K (Core i9-14900K, RTX 4080). Moonbow used to look for it twice, when the button went down and when it came up.
- **Dragging to the very end no longer opens the next file** before you let go.
- **The small preview over the bar is steadier.** It no longer falls back to an older frame with every pixel, has no
  empty box during a fast move, and finds the exact frame about twice as fast in 1080p. It steps aside while you drag,
  since the video itself shows the place.
- **Shift-click on the seek bar** does the opposite of **Seek precisely** once: with the setting on it takes the nearest
  keyframe, with it off the exact frame.

### Opening
- **The first video you open from the library starts sooner:** about 100 ms after the click instead of 170. The video
  output is made ready while you choose, which takes about 9 MB of memory. On the Music page, while saving power or with
  an `mpv.conf` of your own it is made on opening, as before.
- **A file starts at once, however big its folder is.** Moonbow used to read and sort the whole folder first; now the
  file plays and the queue fills in around it.
- **Playlists with tens of thousands of entries open without a stall.** With 50,000 entries the window answers after
  2 ms instead of 30.
- **The library scan waits for the first picture** (a second at most) when you start Moonbow by opening a video, and the
  picture of a local video comes without a fade.

### Color
- **The color report lists your own picture settings.** Hue, saturation, contrast, brightness and gamma that are not at
  zero, and the colorist's grade or input LUT while they run, show in the report under "Your picture settings" and in
  its last line. A hue left at +4 (7 degrees) turns every green yellow, and nothing used to say so.

## 0.6.0 (2026-12-10)

### Steadier playback
- **Measuring loudness and finding intros and credits run in a helper process.** The sound of a song is decoded by a
  second Moonbow process at the lowest priority, so a damaged file can no longer crash or freeze the player, scanning no
  longer takes a core from it, and the gigabytes of temporary files the scan used to write to `%TEMP%` are gone (200
  songs: 9.1 GB before, almost nothing now; the player's own processor time for them fell from 164 s to 0.6 s). The
  values are the same as before to 0.001 LU. A song that kills the helper twice is kept as "cannot be measured"; one
  that only takes too long (a busy PC, the helper being at the lowest priority) is not marked at all and is tried again
  at the next scan you start or in the next session. If the helper cannot start (security software), the player does
  the work itself as before and tries a helper again ten minutes later. Settings → Performance → **Decode in a
  separate process** turns it off.
- **Moonbow notices a frozen window.** When the window stops answering for a few seconds, a report with a dump of every
  thread is written next to the crash reports (`Data\logs`), once for each freeze. If you had to end Moonbow while it
  was frozen, the next start says so and points to the report.
- **A safe start after two failed starts.** When Moonbow twice in a row does not get as far as showing its window, the
  third start puts the settings file aside (as `settings.before-safe-<time>.json`; the last three are kept), opens with
  the defaults and tells you. The library, history and window layout are not touched. `--safe` asks for the same by hand.
- **Pause when the sound device is disconnected** (Settings → All settings → Playback, on). Unplug the headphones or lose
  a Bluetooth headset and Moonbow pauses and stays paused, instead of playing on, loud, from the speakers. It follows the
  device the sound really goes to, also one chosen in the player's audio panel. Screens and digital outputs, which go
  away when a screen sleeps, don't count.
- **After the PC wakes up,** Moonbow redraws its windows at once, and if playback sits still it opens the sound output
  again and, if that is not enough, seeks to where it was.
- **An internet radio comes back by itself** when its stream is cut: a short notice, then a new connection (up to five
  tries, waiting 1, 2, 4, 8 and 16 seconds, and again after a try that fails because the server is still down); after
  that the stream counts as ended. This is for stations started from Network → Radio (My stations and Find stations);
  any other address that ends is left alone, so a film streamed without a length never starts over.
- **Previous, next and replay of a subtitle line:** `Shift+,`, `Shift+.` and `R`. With no subtitle track on, a notice
  says so.
- **Tell Moonbow by hand what is a series.** Right-click a video, a folder or a show card: **This Is a Series…**, **This
  Is Not a Series** or **Back to Automatic**. A file's choice beats its folder's, which beats the file name; shows,
  Continue Watching and the next-episode order follow it at once and keep it between runs.

### Skipping, clips and a small window
- **Skip credits finds the credits by sound.** Like the intro, an episode without chapters is compared with its
  neighbour on this computer: the music they share at the end is the credits. **Skip credits** jumps over them, or goes
  on to the next episode when they run to the end, and the next-episode card comes up as they start. The setting is now
  **Settings → Playback → Find intros and credits by sound**.
- **Skip intros and credits by itself** (Settings → Playback, off by default). The jump the button makes happens as
  soon as an intro or the credits start, once in each episode; going back to watch an intro again is left alone.
- **Save the A-B loop as an MP4 or a GIF**, not only as a copy of the packets. The file type in the save dialog picks
  it: MP4 (H.264 and AAC, at most 1080 high), an animated GIF (480 wide, 15 frames a second, up to 60 seconds) or the
  original packets in Matroska as before. An HDR picture is tone-mapped to SDR first, and the colors match the video.
- **Start videos in a small window** (Settings → Video): each video that starts plays in the small window above the
  others (picture in picture). Starting in fullscreen, when it is on, comes first.

### Radio, loudness and other apps' sound
- **Measure the loudness of your whole music library.** Settings → Audio → **Measure loudness of the music library**
  (or **Measure Loudness** in the ⋯ menu of the Music page) reads each song once, in the background, and keeps the
  result beside the song's size and date, without touching your files. Only new or changed songs are read again. It
  waits while a video plays and stops at once when you press Stop. With **Apply scanned EBU R128 loudness** on, every
  measured song now plays at your target level, not only the ones you scanned by hand. **Measure new songs
  automatically** (All settings, off) keeps up with new music after each library scan, and **Loudness for: Album**
  keeps the volume steps between the songs of an album by giving them one gain.
- **Find internet radio stations.** Network → Radio → **Find stations** lists the most voted stations of the
  radio-browser.info directory and searches it by name, country and genre. **Play** starts a station, **Save** adds it
  to My stations. It is off until you turn it on (Settings → Privacy → Find internet radio stations, or the button on
  the page); nothing is asked before the page opens, and no station logos are loaded.
- **Pause when another app plays sound** (Settings → All settings → Playback, off by default). A call, a video in a
  browser or any other sound from another program pauses Moonbow after a second, and it plays on again two seconds
  after the sound stops. Whatever you do yourself (play, pause, seek, open, stop) wins: Moonbow never fights it and
  never resumes what you paused.

### Color that follows your screen
- **The picture's colors now fit the screen it is on.** Moonbow reads what Windows knows about the monitor (the colors it
  can show, whether Windows manages its color, whether HDR is on, the bit depth of the link) when it starts, when you
  move the window to another monitor, and when Windows changes the display. On a wide-gamut monitor that Windows leaves
  alone, sRGB video no longer looks over-saturated: it is converted with a profile built from the screen's own data.
  Where Windows already corrects color itself (automatic color management) or HDR is on, Moonbow adds nothing, so the
  color is never fixed twice.
- **One setting, in plain words:** Settings → Video → **Color on this screen**: Auto, Standard sRGB, or By the screen
  profile. The screen's gamma, your own profile file and the profile intent are under All settings.
- **Color report** (`Ctrl+Shift+H`, or right-click → Quick toggles). It says in plain words what the file is (codec,
  color standard, range, depth, HDR data, and whether the video states its standard or Moonbow assumes it), what the
  screen is, and what Moonbow does about it.
- Standard-definition video (NTSC, PAL) is brought to the BT.709 colors a screen expects instead of being left as it
  is, and in BT.709, NTSC and PAL pictures the colors that fit stay exactly where they are.

## 0.5.0 (2026-12-04)

### Security
- A downloaded playlist (`.m3u`) now opens only streams, torrents and files. Before, a line in one could make
  Moonbow write a file on your computer; other lines could have opened a camera or sent your Windows sign-in to a
  server. Moonbow says how many lines it skipped. A network folder opens only from a playlist on the same server.
- The setup no longer loads system libraries from the folder it runs in, and the player no longer takes the ones it
  uses from its own folder: a file left in Downloads could have run with them.
- Uninstalling removes only Moonbow's own files; before, it deleted every `.dll` in its folder. A folder that holds
  other files, a drive root too, now gets a Moonbow folder inside.

### Fixes
- **The end of a song or video is heard in full.** When Moonbow went on by itself (the next file in the folder, the
  next episode), the last fifth of a second of a song and the last tens of milliseconds of a video were cut off: it
  moved on while the sound device was still playing them. It now waits until they have played. A move to a song or
  video whose sound has another sample rate no longer cuts the last ~40 ms either. **Stop after this item** stops
  after the very last sound instead of a quarter second before it, also with **Repeat** set to the current file
  (before, the file kept repeating); Play then goes on with the next item.
- **Album covers.** `cover.jpg` or `folder.jpg` next to your songs shows again, and covers inside MP3, FLAC, M4A and
  other songs show in Explorer and in Moonbow without other codec packs. Explorer draws WMA covers itself again.
- A song with unusual digits in its year or genre tag no longer closes Moonbow while it scans your library.
- Clicking the button of a notification (**Show**) could crash Moonbow.
- With **Scan library folders on startup** off, the library looked empty after a restart. It now shows at once from
  the last scan, also while a large library is being read again, and a network folder that drops out during a scan
  keeps its files. Files with paths longer than 260 characters are listed and play.
- Closing Moonbow in picture-in-picture no longer leaves its window small next time.
- **Open folder** finds `.m4b`, `.mka`, `.ape`, `.wv`, `.aiff` and every other type the library knows, and a drive or a
  large network folder no longer freezes the window.
- **Repeat all** no longer repeats one torrent episode, and a file that can't be opened keeps its resume point instead
  of counting as watched.
- After a gapless move, history, scrobbles and the notification name the new song. **Stop after this item** also
  works when a file ends before its stated length.
- **Space** pauses again after a mouse click on a button or a track (Space and Enter press a control only when you
  reached it with the keyboard). Resizing the window keeps open dialogs and what you typed in them.
- Subtitles or lyrics picked while the next file started stay with the file you picked them for.
- Passwords in stream addresses and the proxy password no longer go into `moonbow.log` or `mpv.log`.
- A torrent proxy typed wrong (without a port) keeps torrents offline and says so, instead of connecting directly with
  your own address.
- With several windows open, closing one no longer installs an update that closes the others.
- Torrents keep to their memory limit after seeking, and releases with many audio dubs stall less.
- A damaged or locked data file is no longer replaced by an empty one.
- Also fixed: crafted lyrics or tags could freeze the player; AMD frame doubling could switch off; **Snapshot saved**
  showed even when nothing was saved; a rejected scrobble blocked the later ones; and smaller faults in scrolling,
  video scopes, the subtitle search and screen readers.

### Speed and memory
- With the audio panel open or word-by-word lyrics, Moonbow redrew at the screen's full rate (240 times a second on a
  fast screen), also while paused. Paused it now draws nothing; the lyric fill draws about 60 times a second.
- The music screen's visualizer and blurred cover take less processor time, and hidden controls no longer redraw over
  fullscreen video.
- At rest Moonbow takes about 15 MB less memory (about 24 MB in Task Manager instead of 36), and the picture cache
  shrinks while you watch.
- History is written when you pause, switch files or close, and otherwise every 30 seconds, not every 3.
- A window left minimized stops decoding video after a few seconds; the sound plays on.
- Torrent streams no longer keep a second copy in memory, and the intro search waits until an episode plays smoothly.

### Torrent streaming
- **Add a torrent and it plays.** Drop a `.torrent` file or a magnet link on the window, press
  <kbd>Ctrl</kbd>+<kbd>V</kbd> on a library page, use **Add torrent** in the sidebar or the menu, or open one like any
  file. Nothing of its content is saved to your drive: what plays is held in memory and goes when you stop watching.
- A **Torrents** section lists what you added. A torrent with one video plays on a click; a season opens its list of
  episodes, and any of them plays with the rest queued. **Continue Watching** and **History** resume where you stopped.
- Subtitle files inside the torrent are loaded like files next to a video; separate audio tracks join the audio menu.
- While it looks for peers or buffers, the player says so, with the number of peers and the speed.
- **Settings → Network → Torrent streaming:** how much memory it uses (512 MB by default) and how fast it uploads
  while you watch (2 MB/s by default). Like every torrent client, it shows your IP address to the other peers.
- **A torrent's page** shows the poster, the year, the rating and the description, and its episodes as cards with
  their stills and names, with **Continue: S04E02 · …** at the top. Series come from TVmaze without any key (in
  English), films from TMDB with your key; both follow **Settings → Privacy → Fetch posters and descriptions**, and the
  page has a button that turns it on.
- A season you add opens its page to pick an episode; a single video still plays at once.
- **Proxy for torrents (SOCKS5)** in **Settings → Network**: where the provider cuts BitTorrent, peers connect but
  never send anything, and the player now says so and points there. The router forwards a port while a torrent plays
  (UPnP, NAT-PMP), so more peers can reach you.
- While a torrent buffers, the player says how fast it downloads and, when that is slower than the video, how fast it
  would need to be. After a stop it waits for 5 seconds of video instead of 1, so a slow torrent pauses now and then
  instead of every couple of seconds.

### Colorist tools
- **Settings → Colorist** turns on tools for checking a picture the way a grading suite does. They are off until you
  turn them on; then a **Colorist** submenu appears in the video's right-click menu, and the keys below work.
- **Video scopes** (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>W</kbd>), a window of their own for a second screen: the
  waveform (luma or R, G, B over each other), the parade (R, G, B or Y, Cb, Cr), the vectorscope with the 75 % or
  100 % colour bar targets, the skin tone line and 2× or 4× zoom, the histogram (luma, RGB, or R, G, B apart; linear
  or logarithmic) and the frame's numbers: lowest, average and highest luma, how much clips at either end, the
  average colour. Scales in percent or in 8-bit or 10-bit video levels; BT.709, BT.601 or BT.2020, or the video's
  own. Each scope also opens alone in a window (right-click it).
- **Scopes in full detail**, as a grading suite draws them: each scope is computed at the window's own pixels and
  drawn pixel for pixel (no stretched, blurry picture), every sample placed at its exact level, the traces glowing by
  density like a phosphor screen. A paused frame is read at 16 bits a channel and in every pixel; during playback the
  scopes read 8 bits and about a million pixels, each 8-bit value spread over its own interval so a tall scope shows
  no comb. The work is spread over the processor's cores.
- The scale defaults to **10-bit (0–1023)** with major lines every 128 and minor every 64; the histogram has 1024
  levels. The waveform can also show luma **in the pixels' own colours**.
- A new **CIE 1931 chromaticity** scope: the frame's colours on the xy diagram, with the Rec.709, P3 and Rec.2020
  triangles, the spectral locus with its wavelengths and D65. Turn it on from the scopes' right-click menu → Show.
- The vectorscope has ticks every 2° on its rim, the targets at both 75 % and 100 %, and a glow that makes each colour
  bar a visible spot.
- The scopes measure the picture with the settings of **Video → Picture** applied, in the video's own colour space.
  A paused frame is read once; during playback they update up to 30 times a second, and less often when reading a
  frame would cost the video a dropped frame (4K at 60 fps).
- **Views over the picture**, on the GPU: **False colour** (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>E</kbd>) with
  exposure bands as on cinema cameras or a colour per 10 %, **Zebras** (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>Z</kbd>)
  with a second zebra for skin, **Clipping** (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>C</kbd>) in each channel's
  colour, **Luma only** and the red, green or blue channel alone. A label in the corner says which view is on and how
  to read it; <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>X</kbd> shows the plain picture. A view is gone at the next start.
- **Frame guides** (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>G</kbd>): action and title safe areas, thirds, the centre,
  and frame lines of 2.39:1, 1.85:1, 4:3, 9:16 and others with the rest shaded.
- **Colour picker** (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>K</kbd>): R, G, B, luma, hue and saturation of the pixel
  under the pointer (or the average of 3 × 3 or 9 × 9), marked on every scope; a click copies the values.
- **Color grading** (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>A</kbd>), a window laid out like a grading suite's colour
  page: four colour wheels (lift, gamma, gain, offset), each with its master under it and its Y, R, G, B values;
  contrast with its pivot, saturation, hue, temperature and tint as fields you drag sideways (Shift for finer, a double
  click resets); custom curves for luma and for each of R, G, B. Everything runs on the GPU as you drag, and the scopes
  follow.
- An input **LUT** (.cube, e.g. camera log to Rec.709) before the grade, and the grade **saved as a 33-point .cube
  LUT** for an editor, a camera monitor or another player.
- **Before / after** (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>D</kbd>): the picture as it was on the left of a line you
  drag across the video. <kbd>Shift</kbd>+<kbd>D</kbd> turns the grade off and on. The grade applies to every video
  until you reset it; a small note over the video says it is on while the controls show.
- **White balance** in the grading window: press it, then click something in the video that should be grey or white.
  The gain wheel takes the tint away and the spot keeps its brightness, whatever the rest of the grade does.
- **Undo and redo** in the grade (<kbd>Ctrl</kbd>+<kbd>Z</kbd>, <kbd>Ctrl</kbd>+<kbd>Y</kbd>, also in the window's
  right-click menu): one step for each drag, reset, LUT or white balance.
- The video scopes take about half the processor time they did during playback.

### A simpler interface
- **Settings** have one switch for how much they show: **Basic / All** in the header. The "Show all settings" link
  at the end of each page and the "Advanced options" block under it are gone: **All** shows every setting of a page
  in its section.
- In **Basic**, each setting explains itself in the line under its name; the (i) beside it said the same again and
  is gone there.
- **Gestures** joined **Controls**: keyboard and mouse on one page. In **Basic** it shows the shortcuts, the double
  click and the scroll wheel instead of a page with one button.
- The **Moonbow menu** in the library no longer lists the greyed-out **Add subtitles** and **Media information**;
  they appear while a file is open.
- **Series Settings…** in a video's menu shows only where it can matter: on an episode, in a folder already set,
  or in a folder of several videos. A film in your films folder no longer offers it.
- A song without subtitles no longer shows the **Subtitles** button on the control bar, as it already didn't show
  **Video**.

## 0.4.0 (2026-11-24)

### Skip intro without chapters
- **Skip intro** now works for episodes that have no chapters. Moonbow compares the first minutes of an episode with
  the next one's in the background, on this computer, and finds the opening song they share. The button appears over
  it; the next time either episode plays, it is there from the start. Nothing is sent anywhere.
  **Settings → Playback → Find intros by sound** turns it off.

### Series
- Series numbered without a season are recognized: anime releases such as `[Group] Show - 05 (1080p)` and
  `Show - 12v2 [BD]`, a `Show - 05` file in the show's own folder, `Show.E05` and `Show Ep 05`. They group under
  their show as season 1. `Apollo - 13 (1995)` stays a film.
- **Next episode** and the series' audio and subtitle languages also work for these, and for numbered files in
  season folders (`Season 2\03 Title.mkv`). TMDB looks their posters up as episodes.
- **Series Settings…** in a library video's menu says what its folder is when the names don't: a series with its
  name and season (the episode numbers come from the names), or not a series at all. **Read From Names** forgets it.

### Subtitles
- **Settings → Subtitles → Download missing subtitles**: when a video has no subtitles in your language, Moonbow
  finds them on OpenSubtitles, saves them next to the video and turns them on. "Only ones made for this file" takes
  subtitles timed for exactly this release; "Also the best match by name" takes the most downloaded ones otherwise.
  It uses your OpenSubtitles key and turns subtitle search on.
- The subtitle search window says what is sent to OpenSubtitles and where your free API key comes from, with a
  button to Settings; once the key is there, **Turn On and Search** starts the search in place.
- When the day's downloads are used up, Moonbow says when they reset and that a free OpenSubtitles account gives
  more.

### Music
- **Scrobbling** to Last.fm and ListenBrainz under your account (**Settings → Privacy → Online services**, off by
  default). A song counts after half its length or 4 minutes; the one you start shows as playing. Songs heard
  offline are sent later, up to 14 days. Last.fm needs your own free API account (its API key and shared secret, from
  last.fm/api/account/create) and your password once: Moonbow keeps the session Last.fm gives, not the password.
  ListenBrainz needs your user token.
- **Show what plays in Discord**: your Discord profile shows the song, or the video too, with its time, while the
  Discord app runs on this computer. It needs an application of your own at discord.com/developers (its Application
  ID goes into Settings). Off by default; a pause and a seek update it, quitting clears it.
- Podcasts, audiobooks and long mixes go on where you stopped, a few seconds back (**Settings → Playback → Continue
  long audio**: longer than 20 minutes by default; audiobooks in `.m4b` always). Songs still start from the
  beginning.

### Video
- **DVD and Blu-ray**: open an `.iso` image or a disc folder (one with `VIDEO_TS` or `BDMV`; also by dropping it on
  the window) and Moonbow plays the disc. Its menus answer the arrow keys, <kbd>Enter</kbd>, <kbd>Backspace</kbd>
  (back) and clicks.
- On AMD Radeon graphics, **Settings → Video → Double the frame rate on AMD Radeon** (AMD Fluid Motion Video): the
  card computes a frame between each two, so motion looks smoother.
- Laptops on battery draw the picture with the **Fast** preset while Windows energy saver is on: the graphics card
  works less and Moonbow takes about 75 MB less memory with 1080p video, 115 MB less with 4K. **Settings → Video →
  On battery** makes it always on battery, or never. An upscaling method you picked stays.
- **HDR output** no longer lists "HDR10+" and "Dolby Vision": they only ever sent HDR10. Such videos still reach an
  HDR display as HDR10, with their brightness data used for tone mapping. A saved choice of either becomes HDR10.

### Languages
- Moonbow can show other languages from translation files: put `<code>.json` into `%APPDATA%\Moonbow\i18n\` and
  pick the language in **Settings → General**. `i18n/en.json` in the repository holds every English string of the
  interface as the source for translators (Weblate and Crowdin read the format); see `i18n/README.md`.

### Install
- The zip is truly portable now: its settings, library and history stay in a `Data` folder next to `Moonbow.exe`
  (the `portable.txt` beside it does this; delete it to use `%APPDATA%\Moonbow`).
- Moonbow can be installed with Scoop: `scoop bucket add moonbow https://github.com/Piwqust/moonbow`, then
  `scoop install moonbow`.

### Music view
- The VU meters read 3 dB lower by default ("0 VU = −1 dBFS"): a loud modern song now tops out around 0 VU and only
  the very loudest go a little into the red. Before, such songs sat in the red and often held the needles at +3.
  A calibration you picked yourself stays as it is.

## 0.3.0 (2026-11-21)

### Separate windows
- Any part of the player opens in a window of its own: the controls, the seek bar, the cover, what plays, the song
  lyrics, the queue, the visualization, the audio meters together or each meter alone (VU meters, a single VU meter,
  loudness, levels, stereo, spectrum). Right-click in the player or open the Moonbow menu → **Separate windows**, or
  find it with <kbd>Ctrl</kbd>+<kbd>K</kbd>. The main window keeps its own copy.
- The windows stay on screen when the main window is minimized, have no taskbar buttons, and come back where they were
  at the next start, also on a second monitor (or on the nearest one when that monitor is gone).
- Drag a window by any part that is not a control; double-click it for fullscreen (<kbd>Esc</kbd> leaves). Its
  right-click menu keeps it above other windows or hides its title bar. The cover window stays square.
- All views share one capture of Moonbow's sound: more windows don't measure the sound again, and resetting peaks or
  loudness resets every window.

### Music view
- The VU meters grow when the window gets wider, not only when it gets taller, and keep growing on large screens
  (no size cap). The title moves right under them, so a squarish window leaves no empty gap.
- Everything in a VU meter follows its size: the numbers, ticks, needle and reading grow smoothly from a small wing
  beside the cover to a 4K screen, and the in-between numbers drop away when a meter is too small for them.
- On a tall music view the title, artist and one-line lyrics grow up to 1.5 times.
- The VU meters are redrawn: the level ends exactly on the needle, the needle is a tapered pointer that reaches the
  ticks, the 0 VU edge of the loud zone is clean, the numbers sit at an even distance from their ticks, and the channel
  and the reading are on the hub's line under the ends of the scale.
- A double click on the music view toggles fullscreen, as on a video (**Settings → Controls → Mouse**); moving the
  mouse there in fullscreen brings the controls back.
- The VU meters read 3 dB lower by default, so loud modern releases stay around 0 VU instead of holding the needles
  at +3.
- **VU meter calibration** now counts dBFS as studio meters do (a test tone's peak): at "−18 dBFS (EBU)" a −18 dBFS
  tone reads 0 VU; before, every setting read it 3 dB low. The default is now "−4 dBFS (loud modern masters)", which
  keeps music where the needles were; the old −10 setting is now −7.
- Past +3 the reading says ">+3 VU" instead of a made-up number, and the held peak stays on the scale instead of
  hanging past its end.
- Right-click a part of the music view to hide it: the title and artist, the Lyrics and Queue buttons, the lyrics, the
  "LRCLIB · Save .lrc" line, the blurred background. On the cover or the visualization the menu changes the
  visualization and where it goes. Whatever is hidden comes back from the player menu → **Bring back hidden** (it
  shows only when something is hidden). Hide the title or the buttons and the cover or meters grow into the room.
- Right-clicking the lyrics opens their own menu again (style, timing, lyrics only); it had stopped opening.
- Right-click a button on the control bar to remove it, or the bar itself to **Add a button**, change the bar's style,
  restore the default buttons or open **Customize player**. A right click on the seek bar no longer seeks: it turns the
  song's wave on and off.
- The **Queue** button under the song title opens the queue at the right edge, next to the cover and the lyrics. It
  used to open over the cover or the meters and the title.

### Look
- Covers and frames have a faint 1 px edge, so a dark cover no longer melts into the dark background (in the library,
  the queue, the music view, the mini player and the dialogs).
- The highlighted row of a menu follows the menu's rounded corners.
- Chapter marks on the seek bar show on both parts of it: a dark notch in the played part, a grey tick ahead.

### Small things
- Hiding a part of the music view or removing a button from the control bar says so and offers **Bring back** for
  8 seconds. The "Hide…" row is now at the end of the right-click menu, not the first row under the pointer.
- A link to a settings page ("Buffering settings…", "Lyrics settings…", "All audio settings", "Open Settings" in
  the subtitle search) opens that page with every setting on it, scrolled to the right part, also while Settings
  shows **Basic** only. It used to open "General" or a page without those settings.
- In a narrow window the mini player is a strip along the bottom of the library instead of a card over the right
  half of the list.
- Beside the music the queue takes the whole right side, not a box at the bottom of an empty column.
- The folder of what plays, in the title bar, is reachable with <kbd>Tab</kbd>.
- A show's page counts "серии", not "выпуски" (Russian). **Customize player** names its keyboard keys.
- Shuffle and "Stop after this item" line up with the other rows of the Playback panel.
- On NVIDIA graphics Moonbow runs about 50 fewer threads: 35 instead of 87 with no file open, 99 instead of 151
  while a video plays.

### Fixed
- After a file failed to open, opening the next one from Explorer left the keyboard on the hidden "Back to library"
  button: <kbd>Space</kbd> left the player instead of pausing.
- Under an open right-click menu the tooltip or the seek preview of what was under the pointer stayed on screen.
- The queue in a window of its own had an "Unpin the queue" button that acted on the main window.
- In the smallest window the Lyrics and Queue buttons of the music view slid half under the control bar.
- The search field showed on the Home page of an empty library.
- With **Seek precisely** turned off the arrow keys jump to the nearest keyframe, which takes about half the time.
  They kept seeking to the exact frame, so the setting did nothing.

## 0.2.0 (2026-11-20)

### Updates
- Moonbow updates itself. Once a day it checks GitHub for a new version, downloads it in the background and installs
  it when you close Moonbow; **Restart now** in the notification installs it at once and opens Moonbow again.
- **Settings → General → Updates** shows the version and what the updater knows, with **Check now**; both the daily
  check and installing on close can be turned off. **About Moonbow** shows the same line.
- Every update is signed: Moonbow installs a setup only when the signature of the update feed checks out and the
  downloaded file matches it byte for byte.
- A version you went back from (**About Moonbow → Versions on this computer**) is not installed again by itself.
- The portable copy only says that a new version is out and opens its page.

## 0.1.0 beta (2026-11-20)

The first public beta: videos and music in one fast, quiet player for Windows 10 and 11.

### Player
- A double-clicked video plays about a third of a second after the click: the window and the player are drawn
  before the video engine is ready, and the picture fades in from black in 200 ms instead of flashing.
- Seek bar with frame previews and chapters, exact clicks and a hand pointer; A-B loop; queue with gapless
  playback; bookmarks; audio, video and subtitle tracks, external files.
- Short panels at their own buttons for speed, picture quality, equalizer, delays and subtitle style.
- <kbd>Ctrl</kbd>+<kbd>K</kbd> runs any command by name; the right-click menu is short, with a quick row on top.
- "Next episode" over the credits, skip intro and credits by chapters.
- Mouse gestures on the video, each of which can be turned off; dragging the video moves the window.
- Fullscreen with auto-hide, picture in picture, mini player, statistics over the video.

### Video and sound
- Crop, sharpening and deinterlacing on the GPU without copying frames to memory; quality presets and scalers;
  NVIDIA RTX and Intel AI upscaling, RTX Video HDR, debanding, HDR tone mapping, motion smoothing, own shaders.
- Passthrough to a receiver, WASAPI exclusive mode, Replay Gain and loudness normalization, volume up to 200 %.
- Audio meters in their own window: VU meters, EBU R128 loudness, stereo (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>M</kbd>).

### Subtitles and music
- Subtitles in the player's own font with ready styles, chosen on a real frame; a soft shadow by default; second
  subtitles on top; OpenSubtitles search with your own key.
- Music screen with cover, visualizers and synced lyrics (`.lrc`, tags, or LRCLIB if you allow it); the song's
  waveform on the seek bar (can be turned off); crossfade between songs.

### Library
- Home with Continue Watching and the time left, next episode, recent and frequent folders; series grouped by
  season; music by song, album, artist and genre; playlists, history, network streams and radio.
- Its own tag reader (MP3, FLAC, Ogg, Opus, M4A, WAV, AIFF, APE, WavPack); a library of 3,500 files is checked in
  about 0.1 s on later starts.

### Look and system
- Monochrome interface in Onest; dark, light and system theme; skins, including your own JSON reloaded live.
- English and Russian; Windows text size; full keyboard access and Narrator support.
- Its own installer: per-user, no administrator rights, update to any version and go back to a kept one.
- Media keys, the Windows media card, taskbar buttons, tray icon, jump list, cover thumbnails in File Explorer.

### Known limits
- The build is not code-signed: Windows SmartScreen asks before the first run.
- Moonbow does not update itself yet; a new version is a new installer.
- Windows 10 and 11, 64-bit only.
