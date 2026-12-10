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
