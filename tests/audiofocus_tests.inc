// Tests of src/app/AudioFocus.h: when another app's sound counts as started and as stopped, and when
// Moonbow may pause and resume because of it. Included by core_tests.cpp, inside its anonymous
// namespace. The WASAPI reading itself is checked with a second process (tools/dev/focus-check.ps1).

// Feeds readings every kPollMs, as the watcher does, and stops at the first change.
struct FocusRun {
    audiofocus::Detector detector;
    int64_t t = 0;  // the time of the next reading

    // `ms` of the same reading. Returns the change, if any; `at` is when it came.
    audiofocus::Change Run(int64_t ms, bool audible, bool open, int64_t* at = nullptr) {
        for (const int64_t end = t + ms; t < end;) {
            const int64_t now = t;
            t += audiofocus::kPollMs;
            const audiofocus::Change c = detector.Feed(now, audible, open);
            if (c != audiofocus::Change::None) {
                if (at) *at = now;
                return c;
            }
        }
        return audiofocus::Change::None;
    }
    int64_t LastReading() const { return t - audiofocus::kPollMs; }
};

void TestAudioFocusDetector() {
    using audiofocus::Change;
    using audiofocus::kPollMs;
    int64_t at = 0;

    // Silence, and a stream that runs but makes no sound, start nothing.
    {
        FocusRun r;
        CHECK(r.Run(10000, false, false) == Change::None);
        CHECK(r.Run(20000, false, true) == Change::None);
    }

    // Sound that begins while Moonbow plays: started once it has lasted kStartMs, once; stopped
    // kQuietMs after its last reading; and the next sound starts again.
    {
        FocusRun r;
        CHECK(r.Run(2000, false, false) == Change::None);
        const int64_t began = r.t;
        CHECK(r.Run(10000, true, true, &at) == Change::Started);
        CHECK(at - began >= audiofocus::kStartMs && at - began < audiofocus::kStartMs + kPollMs);
        CHECK(r.Run(10000, true, true) == Change::None);
        const int64_t last = r.LastReading();
        CHECK(r.Run(10000, false, false, &at) == Change::Stopped);
        CHECK(at - last == audiofocus::kQuietMs);
        CHECK(r.Run(10000, false, false) == Change::None);
        CHECK(r.Run(10000, true, true, &at) == Change::Started);
    }

    // A ping or a short clip is not a call: nothing for sound under kStartMs, however often it comes.
    {
        FocusRun r;
        CHECK(r.Run(1000, false, false) == Change::None);
        for (int i = 0; i < 6; ++i) {
            CHECK(r.Run(2 * kPollMs, true, true) == Change::None);  // half a second
            CHECK(r.Run(3000, false, false) == Change::None);
        }
    }

    // Speech has pauses: a gap up to kGapMs inside the sound does not end the run, a longer one does.
    {
        FocusRun r;
        CHECK(r.Run(1000, false, false) == Change::None);
        Change c = Change::None;
        for (int i = 0; i < 6 && c == Change::None; ++i) {
            c = r.Run(2 * kPollMs, true, true);                      // sound, sound, one reading of silence
            if (c == Change::None) c = r.Run(kPollMs, false, true);  // 500 ms between the readings with sound
        }
        CHECK(c == Change::Started);

        FocusRun s;
        CHECK(s.Run(1000, false, false) == Change::None);
        for (int i = 0; i < 6; ++i) {
            CHECK(s.Run(4 * kPollMs, true, true) == Change::None);   // one second of sound
            CHECK(s.Run(3 * kPollMs, false, true) == Change::None);  // then 1 s with none: the count starts over
        }
    }

    // While the other app's stream is open (a lull in a call) it takes kOpenQuietMs, not kQuietMs, to
    // be over; a closed stream ends it as soon as kQuietMs have passed.
    {
        FocusRun r;
        CHECK(r.Run(1000, false, false) == Change::None);
        CHECK(r.Run(10000, true, true, &at) == Change::Started);
        const int64_t last = r.LastReading();
        CHECK(r.Run(audiofocus::kOpenQuietMs - kPollMs, false, true) == Change::None);
        CHECK(r.Run(10000, false, true, &at) == Change::Stopped);
        CHECK(at - last == audiofocus::kOpenQuietMs);

        FocusRun q;
        CHECK(q.Run(1000, false, false) == Change::None);
        CHECK(q.Run(10000, true, true, &at) == Change::Started);
        const int64_t last2 = q.LastReading();
        CHECK(q.Run(3000, false, true) == Change::None);
        CHECK(q.Run(10000, false, false, &at) == Change::Stopped);  // the stream closed after 3 s
        CHECK(at - last2 == 3000 + kPollMs);
    }

    // What is going on when Moonbow begins to look is not news: sound already playing, or a stream
    // already running, pauses nothing, and only a new sound after a quiet time does.
    {
        FocusRun r;
        CHECK(r.Run(20000, true, true) == Change::None);
        CHECK(r.Run(10000, false, false, &at) == Change::Stopped);
        CHECK(r.Run(10000, true, true) == Change::Started);

        FocusRun s;
        CHECK(s.Run(1000, false, true) == Change::None);   // a call, in a lull
        CHECK(s.Run(20000, true, true) == Change::None);   // then speech
        r.detector.Reset();
        CHECK(r.Run(20000, true, true) == Change::None);   // Reset: the first reading is a baseline again
    }
}

void TestAudioFocusHold() {
    using audiofocus::Hold;
    using audiofocus::ShouldPause;
    using audiofocus::ShouldResume;
    const Hold none, held{true, 7};

    CHECK(ShouldPause(none, true));
    CHECK(!ShouldPause(none, false));  // already paused, or nothing open: left alone
    CHECK(!ShouldPause(held, true));   // not twice

    CHECK(ShouldResume(held, 7, true, true, false));
    CHECK(!ShouldResume(none, 7, true, true, false));   // it was not Moonbow that paused
    CHECK(!ShouldResume(held, 8, true, true, false));   // the person played, paused, sought, opened or stopped
    CHECK(!ShouldResume(held, 7, false, true, false));  // nothing is loaded any more
    CHECK(!ShouldResume(held, 7, true, false, false));  // it plays already
    CHECK(!ShouldResume(held, 7, true, true, true));    // the file ended meanwhile

    // The setting: in the list of all settings (not the basic ones), off until chosen.
    const settings::Item* item = settings::FindItem("playback.pauseOnAudioFocus");
    CHECK(item && !item->hidden && !item->basic && !item->advanced);
    CHECK(item && item->def.IsBool() && !item->def.AsBool());
}

void TestAudioFocus() {
    TestAudioFocusDetector();
    TestAudioFocusHold();
}
