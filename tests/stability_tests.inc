// Tests of src/app/Stability.h: when the window counts as hung and when a start counts as safe. Included
// by core_tests.cpp, inside its anonymous namespace. The threads and files around these decisions are
// checked in invisible instances (tools/dev/stability-check.ps1).

void TestHangDetector() {
    using app::stability::HangDetector;
    using Event = HangDetector::Event;

    // Answers all along: nothing, however long.
    {
        HangDetector d;
        for (int i = 0; i < 100; ++i) CHECK(d.Feed(true) == Event::None);
        CHECK(!d.Missing());
    }
    // One miss is a busy moment: the next question follows at once, and a late answer clears it.
    {
        HangDetector d;
        CHECK(d.Feed(false) == Event::None);
        CHECK(d.Missing());
        CHECK(d.Feed(true) == Event::None);
        CHECK(!d.Missing());
        // The misses do not add up over time.
        CHECK(d.Feed(false) == Event::None);
        CHECK(d.Feed(true) == Event::None);
        CHECK(d.Feed(false) == Event::None);
        CHECK(d.Feed(true) == Event::None);
    }
    // Two in a row are a hang, reported once however long it lasts; the first answer after it is the recovery.
    {
        HangDetector d;
        CHECK(d.Feed(false) == Event::None);
        CHECK(d.Feed(false) == Event::Hung);
        for (int i = 0; i < 50; ++i) CHECK(d.Feed(false) == Event::None);
        CHECK(d.Missing());
        CHECK(d.Feed(true) == Event::Recovered);
        CHECK(!d.Missing());
        CHECK(d.Feed(true) == Event::None);
        // And it can hang again.
        CHECK(d.Feed(false) == Event::None);
        CHECK(d.Feed(false) == Event::Hung);
    }
}

void TestAudioDeviceLoss() {
    using audiodevice::FormFactorToUse;
    using audiodevice::IsDefaultOutput;
    using audiodevice::EndpointKey;
    using audiodevice::IsTheOutput;
    using audiodevice::PausesOnLoss;
    using audiodevice::PinnedKey;

    // The thread's half: the default device is where the sound goes; another one going away is none of our business.
    CHECK(IsDefaultOutput(L"A", L"A", L"", 0));
    CHECK(!IsDefaultOutput(L"B", L"A", L"", 0));
    CHECK(!IsDefaultOutput(L"", L"", L"", 0));  // an empty id is never anything
    // Windows may tell the new default before the old one's loss: the previous default counts for a moment.
    CHECK(IsDefaultOutput(L"A", L"B", L"A", 500));
    CHECK(IsDefaultOutput(L"A", L"B", L"A", audiodevice::kOrderSlackMs - 1));
    CHECK(!IsDefaultOutput(L"A", L"B", L"A", audiodevice::kOrderSlackMs));  // later: the person switched away from it
    CHECK(!IsDefaultOutput(L"A", L"B", L"", 0));

    // The UI thread's half: no pinned device, the default decides; a pinned one (mpv's audio-device, which the player
    // panel sets without touching the setting) is the output whatever the default is.
    CHECK(IsTheOutput(L"A", L"", true));
    CHECK(!IsTheOutput(L"A", L"", false));
    CHECK(IsTheOutput(L"{0.0.0.00000000}.{p}", L"{p}", false));
    CHECK(!IsTheOutput(L"{0.0.0.00000000}.{a}", L"{p}", true));  // the old default going away while the music plays through P
    CHECK(!IsTheOutput(L"", L"", true));

    // Windows names an endpoint "{0.0.0.00000000}.{guid}", mpv "wasapi/{guid}" (the case may differ): they must meet.
    const std::wstring winId = L"{0.0.0.00000000}.{B8DD5D10-0C5D-4BBB-AAA0-C506FB6EF564}";
    CHECK(EndpointKey(winId) == L"{b8dd5d10-0c5d-4bbb-aaa0-c506fb6ef564}");
    CHECK(PinnedKey(L"wasapi/{b8dd5d10-0c5d-4bbb-aaa0-c506fb6ef564}") == EndpointKey(winId));
    CHECK(IsTheOutput(winId, PinnedKey(L"wasapi/{b8dd5d10-0c5d-4bbb-aaa0-c506fb6ef564}"), false));
    CHECK(!IsTheOutput(winId, PinnedKey(L"wasapi/{025ac896-22f3-47ec-bf7d-7472487c5f47}"), true));
    CHECK(EndpointKey(L"no braces").empty());
    CHECK(PinnedKey(L"auto").empty());
    CHECK(PinnedKey(L"").empty());
    CHECK(PinnedKey(L"wasapi/").empty());
    CHECK(PinnedKey(L"openal/{x}").empty());  // not WASAPI: nothing to compare

    // A device that is gone cannot be asked: the form factor it had while it was there is used, a digital out
    // that went with its screen stays a digital out.
    CHECK(FormFactorToUse(audiodevice::Headphones, audiodevice::DisplayDigital) == audiodevice::Headphones);
    CHECK(FormFactorToUse(-1, audiodevice::DisplayDigital) == audiodevice::DisplayDigital);
    CHECK(FormFactorToUse(-1, -1) == audiodevice::Unknown);
    CHECK(!PausesOnLoss(true, true, FormFactorToUse(-1, audiodevice::DisplayDigital)));

    // What pauses: headphones, a headset, speakers, an unknown output; not a screen or a digital out
    // (they go when the screen sleeps).
    for (int f : {audiodevice::Speakers, audiodevice::LineLevel, audiodevice::Headphones, audiodevice::Headset,
                  audiodevice::Unknown, audiodevice::RemoteNetwork})
        CHECK(PausesOnLoss(true, true, f));
    for (int f : {audiodevice::Spdif, audiodevice::DisplayDigital, audiodevice::UnknownDigital})
        CHECK(!PausesOnLoss(true, true, f));
    CHECK(!PausesOnLoss(false, true, audiodevice::Headphones));  // the setting is off
    CHECK(!PausesOnLoss(true, false, audiodevice::Headphones));  // no file open: nothing to keep paused
}

