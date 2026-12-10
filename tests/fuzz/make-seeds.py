"""Writes the fuzz seeds into tests/fuzz/seeds/<target>/: realistic inputs that the mutator starts from.

Usage: python tests/fuzz/make-seeds.py   (media seeds for "tags" need ffmpeg on PATH)
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SEEDS = os.path.join(HERE, "seeds")
ROOT = os.path.dirname(os.path.dirname(HERE))


def write(rel, text, enc="utf-8"):
    path = os.path.join(SEEDS, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    data = text.encode(enc) if isinstance(text, str) else text
    with open(path, "wb") as f:
        f.write(data)


def j(obj):
    return json.dumps(obj, ensure_ascii=False)


def text_seeds():
    write("json/lrclib-get.json", j({"id": 1, "trackName": "Song", "artistName": "Сава Ветров", "duration": 181.5,
                                     "instrumental": False, "plainLyrics": "Line one\nLine two",
                                     "syncedLyrics": "[00:01.20] Line one\n[00:05.00] Line two"}))
    write("json/lrclib-search.json", j([{"id": 1, "duration": 180, "instrumental": True, "plainLyrics": None,
                                         "syncedLyrics": None}, {"id": 2, "duration": 200, "syncedLyrics": "[00:00.00]x"}]))
    write("json/os-search.json", j({"total_count": 1, "data": [{"id": "9", "type": "subtitle", "attributes": {
        "language": "ru", "download_count": 5, "hearing_impaired": False, "ai_translated": False,
        "machine_translated": False, "from_trusted": True, "foreign_parts_only": False, "moviehash_match": True,
        "ratings": 7.5, "votes": 3, "release": "Show.S01E02.1080p",
        "feature_details": {"title": "Show", "movie_name": "Show - S01E02", "year": 2020, "season_number": 1,
                            "episode_number": 2},
        "files": [{"file_id": 123, "file_name": "show.srt"}]}}]}))
    write("json/os-download.json", j({"link": "https://example.org/a.srt", "file_name": "a.srt", "requests": 3,
                                      "remaining": 17, "message": "ok", "reset_time": "23 hours",
                                      "reset_time_utc": "2026-10-22T00:00:00.000Z"}))
    write("json/os-login.json", j({"user": {"allowed_downloads": 20, "remaining_downloads": 19, "vip": False},
                                   "base_url": "api.opensubtitles.com", "token": "abc", "status": 200}))
    write("json/tmdb-movie.json", j({"page": 1, "results": [{"id": 603, "title": "The Matrix",
                                                              "original_title": "The Matrix", "release_date": "1999-03-30",
                                                              "overview": "…", "poster_path": "/a.jpg",
                                                              "backdrop_path": "/b.jpg", "vote_average": 8.2}]}))
    write("json/tmdb-tv.json", j({"results": [{"id": 1399, "name": "Тихий берег", "original_name": "Quiet Shore",
                                               "first_air_date": "2011-04-17", "poster_path": None}]}))
    write("json/tmdb-episode.json", j({"id": 63056, "name": "Winter", "overview": "x", "air_date": "2011-04-17",
                                       "episode_number": 1, "season_number": 1, "still_path": "/s.jpg"}))
    write("json/values.json", j({"version": 1, "values": {"general.language": "ru", "x": [1, 2.5e10, -0.0, True, None,
                                                                                            {"y": "\u0000\U0001F600"}]}}))
    write("json/nested.json", "[" * 40 + '{"a":"\\u00e9\\ud83d\\ude00\\n"}' + "]" * 40)

    write("lyrics/synced.lrc", "[ar:Сава Ветров]\n[ti:Песня]\n[offset:+250]\n[00:12.00][01:30.5]Припев\n"
                               "[00:15.30]<00:15.30>Слово <00:16.10>за <00:16.80>словом\n[1:02:03.456]long\n")
    write("lyrics/plain.lrc", "Just text\nno stamps\n\n")
    write("lyrics/cp1251.lrc", "[00:01.00]Привет\r\n[00:02.00]мир\r\n", "cp1251")
    write("lyrics/utf16.lrc", "\ufeff[00:01.00]UTF-16 строка\r\n", "utf-16-le")

    write("m3u/ext.m3u8", "\ufeff#EXTM3U\r\n#EXTINF:123,Artist - Title\r\nmusic\\song.mp3\r\n#EXTINF:-1,Radio\r\n"
                          "https://example.org/stream\r\nC:\\Media\\film.mkv\r\n..\\..\\up.flac\r\n"
                          "\\\\server\\share\\x.mp4\r\nfile:///C:/Media/a%20b.mp3\r\n")
    write("m3u/cp1251.m3u", "#EXTM3U\r\n#EXTINF:5,Песня\r\nПесня.mp3\r\n", "cp1251")

    names = ["Show.S01E02.1080p.WEB-DL", "Тихий берег - 1x03 - Пилот", "show_s2e10_final", "[Group] Anime - 07 [1080p]",
             "Movie (1999)", "Series.2020.E05", "Intro", "Opening", "Ending credits", "Part 1 of 3"]
    for i, n in enumerate(names):
        write(f"episode/{i}.txt", n)

    for name in os.listdir(os.path.join(ROOT, "res", "skins")):
        shutil.copy(os.path.join(ROOT, "res", "skins", name), os.path.join(SEEDS, "skin", name))


def store_seeds():
    """The radio directory's answers (as radio-browser.info sends them) and a loudness.json."""
    write("radio/stations.json", j([
        {"stationuuid": "9617a958-0601-11e8-ae97-52543be04c81", "name": "Jazz FM", "url": "http://jazz.example/live",
         "url_resolved": "https://jazz.example/live.mp3", "codec": "MP3", "bitrate": 128, "country": "The United Kingdom",
         "countrycode": "GB", "tags": "jazz,smooth jazz", "votes": 12345, "lastcheckok": 1},
        {"stationuuid": "", "name": "Радио Тест", "url": "mms://old.example/x", "url_resolved": "", "codec": "AAC+",
         "bitrate": 0, "country": "Россия", "countrycode": "RU", "tags": "", "votes": -3},
        {"name": "No address", "url": "", "url_resolved": ""}, 42, None]))
    write("radio/countries.json", j([{"name": "Germany", "iso_3166_1": "DE", "stationcount": 3011},
                                     {"name": "The United States Of America", "iso_3166_1": "US", "stationcount": 5100},
                                     {"name": "", "iso_3166_1": "", "stationcount": -1}, "x"]))
    write("radio/tags.json", j([{"name": "pop", "stationcount": 8000, "iso_3166_1": None}, {"name": "", "stationcount": 1},
                                {"name": "a&b=c d", "stationcount": "many"}]))
    write("radio/servers.json", j([{"ip": "1.2.3.4", "name": "de1.api.radio-browser.info"},
                                   {"ip": "::1", "name": "de1.api.radio-browser.info"},
                                   {"ip": "5.6.7.8", "name": "evil.example"}, {"name": 7}]))
    write("loudness/store.json", j({"version": 1, "files": [
        {"path": "C:\\Music\\a.flac", "lufs": -9.4, "size": 12345678, "mtime": 1700000000},
        {"path": "C:\\Music\\b.mp3", "size": 10, "mtime": 5},
        {"path": "\\\\nas\\share\\c.ogg", "lufs": -23.0, "size": 99, "mtime": 1}]}))
    write("loudness/hostile.json", j({"version": 1, "files": [
        {"path": "", "lufs": 1e999}, {"path": "C:\\x", "lufs": "loud", "size": -5, "mtime": "now"},
        {"path": "C:\\y", "lufs": -1e308, "size": 18446744073709551615, "mtime": 9223372036854775807}, [], 7, None]}))


