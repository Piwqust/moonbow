// Tests of src/library/LoudnessStore: the queue the loudness scan works through, what makes a
// record stale, the album's energy mean and when the store is written. Included by
// core_tests.cpp, inside its anonymous namespace.

library::MediaItem LoudSong(const std::wstring& path, uint64_t size, int64_t mtime, double seconds = 200) {
    library::MediaItem m;
    m.path = path;
    m.name = library::StemOf(path);
    m.kind = library::MediaKind::Audio;
    m.size = size;
    m.mtime = mtime;
    m.duration = seconds;
    return m;
}

bool LoudNear(double a, double b, double eps) {
    return std::abs(a - b) <= eps;
}

void TestLoudScanQueue() {
    std::vector<library::MediaItem> lib;
    lib.push_back(LoudSong(L"C:\\Music\\new.flac", 100, 1000));        // never measured
    lib.push_back(LoudSong(L"C:\\Music\\done.flac", 200, 2000));       // measured, unchanged
    lib.push_back(LoudSong(L"C:\\Music\\grown.flac", 301, 3000));      // measured when it had 300 bytes
    lib.push_back(LoudSong(L"C:\\Music\\touched.flac", 400, 4001));    // measured at another modified time
    lib.push_back(LoudSong(L"C:\\Music\\broken.flac", 500, 5000));     // failed, unchanged: left alone
    lib.push_back(LoudSong(L"C:\\Music\\repaired.flac", 601, 6000));   // failed when it had 600 bytes: tried again
    lib.push_back(LoudSong(L"C:\\Music\\edge.flac", 700, 7000, library::kLoudnessMaxSeconds));  // exactly 3 hours
    lib.push_back(LoudSong(L"C:\\Music\\unknown.flac", 800, 8000, 0));  // length not known (yet)
    // What the scan never reads.
    library::MediaItem movie = LoudSong(L"C:\\Music\\movie.mkv", 1, 1);
    movie.kind = library::MediaKind::Video;
    lib.push_back(movie);
    library::MediaItem gone = LoudSong(L"C:\\Music\\gone.flac", 1, 1);
    gone.offline = true;
    lib.push_back(gone);
    library::MediaItem cloud = LoudSong(L"C:\\Music\\cloud.flac", 1, 1);
    cloud.cloud = true;
    lib.push_back(cloud);
    library::MediaItem bad = LoudSong(L"C:\\Music\\bad.flac", 1, 1);
    bad.damaged = true;
    lib.push_back(bad);
    lib.push_back(LoudSong(L"\\\\nas\\music\\net.flac", 1, 1));
    lib.push_back(LoudSong(L"C:\\Private\\secret.flac", 1, 1));
    lib.push_back(LoudSong(L"C:\\Music\\book.m4b", 1, 1, library::kLoudnessMaxSeconds + 1));
    std::vector<const library::MediaItem*> songs;
    for (const library::MediaItem& m : lib) songs.push_back(&m);
    const library::LoudnessLeaveOut leaveOut = [](const std::wstring& p) {
        return p.starts_with(L"\\\\") || p.find(L"\\Private\\") != std::wstring::npos;  // a share, a kept-out folder
    };

    library::LoudnessStore store;
    CHECK(store.Put(L"C:\\Music\\done.flac", {-9.5, 200, 2000}));
    CHECK(store.Put(L"c:\\music\\GROWN.flac", {-12.0, 300, 3000}));
    CHECK(store.Put(L"C:\\Music\\touched.flac", {-14.0, 400, 4000}));
    CHECK(store.Put(L"C:\\Music\\broken.flac", {std::nullopt, 500, 5000}));
    CHECK(store.Put(L"C:\\Music\\repaired.flac", {std::nullopt, 600, 6000}));
    CHECK(!store.Put(L"C:\\Music\\done.flac", {-9.5, 200, 2000}));  // the same: nothing to write

    library::LoudnessTally tally;
    std::vector<library::LoudnessJob> jobs = library::LoudnessQueue(songs, store, leaveOut, &tally);
    // Library order: the new, the two changed, the failed one that changed, the 3-hour edge, the unknown length.
    CHECK(jobs.size() == 6);
    if (jobs.size() == 6) {
        CHECK(jobs[0].path == L"C:\\Music\\new.flac" && jobs[0].size == 100 && jobs[0].mtime == 1000);
        CHECK(jobs[1].path == L"C:\\Music\\grown.flac" && jobs[1].size == 301);
        CHECK(jobs[2].path == L"C:\\Music\\touched.flac" && jobs[2].mtime == 4001);
        CHECK(jobs[3].path == L"C:\\Music\\repaired.flac" && jobs[3].size == 601);
        CHECK(jobs[4].path == L"C:\\Music\\edge.flac");
        CHECK(jobs[5].path == L"C:\\Music\\unknown.flac");
    }
    CHECK(tally.songs == 8 && tally.measured == 1 && tally.failed == 1);

    // A second run, once every job has a record (one of them a failure): nothing is left.
    for (const library::LoudnessJob& j : jobs)
        store.Put(j.path, {j.path.find(L"unknown") != std::wstring::npos ? std::nullopt : std::optional<double>(-10.0), j.size, j.mtime});
    jobs = library::LoudnessQueue(songs, store, leaveOut, &tally);
    CHECK(jobs.empty());
    CHECK(tally.songs == 8 && tally.measured == 6 && tally.failed == 2);

    // A file that changes is queued again, also a failed one; one that was measured long ago is not.
    lib[0].mtime = 1001;
    lib[4].size = 501;
    jobs = library::LoudnessQueue(songs, store, leaveOut);
    CHECK(jobs.size() == 2 && jobs[0].path == L"C:\\Music\\new.flac" && jobs[1].path == L"C:\\Music\\broken.flac");
}