void TestReconnectPolicy() {
    using app::stability::kReconnectFreshMs;
    using app::stability::kReconnectTries;
    using app::stability::ReconnectsAfterCut;
    using app::stability::ReconnectWaitMs;

    // 1, 2, 4, 8 and 16 seconds, then no more.
    CHECK(ReconnectWaitMs(0) == 1000);
    CHECK(ReconnectWaitMs(1) == 2000);
    CHECK(ReconnectWaitMs(2) == 4000);
    CHECK(ReconnectWaitMs(3) == 8000);
    CHECK(ReconnectWaitMs(4) == 16000);
    CHECK(ReconnectWaitMs(kReconnectTries - 1) == 16000);  // the last try
    CHECK(ReconnectWaitMs(kReconnectTries) == -1);
    CHECK(ReconnectWaitMs(99) == -1);
    CHECK(ReconnectWaitMs(-1) == -1);

    // A stream that played for over a minute before it was cut is a new outage; one that was cut again soon after
    // it came back is the same one, so a station that flaps does not get endless fresh starts.
    CHECK(ReconnectsAfterCut(3, kReconnectFreshMs + 1) == 0);
    CHECK(ReconnectsAfterCut(3, kReconnectFreshMs) == 3);
    CHECK(ReconnectsAfterCut(3, 5000) == 3);
    CHECK(ReconnectsAfterCut(0, 5000) == 0);
}

void TestSafeStart() {
    using app::stability::DecideStart;
    using app::stability::ParseStartCount;
    using app::stability::StartMode;

    // A first start, and one after a single failed start, stay normal: a crash can be bad luck.
    CHECK(DecideStart(0, false) == StartMode::Normal);
    CHECK(DecideStart(1, false) == StartMode::Normal);
    // Two starts in a row that never got as far as a window: the next is safe, and stays safe while they fail.
    CHECK(DecideStart(2, false) == StartMode::Safe);
    CHECK(DecideStart(3, false) == StartMode::Safe);
    CHECK(DecideStart(100, false) == StartMode::Safe);
    // --safe asks for it at once.
    CHECK(DecideStart(0, true) == StartMode::Safe);

    // The marker file: a small decimal, anything else counts as no failures.
    CHECK(ParseStartCount("") == 0);
    CHECK(ParseStartCount("0") == 0);
    CHECK(ParseStartCount("1") == 1);
    CHECK(ParseStartCount("2") == 2);
    CHECK(ParseStartCount("12") == 12);
    CHECK(ParseStartCount("2\r\n") == 2);
    CHECK(ParseStartCount("abc") == 0);
    CHECK(ParseStartCount("-3") == 0);
    CHECK(ParseStartCount("99999999999999999999") == 0);  // too long to be one of ours
    CHECK(ParseStartCount(std::string_view("\0\0\0\0", 4)) == 0);
    CHECK(ParseStartCount("3x") == 3);  // a torn write still says how many
}