def crafted_seeds():
    """Inputs of past audits: odd digits in a tag, lyrics that were quadratic, a playlist of local schemes."""
    def frame(fid, text):
        body = b"\x03" + text.encode("utf-8")  # UTF-8
        return fid.encode() + len(body).to_bytes(4, "big") + b"\0\0" + body

    frames = frame("TIT2", "Superscripts") + frame("TYER", "\u00b2\u00b2\u00b2\u00b2") + \
        frame("TCON", "(\u00b2)") + frame("TRCK", "\u00b2/\u00b3") + frame("TPOS", "\u00b9")
    size = len(frames)
    header = b"ID3\x03\x00\x00" + bytes(((size >> shift) & 0x7F) for shift in (21, 14, 7, 0))
    mpeg = b"\xff\xfb\x90\x00" + bytes(413)  # one MPEG-1 Layer III frame
    write("tags/edge-superscript-digits.mp3", header + frames + mpeg)

    heavy = "".join("[%02d:%02d.00]" % (i % 100, i % 60) for i in range(600)) + "chorus " * 400 + "\n"
    heavy += "[00:01.00]" + "<" * 20000 + ">\n"
    heavy += "[00:02.00]" + "<00:02.10>word " * 1000 + "\n"
    heavy += "".join("[01:%02d.00]line %d\r" % (i % 60, i) for i in range(500))
    write("lyrics/heavy.lrc", heavy)

    write("m3u/schemes.m3u8", "#EXTM3U\r\nav://lavfi:amovie=C\\:/x.wav\r\nav://lavfi/testsrc\r\nedl://!mp4_dash,init\r\n"
                             "lavf://concat:a|b\r\narchive://C:/a.zip|1\r\nmemory://x\r\nfile://C:/a.mp3\r\n"
                             "slice://0-10@https://example.org/a\r\nappending://a.mkv\r\nsubfile:,,0,end,1,,:a\r\n"
                             "https://example.org/ok.mp3\r\n")