void TestLoudScanStale() {
    const library::MediaItem song = LoudSong(L"C:\\Music\\a.flac", 1000, 5000);
    CHECK(library::LoudnessCurrent({-10.0, 1000, 5000}, song));
    CHECK(library::LoudnessCurrent({std::nullopt, 1000, 5000}, song));  // a failure holds as well
    CHECK(!library::LoudnessCurrent({-10.0, 1001, 5000}, song));
    CHECK(!library::LoudnessCurrent({-10.0, 1000, 5001}, song));
    CHECK(!library::LoudnessCurrent({-10.0, 0, 0}, song));

    // The stamp of a file on disk is what the library scan reads: size, and the time it was written.
    const std::wstring dir = MakeDir(L"loudscan-stamp");
    const std::wstring file = dir + L"\\a.flac";
    WriteFile(file, "abc");
    uint64_t size = 0;
    int64_t mtime = 0;
    CHECK(library::FileStamp(file, &size, &mtime) && size == 3);
    CHECK(std::abs(mtime - library::UnixMsNow()) < 120000);
    WriteFile(file, "abcdefghij");
    uint64_t size2 = 0;
    int64_t mtime2 = 0;
    CHECK(library::FileStamp(file, &size2, &mtime2) && size2 == 10 && !library::LoudnessCurrent({-10.0, size, mtime}, LoudSong(file, size2, mtime2)));
    CHECK(!library::FileStamp(dir + L"\\missing.flac", &size, &mtime));
    CHECK(!library::FileStamp(dir, &size, &mtime));  // a folder has no stamp
}

void TestLoudScanAlbum() {
    // Equal lengths: the energy mean, not the plain mean (-15): 10 log10((0.1 + 0.01) / 2).
    auto album = library::AlbumLoudness({{-10.0, 100}, {-20.0, 100}});
    CHECK(album && LoudNear(*album, -12.5964, 1e-3));
    // The longer song counts for more: 10 log10((0.1 * 300 + 0.01 * 100) / 400).
    album = library::AlbumLoudness({{-10.0, 300}, {-20.0, 100}});
    CHECK(album && LoudNear(*album, -11.1070, 1e-3));
    album = library::AlbumLoudness({{-14.2, 245}});
    CHECK(album && LoudNear(*album, -14.2, 1e-9));
    // Every song must have a value.
    CHECK(!library::AlbumLoudness({{-10.0, 100}, {std::nullopt, 100}}));
    CHECK(!library::AlbumLoudness({}));
    // A song of unknown length weighs nothing, unless none has a length: then they weigh the same.
    album = library::AlbumLoudness({{-10.0, 100}, {-30.0, 0}});
    CHECK(album && LoudNear(*album, -10.0, 1e-9));
    album = library::AlbumLoudness({{-10.0, 0}, {-20.0, 0}});
    CHECK(album && LoudNear(*album, -12.5964, 1e-3));
    // Songs at one level make an album at that level, however many and however long.
    album = library::AlbumLoudness({{-16.0, 61}, {-16.0, 247}, {-16.0, 33}});
    CHECK(album && LoudNear(*album, -16.0, 1e-9));
}

