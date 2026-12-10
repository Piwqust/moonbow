// Tests of src/audio/WorkerProtocol.h: the frames between the player and its background worker, what the
// reader refuses, the time limit of a job, the strike book and the test-only fault matching. Included by
// core_tests.cpp, inside its anonymous namespace.

namespace wk = audio::worker;

std::vector<uint8_t> WorkerFrameOf(wk::Type t, uint32_t id, const std::vector<uint8_t>& payload) {
    return wk::Frame(t, id, payload);
}

// A worker's header with one field changed: {magic, version, type, id, size}.
std::vector<uint8_t> WorkerHeader(uint32_t magic, uint16_t version, uint16_t type, uint32_t id, uint32_t size) {
    wk::Writer w;
    w.U32(magic);
    w.U16(version);
    w.U16(type);
    w.U32(id);
    w.U32(size);
    return w.Take();
}

void TestWorkerFrames() {
    wk::LoudnessDone d;
    d.ok = true;
    d.lufs = -14.25;
    d.range = 7.5;
    d.peak = -0.1;
    d.seconds = 213.4;
    const std::vector<uint8_t> frame = WorkerFrameOf(wk::Type::LoudnessDone, 77, wk::Encode(d));
    CHECK(frame.size() == wk::kHeaderSize + 33);
    wk::Header h;
    CHECK(wk::ParseHeader(frame.data(), &h) == wk::HeaderError::None);
    CHECK(h.type == wk::Type::LoudnessDone && h.id == 77 && h.size == 33);
    wk::LoudnessDone back;
    CHECK(wk::Decode(std::vector<uint8_t>(frame.begin() + wk::kHeaderSize, frame.end()), &back));
    CHECK(back.ok && back.lufs == d.lufs && back.range == d.range && back.peak == d.peak && back.seconds == d.seconds);

    wk::LoudnessJob job{"C:\\Music\\Ünï.flac"};
    wk::LoudnessJob jobBack;
    CHECK(wk::Decode(wk::Encode(job), &jobBack) && jobBack.path == job.path);

    wk::PrintJob pj{true, "D:\\Show S01E02.mkv"};
    wk::PrintJob pjBack;
    CHECK(wk::Decode(wk::Encode(pj), &pjBack) && pjBack.credits && pjBack.path == pj.path);

    wk::PrintDone pd;
    pd.ok = true;
    pd.offset = 1234.5;
    for (uint32_t i = 0; i < 6000; ++i) pd.words.push_back(i * 2654435761u);
    const std::vector<uint8_t> printBytes = wk::Encode(pd);
    CHECK(printBytes.size() == 1 + 8 + 4 + 6000 * 4);  // a ten-minute window: 24 KB
    wk::PrintDone pdBack;
    CHECK(wk::Decode(printBytes, &pdBack) && pdBack.ok && pdBack.offset == pd.offset && pdBack.words == pd.words);
    CHECK(!WorkerFrameOf(wk::Type::PrintDone, 1, printBytes).empty());

    wk::Ready ready{4242}, readyBack;
    CHECK(wk::Decode(wk::Encode(ready), &readyBack) && readyBack.pid == 4242);

    // Not ok: the numbers still travel, and still have to be in range.
    wk::LoudnessDone failed;
    wk::LoudnessDone failedBack;
    CHECK(wk::Decode(wk::Encode(failed), &failedBack) && !failedBack.ok && failedBack.lufs == -200);
}