def media_seeds():
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        print("ffmpeg not found: no media seeds for 'tags'")
        return
    tmp = tempfile.mkdtemp(prefix="moonbow-seeds-")
    cover = os.path.join(tmp, "cover.png")
    run = lambda *a: subprocess.run([ffmpeg, "-v", "error", "-y", *a], check=True)
    run("-f", "lavfi", "-i", "color=c=gray:s=8x8", "-frames:v", "1", cover)
    tone = ["-f", "lavfi", "-i", "sine=frequency=440:duration=0.3"]
    meta = ["-metadata", "title=Песня", "-metadata", "artist=Сава Ветров", "-metadata", "album=Альбом",
            "-metadata", "date=2024", "-metadata", "track=3/12", "-metadata", "disc=1/2", "-metadata", "genre=Rock",
            "-metadata", "lyrics=[00:01.00]Строка"]
    with_cover = ["-i", cover, "-map", "0:a", "-map", "1:v", "-disposition:v", "attached_pic"]
    out = lambda n: os.path.join(SEEDS, "tags", n)
    os.makedirs(os.path.join(SEEDS, "tags"), exist_ok=True)
    run(*tone, *with_cover, "-c:a", "libmp3lame", "-b:a", "32k", "-c:v", "png", "-id3v2_version", "3", *meta, out("id3v23.mp3"))
    run(*tone, "-c:a", "libmp3lame", "-b:a", "32k", "-id3v2_version", "4", "-write_id3v1", "1", *meta, out("id3v24-v1.mp3"))
    run(*tone, *with_cover, "-c:a", "flac", "-c:v", "png", *meta, out("cover.flac"))
    run(*tone, "-c:a", "libvorbis", *meta, out("vorbis.ogg"))
    run(*tone, "-c:a", "libopus", "-b:a", "16k", *meta, out("opus.opus"))
    run(*tone, *with_cover, "-c:a", "aac", "-b:a", "32k", "-c:v", "png", *meta, out("cover.m4a"))
    run(*tone, "-c:a", "pcm_s16le", "-ar", "8000", *meta, out("info.wav"))
    run(*tone, "-c:a", "pcm_s16be", "-ar", "8000", "-write_id3v2", "1", *meta, out("id3.aiff"))
    run(*tone, "-c:a", "libopus", "-b:a", "16k", *meta, out("tags.mka"))
    run("-f", "lavfi", "-i", "color=c=black:s=32x32:d=0.2", "-c:v", "libx264", "-pix_fmt", "yuv420p",
        "-metadata", "title=Видео", out("video.mp4"))
    shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    text_seeds()
    store_seeds()
    crafted_seeds()
    media_seeds()
    for d in sorted(os.listdir(SEEDS)):
        files = os.listdir(os.path.join(SEEDS, d))
        print(f"{d}: {len(files)} files, {sum(os.path.getsize(os.path.join(SEEDS, d, f)) for f in files)} bytes")