void TestLoudScanGain() {
    // The gain toward the target (-16) comes from the song's loudness, or in album mode from its album's,
    // once the album is known.
    FreshDataDir(L"loudscan-gain");
    Config c;
    c.SetBool("audio.loudnessAutoGain", true);
    auto af = [&c] { return std::string(FindOption(MpvOptions(c), "af")); };
    auto has = [&af](const char* what) { return af().find(what) != std::string::npos; };
    settings::SetMeasuredLoudnessLufs(-20.0, -14.0);
    CHECK_MSG(has("volume=4dB"), "%s", af().c_str());  // the song: -16 - (-20)
    c.SetString("audio.loudnessFor", "album");
    CHECK_MSG(has("volume=-2dB"), "%s", af().c_str());  // the album: -16 - (-14)
    settings::SetMeasuredLoudnessLufs(-20.0);  // a song of the album is not measured: the song's own
    CHECK(has("volume=4dB"));
    c.SetString("audio.loudnessFor", "track");
    settings::SetMeasuredLoudnessLufs(-20.0, -14.0);
    CHECK(has("volume=4dB"));
    settings::SetMeasuredLoudnessLufs(std::nullopt);
    CHECK(!has("volume"));
}

void TestLoudScanStore() {
    // The write policy: a timer's call waits for the 10 s, the final one does not.
    using library::LoudnessStore;
    CHECK(!LoudnessStore::WriteDue(false, false, 50000, 0));
    CHECK(!LoudnessStore::WriteDue(false, true, 50000, 0));
    CHECK(LoudnessStore::WriteDue(true, false, 1, 0));
    CHECK(!LoudnessStore::WriteDue(true, true, 9999, 0));
    CHECK(LoudnessStore::WriteDue(true, true, 10000, 0));
    CHECK(LoudnessStore::WriteDue(true, true, 123456, 100000));
    CHECK(!LoudnessStore::WriteDue(true, true, 123456, 123000));

    const std::wstring dir = FreshDataDir(L"loudscan");
    const std::wstring file = dir + L"\\loudness.json";
    {
        LoudnessStore s;
        CHECK(s.Load() && s.size() == 0 && !s.Dirty());
        CHECK(s.Flush(true) && !FileExists(file));  // nothing changed: no file
        CHECK(s.Put(L"D:\\Музыка\\Песня.flac", {-9.37, 12345678, 1700000000123}));
        CHECK(s.Put(L"D:\\Музыка\\Сломан.flac", {std::nullopt, 5, 6}));
        CHECK(s.Dirty());
        // Right after a load a timer's call finds the last write too near; the final flush writes.
        CHECK(s.Flush(true) && s.Dirty() && !FileExists(file));
        CHECK(s.Flush() && !s.Dirty() && FileExists(file));
        // A change made now waits again for the timer, however many come.
        for (int i = 0; i < 50; ++i) s.Put(L"D:\\Музыка\\" + std::to_wstring(i) + L".flac", {-10.0 - i * 0.1, 100u + i, 1000 + i});
        CHECK(s.Flush(true) && s.Dirty());
    }  // the destructor writes what is left
    {
        LoudnessStore s;
        CHECK(s.Load() && s.size() == 52);
        const library::LoudnessRecord* r = s.Find(L"d:\\музыка\\ПЕСНЯ.FLAC");
        CHECK(r && r->lufs && LoudNear(*r->lufs, -9.37, 1e-9) && r->size == 12345678 && r->mtime == 1700000000123);
        const library::LoudnessRecord* f = s.Find(L"D:\\Музыка\\Сломан.flac");
        CHECK(f && !f->lufs && f->size == 5 && f->mtime == 6);  // the failure is remembered with its stamp
        CHECK(!s.Find(L"D:\\Музыка\\Другая.flac"));
    }

    // A value that is no loudness is dropped (the song is measured again); a file of the wrong
    // shape is kept as a backup, not overwritten.
    WriteFile(file, R"({"version":1,"files":[{"path":"E:\\a.flac","lufs":-9.5,"size":1,"mtime":2},{"path":"E:\\b.flac","lufs":500,"size":1,"mtime":2},{"path":"E:\\c.flac","size":3,"mtime":4}]})");
    {
        LoudnessStore s;
        CHECK(s.Load() && s.size() == 2 && s.Find(L"E:\\a.flac") && !s.Find(L"E:\\b.flac") && s.Find(L"E:\\c.flac"));
    }
    WriteFile(file, "this is not json");
    {
        LoudnessStore s;
        CHECK(!s.Load() && s.size() == 0);
        CHECK(CountFiles(dir, L"loudness.corrupt-*") == 1);  // a copy: the next write replaces the original
        CHECK(s.Put(L"E:\\a.flac", {-8.0, 1, 2}) && s.Flush());
    }
    {
        LoudnessStore s;
        CHECK(s.Load() && s.size() == 1 && s.Find(L"E:\\a.flac"));
    }
}
