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
    using audiodevice::IsTheOutput;
    using audiodevice::PausesOnLoss;

    // The default device is the output; another device going away is none of our business.
    CHECK(IsTheOutput(L"A", L"", L"A", L"", 0));
    CHECK(!IsTheOutput(L"B", L"", L"A", L"", 0));
    CHECK(!IsTheOutput(L"", L"", L"", L"", 0));  // an empty id is never anything
    // Windows may tell the new default before the old one's loss: the previous default counts for a moment.
    CHECK(IsTheOutput(L"A", L"", L"B", L"A", 500));
    CHECK(IsTheOutput(L"A", L"", L"B", L"A", audiodevice::kOrderSlackMs - 1));
    CHECK(!IsTheOutput(L"A", L"", L"B", L"A", audiodevice::kOrderSlackMs));  // later: the person switched away from it
    CHECK(!IsTheOutput(L"A", L"", L"B", L"", 0));
    // A device chosen in audio.device is the output whatever the default is.
    CHECK(IsTheOutput(L"P", L"P", L"A", L"", 0));
    CHECK(!IsTheOutput(L"A", L"P", L"A", L"", 0));

    // What pauses: headphones, a headset, speakers, an unknown output; not a screen or a digital out
    // (they go when the screen sleeps).
    for (int f : {audiodevice::Speakers, audiodevice::LineLevel, audiodevice::Headphones, audiodevice::Headset,
                  audiodevice::Unknown, audiodevice::RemoteNetwork})
        CHECK(PausesOnLoss(true, true, f));
    for (int f : {audiodevice::Spdif, audiodevice::DisplayDigital, audiodevice::UnknownDigital})
        CHECK(!PausesOnLoss(true, true, f));
    CHECK(!PausesOnLoss(false, true, audiodevice::Headphones));  // the setting is off
    CHECK(!PausesOnLoss(true, false, audiodevice::Headphones));  // nothing plays: nothing to pause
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