void TestWorkerBadFrames() {
    wk::PrintDone pd;
    pd.ok = true;
    pd.words = {1, 2, 3, 4};
    const std::vector<uint8_t> good = WorkerFrameOf(wk::Type::PrintDone, 5, wk::Encode(pd));
    wk::Header h;
    CHECK(wk::ParseHeader(good.data(), &h) == wk::HeaderError::None);

    // The header: every field is checked.
    CHECK(wk::ParseHeader(WorkerHeader(0x12345678, wk::kVersion, 1, 0, 0).data(), &h) == wk::HeaderError::Magic);
    CHECK(wk::ParseHeader(WorkerHeader(wk::kMagic, wk::kVersion + 1, 1, 0, 0).data(), &h) == wk::HeaderError::Version);
    CHECK(wk::ParseHeader(WorkerHeader(wk::kMagic, wk::kVersion, 0, 0, 0).data(), &h) == wk::HeaderError::Type);
    CHECK(wk::ParseHeader(WorkerHeader(wk::kMagic, wk::kVersion, 6, 0, 0).data(), &h) == wk::HeaderError::Type);
    CHECK(wk::ParseHeader(WorkerHeader(wk::kMagic, wk::kVersion, 1, 0, wk::kMaxPayload).data(), &h) == wk::HeaderError::None);
    CHECK(wk::ParseHeader(WorkerHeader(wk::kMagic, wk::kVersion, 1, 0, wk::kMaxPayload + 1).data(), &h) ==
          wk::HeaderError::Size);
    CHECK(wk::ParseHeader(WorkerHeader(wk::kMagic, wk::kVersion, 1, 0, 0xFFFFFFFFu).data(), &h) == wk::HeaderError::Size);
    CHECK(wk::Frame(wk::Type::Ready, 1, std::vector<uint8_t>(wk::kMaxPayload + 1)).empty());  // a sender's bug is not sent

    // A payload cut anywhere is refused, whole or not: no prefix of a valid one passes.
    const std::vector<uint8_t> payload(good.begin() + wk::kHeaderSize, good.end());
    for (size_t n = 0; n < payload.size(); ++n) {
        wk::PrintDone p;
        CHECK(!wk::Decode(std::vector<uint8_t>(payload.begin(), payload.begin() + static_cast<std::ptrdiff_t>(n)), &p));
    }
    std::vector<uint8_t> longer = payload;
    longer.push_back(0);  // and one that is not used up
    wk::PrintDone p;
    CHECK(!wk::Decode(longer, &p));

    // A count that promises more words than the frame holds, or more than the cap: nothing is reserved.
    {
        wk::Writer w;
        w.U8(1);
        w.F64(0);
        w.U32(0x7FFFFFFFu);
        wk::PrintDone q;
        CHECK(!wk::Decode(w.Take(), &q));
        wk::Writer w2;
        w2.U8(1);
        w2.F64(0);
        w2.U32(static_cast<uint32_t>(wk::kMaxPrintWords) + 1);
        for (size_t i = 0; i < wk::kMaxPrintWords + 1; ++i) w2.U32(0);
        CHECK(!wk::Decode(w2.Take(), &q));
    }

    // Numbers: not finite, out of range, and flags other than 0 and 1.
    const double nan = std::nan(""), inf = std::numeric_limits<double>::infinity();
    auto loud = [](uint8_t ok, double a, double b, double c, double e) {
        wk::Writer w;
        w.U8(ok);
        w.F64(a);
        w.F64(b);
        w.F64(c);
        w.F64(e);
        wk::LoudnessDone d;
        return wk::Decode(w.Take(), &d);
    };
    CHECK(loud(1, -14, 5, -1, 200));
    CHECK(!loud(2, -14, 5, -1, 200));
    CHECK(!loud(1, nan, 5, -1, 200));
    CHECK(!loud(1, -14, inf, -1, 200));
    CHECK(!loud(1, 101, 5, -1, 200));
    CHECK(!loud(1, -14, -1, -1, 200));
    CHECK(!loud(1, -14, 5, 21, 200));
    CHECK(!loud(1, -14, 5, -1, -1));
    CHECK(!loud(1, -14, 5, -1, wk::kMaxSeconds + 1));

    // Paths: empty, with a NUL, longer than the cap, claiming more than the frame has.
    wk::LoudnessJob j;
    CHECK(!wk::Decode(wk::Encode(wk::LoudnessJob{""}), &j));
    CHECK(!wk::Decode(wk::Encode(wk::LoudnessJob{std::string("a\0b", 3)}), &j));
    CHECK(!wk::Decode(wk::Encode(wk::LoudnessJob{std::string(wk::kMaxPathBytes + 1, 'x')}), &j));
    CHECK(wk::Decode(wk::Encode(wk::LoudnessJob{std::string(wk::kMaxPathBytes, 'x')}), &j));
    {
        wk::Writer w;
        w.U32(1000);
        w.U8('a');
        CHECK(!wk::Decode(w.Take(), &j));
    }

    // Garbage of every length and content: never accepted as a frame whose payload decodes, never a crash.
    uint32_t seed = 12345;
    auto next = [&seed] { return seed = seed * 1664525u + 1013904223u; };
    int headersOk = 0;
    for (int round = 0; round < 3000; ++round) {
        std::vector<uint8_t> junk(static_cast<size_t>(next() % 80));
        for (uint8_t& b : junk) b = static_cast<uint8_t>(next() >> 24);
        if (junk.size() >= wk::kHeaderSize && wk::ParseHeader(junk.data(), &h) == wk::HeaderError::None) ++headersOk;
        wk::PrintDone a;
        wk::LoudnessDone b;
        wk::LoudnessJob c;
        wk::PrintJob e;
        wk::Ready r;
        wk::Decode(junk, &a);
        wk::Decode(junk, &b);
        wk::Decode(junk, &c);
        wk::Decode(junk, &e);
        wk::Decode(junk, &r);
    }
    CHECK(headersOk == 0);  // the magic alone is one in four billion
}

void TestWorkerDeadline() {
    CHECK(wk::DeadlineMs(0) == 45000);
    CHECK(wk::DeadlineMs(-5) == 45000);
    CHECK(wk::DeadlineMs(std::nan("")) == 45000);
    CHECK(wk::DeadlineMs(240) == 45000 + 24000);  // a song: a tenth of its length on top of the floor
    CHECK(wk::DeadlineMs(3600) == 45000 + 360000);
    CHECK(wk::DeadlineMs(10800) == 900000);  // three hours reach the cap
    CHECK(wk::DeadlineMs(1e12) == 900000);
    CHECK(wk::DeadlineMs(std::numeric_limits<double>::infinity()) == 900000);
    CHECK(wk::DeadlineMs(600) < wk::DeadlineMs(601));  // longer sound, longer limit, up to the cap
}

void TestWorkerJobLength() {
    // The scan queue hands the song's length on: it sets the worker's time limit.
    const library::MediaItem song = LoudSong(L"C:\\Music\\a.flac", 100, 1000, 187.5);
    const library::LoudnessStore store;
    const std::vector<library::LoudnessJob> jobs =
        library::LoudnessQueue({&song}, store, [](const std::wstring&) { return false; });
    CHECK(jobs.size() == 1 && jobs[0].seconds == 187.5);
    CHECK(wk::DeadlineMs(jobs[0].seconds) == 45000 + 18750);
}

void TestWorkerStrikes() {
    wk::Strikes s;
    CHECK(!s.Banned(L"C:\\Music\\bad.flac"));
    CHECK(s.Add(L"C:\\Music\\bad.flac") == 1);
    CHECK(!s.Banned(L"C:\\Music\\bad.flac"));  // once is a chance
    CHECK(s.Add(L"c:\\music\\BAD.flac") == 2);  // the same file, spelled otherwise
    CHECK(s.Banned(L"C:\\Music\\bad.flac"));
    CHECK(!s.Banned(L"C:\\Music\\good.flac"));
    CHECK(!s.Banned(L"C:\\Music\\bad.flac.bak"));
}

void TestWorkerFaultMatch() {
    CHECK(wk::NameHas(L"C:\\Music\\Crashme 01.flac", L"crashme"));
    CHECK(wk::NameHas(L"C:/Music/x/CRASHME.flac", L"CrashMe"));
    CHECK(!wk::NameHas(L"C:\\crashme\\fine.flac", L"crashme"));  // the file name only, not the folders
    CHECK(!wk::NameHas(L"C:\\Music\\fine.flac", L""));            // no flag, no fault
    CHECK(!wk::NameHas(L"fine.flac", L"hang"));
    CHECK(wk::NameHas(L"hang.flac", L"hang"));
}
