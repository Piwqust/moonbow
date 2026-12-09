// Tests of src/video/DisplayColor: the screen's EDID, gamut maths, the display profile and what is
// decided for a screen and a file. Included by core_tests.cpp, inside its anonymous namespace.
//
// The two EDIDs are those of the monitors the code was built on (LG UltraGear 27GP850, Gigabyte
// MO32U2), read from the registry, with the serial numbers blanked and the checksum fixed. Their
// numbers were checked against tools/dev/display-report.py, a separate EDID parser.

const char kEdidLg[] =
    "00ffffffffffff001e6d7f5b00000000031f0104b53c22789f8cb5af4f43ab26"
    "0e5054254b007140818081c0a9c0b300d1c08100d1cf09ec00a0a0a067503020"
    "3a0055502100001a000000fd0030901ee63c000a202020202020000000fc004c"
    "4720554c545241474541520a000000ff0053455249414c2d424c414e4b0a019e"
    "02031a7123090607e305c000e606050160592846100403011f136fc200a0a0a0"
    "555030203a0055502100001a565e00a0a0a029503020350055502100001a5aa0"
    "00a0a0a0465030203a0055502100000000000000000000000000000000000000"
    "00000000000000000000000000000000000000000000000000000000000000da";

const char kEdidMo32u2[] =
    "00ffffffffffff001c5417320000000014230104b5462878fb0ad5af4e3eb524"
    "0e5054bfef80714f81c08100814081809500a9c0b3004dd000a0f0703e803020"
    "3500bb8b2100001a565e00a0a0a0295030203500bb8b2100001a000000fd0c30"
    "f0ffffea010a202020202020000000fc004d4f333255320a2020202020200293"
    "020340f1520302040f101211131f293f405e5f60617576230907078301000074"
    "1a0000030330f000a067024f02f0000000000000e305c301e6060d01674f0200"
    "6fc200a0a0a05550302035004e4d2100001a0000000000000000000000000000"
    "00000000000000000000000000000000000000000000000000000000000000bf"
    "7012790300030164d3ac0104ff0e9f002f801f006f087e00050009002d610204"
    "ff0e9f002f801f006f08ca0005000900cf9c0104ff099f002f801f009f05b200"
    "02000400e9ec00047f079f002f801f003704860002000400f57e0304ff0edf00"
    "2f801f006f08bc00020004000000000000000000000000000000000000006b90";

std::vector<uint8_t> UnhexEdid(const char* hex) {
    std::vector<uint8_t> out;
    for (size_t i = 0; hex[i] && hex[i + 1]; i += 2) out.push_back(static_cast<uint8_t>(std::strtoul(std::string(hex + i, 2).c_str(), nullptr, 16)));
    return out;
}

bool NearTo(double a, double b, double eps) {
    return std::abs(a - b) <= eps;
}

displaycolor::Edid LgEdid() {
    const std::vector<uint8_t> raw = UnhexEdid(kEdidLg);
    return displaycolor::ParseEdid(raw.data(), raw.size());
}

displaycolor::Edid Mo32u2Edid() {
    const std::vector<uint8_t> raw = UnhexEdid(kEdidMo32u2);
    return displaycolor::ParseEdid(raw.data(), raw.size());
}

void TestEdid() {
    const displaycolor::Edid lg = LgEdid();
    CHECK(lg.valid);
    CHECK(lg.maker == "GSM" && lg.product == 0x5B7F);
    CHECK(lg.name == "LG ULTRAGEAR");
    CHECK(lg.year == 2021);
    CHECK(lg.bitsPerChannel == 10);
    CHECK(NearTo(lg.gamma, 2.2, 1e-9));
    CHECK(NearTo(lg.gamut.r.x, 0.6855, 1e-4) && NearTo(lg.gamut.r.y, 0.3086, 1e-4));
    CHECK(NearTo(lg.gamut.g.x, 0.2646, 1e-4) && NearTo(lg.gamut.g.y, 0.6680, 1e-4));
    CHECK(NearTo(lg.gamut.b.x, 0.1504, 1e-4) && NearTo(lg.gamut.b.y, 0.0576, 1e-4));
    CHECK(NearTo(lg.gamut.w.x, 0.3135, 1e-4) && NearTo(lg.gamut.w.y, 0.3291, 1e-4));
    CHECK(lg.pq && !lg.hlg && lg.bt2020);
    CHECK(NearTo(lg.maxNits, 400.0, 0.1) && NearTo(lg.maxAverageNits, 343.7, 0.1) && NearTo(lg.minNits, 0.0984, 1e-4));

    const displaycolor::Edid mo = Mo32u2Edid();  // three blocks: base, CTA-861 and DisplayID
    CHECK(mo.valid);
    CHECK(mo.maker == "GBT" && mo.product == 0x3217 && mo.name == "MO32U2" && mo.year == 2025);
    CHECK(NearTo(mo.gamut.r.x, 0.6836, 1e-4) && NearTo(mo.gamut.g.y, 0.7090, 1e-4) && NearTo(mo.gamut.b.y, 0.0557, 1e-4));
    CHECK(mo.pq && mo.hlg && mo.bt2020);
    CHECK(NearTo(mo.maxNits, 465.5, 0.1) && NearTo(mo.maxAverageNits, 276.8, 0.1) && NearTo(mo.minNits, 0.00029, 1e-5));

    // Not an EDID, too short, or cut anywhere: no crash, no reading past the end.
    const uint8_t junk[128] = {};
    CHECK(!displaycolor::ParseEdid(junk, sizeof(junk)).valid);
    CHECK(!displaycolor::ParseEdid(nullptr, 0).valid);
    const std::vector<uint8_t> raw = UnhexEdid(kEdidMo32u2);
    for (size_t n = 0; n <= raw.size(); ++n) {
        const displaycolor::Edid e = displaycolor::ParseEdid(raw.data(), n);
        CHECK(e.valid == (n >= 128));
    }
    // A screen that leaves its primaries at zero has no gamut, not a broken one.
    std::vector<uint8_t> zero = UnhexEdid(kEdidLg);
    std::fill(zero.begin() + 25, zero.begin() + 35, uint8_t{0});
    CHECK(!displaycolor::ParseEdid(zero.data(), zero.size()).gamut.Known());
}

void TestGamut() {
    using namespace displaycolor;
    const Gamut lg = LgEdid().gamut, mo = Mo32u2Edid().gamut;
    CHECK(NearTo(Area(kSrgb), 0.11205, 1e-5));
    CHECK(NearTo(Coverage(kSrgb, kSrgb), 1.0, 1e-9));
    // The coverage numbers of tools/dev/display-report.py (an independent implementation).
    CHECK(NearTo(Coverage(lg, kSrgb), 1.0, 1e-3) && NearTo(Coverage(lg, kDciP3), 0.9512, 1e-3) && NearTo(Coverage(lg, kBt2020), 0.7032, 1e-3));
    CHECK(NearTo(Coverage(mo, kDciP3), 0.9837, 1e-3) && NearTo(Coverage(mo, kBt2020), 0.7735, 1e-3));
    CHECK(NearTo(Area(lg) / Area(kSrgb), 1.330, 2e-3));
    CHECK(IsWide(lg) && IsWide(mo) && IsWide(kDciP3) && IsWide(kBt2020));
    CHECK(!IsWide(kSrgb));
    CHECK(!IsWide(Gamut{}));  // unknown is not wide
    CHECK(Coverage(Gamut{}, kSrgb) == 0);
    // A typical "sRGB" panel: a few percent off sRGB on either side is not wide.
    const Gamut near_srgb{{0.642, 0.332}, {0.298, 0.598}, {0.152, 0.062}, {0.3127, 0.3290}};
    CHECK(!IsWide(near_srgb));
}

// The big-endian field of an ICC profile.
uint32_t IccU32(const std::vector<uint8_t>& b, size_t at) {
    return (uint32_t(b[at]) << 24) | (uint32_t(b[at + 1]) << 16) | (uint32_t(b[at + 2]) << 8) | b[at + 3];
}

// The XYZ tag with this signature as three numbers.
std::array<double, 3> IccXyz(const std::vector<uint8_t>& b, const char* sig) {
    const uint32_t count = IccU32(b, 128);
    for (uint32_t i = 0; i < count; ++i) {
        const size_t e = 132 + 12 * i;
        if (std::memcmp(&b[e], sig, 4) != 0) continue;
        const size_t at = IccU32(b, e + 4);
        std::array<double, 3> v{};
        for (int k = 0; k < 3; ++k) v[k] = static_cast<int32_t>(IccU32(b, at + 8 + 4 * k)) / 65536.0;
        return v;
    }
    return {};
}

void TestScreenProfile() {
    using namespace displaycolor;
    const std::vector<uint8_t> p = MakeProfile(kSrgb, Curve::Srgb, "sRGB test");
    CHECK(p.size() > 128 && IccU32(p, 0) == p.size());
    CHECK(std::memcmp(&p[36], "acsp", 4) == 0 && std::memcmp(&p[12], "mntr", 4) == 0 && std::memcmp(&p[16], "RGB ", 4) == 0 && std::memcmp(&p[20], "XYZ ", 4) == 0);
    CHECK(IccU32(p, 8) == 0x02400000 && IccU32(p, 128) == 9);
    // The sRGB colorants of the published Bradford D50 table (Lindbloom): this is the stock sRGB profile's matrix.
    const auto r = IccXyz(p, "rXYZ"), g = IccXyz(p, "gXYZ"), b = IccXyz(p, "bXYZ"), w = IccXyz(p, "wtpt");
    CHECK(NearTo(r[0], 0.4361, 5e-4) && NearTo(r[1], 0.2225, 5e-4) && NearTo(r[2], 0.0139, 5e-4));
    CHECK(NearTo(g[0], 0.3851, 5e-4) && NearTo(g[1], 0.7169, 5e-4) && NearTo(g[2], 0.0971, 5e-4));
    CHECK(NearTo(b[0], 0.1431, 5e-4) && NearTo(b[1], 0.0606, 5e-4) && NearTo(b[2], 0.7141, 5e-4));
    CHECK(NearTo(w[0], 0.9642, 1e-4) && NearTo(w[1], 1.0, 1e-4) && NearTo(w[2], 0.8249, 1e-4));
    // The three channels add up to the white point (the profile's relative colorimetry).
    CHECK(NearTo(r[0] + g[0] + b[0], w[0], 2e-4) && NearTo(r[1] + g[1] + b[1], w[1], 2e-4) && NearTo(r[2] + g[2] + b[2], w[2], 2e-4));

    // The LG's own primaries: numbers of an independent numpy implementation (Bradford, EDID xy).
    const std::vector<uint8_t> lg = MakeProfile(LgEdid().gamut, Curve::Gamma24, "LG");
    const auto lr = IccXyz(lg, "rXYZ"), lgr = IccXyz(lg, "gXYZ"), lb = IccXyz(lg, "bXYZ");
    CHECK(NearTo(lr[0], 0.50546, 2e-4) && NearTo(lr[1], 0.22715, 2e-4) && NearTo(lr[2], 0.00192, 2e-4));
    CHECK(NearTo(lgr[0], 0.30649, 2e-4) && NearTo(lgr[1], 0.71155, 2e-4) && NearTo(lgr[2], 0.06216, 2e-4));
    CHECK(NearTo(lb[0], 0.15224, 2e-4) && NearTo(lb[1], 0.06131, 2e-4) && NearTo(lb[2], 0.76082, 2e-4));

    // The curve: a 1024-point table of the EOTF, shared by the three channels.
    const uint32_t count = IccU32(lg, 128);
    size_t rOff = 0, gOff = 1, bOff = 2;
    for (uint32_t i = 0; i < count; ++i) {
        const size_t e = 132 + 12 * i;
        if (std::memcmp(&lg[e], "rTRC", 4) == 0) rOff = IccU32(lg, e + 4);
        if (std::memcmp(&lg[e], "gTRC", 4) == 0) gOff = IccU32(lg, e + 4);
        if (std::memcmp(&lg[e], "bTRC", 4) == 0) bOff = IccU32(lg, e + 4);
    }
    CHECK(rOff == gOff && gOff == bOff && rOff + 12 + 2 * 1024 <= lg.size());
    CHECK(std::memcmp(&lg[rOff], "curv", 4) == 0 && IccU32(lg, rOff + 8) == 1024);
    auto at = [&](int i) { return ((lg[rOff + 12 + 2 * i] << 8) | lg[rOff + 13 + 2 * i]) / 65535.0; };
    CHECK(at(0) == 0.0 && at(1023) == 1.0);
    CHECK(NearTo(at(512), std::pow(512 / 1023.0, 2.4), 2e-5));
    const std::vector<uint8_t> srgb = MakeProfile(kSrgb, Curve::Srgb, "x");
    CHECK(srgb != MakeProfile(kSrgb, Curve::Gamma22, "x"));
    CHECK(NearTo(CurveEotf(Curve::Srgb, 0.5), 0.21404, 1e-4) && NearTo(CurveEotf(Curve::Gamma22, 0.5), std::pow(0.5, 2.2), 1e-12));
    CHECK(NearTo(CurveEotf(Curve::Srgb, 0.02), 0.02 / 12.92, 1e-12));  // the linear toe
    CHECK(CurveEotf(Curve::Gamma24, -1) == 0 && CurveEotf(Curve::Gamma24, 2) == 1);

    // The same gamut and curve are the same file, so a cache by name is right.
    CHECK(MakeProfile(LgEdid().gamut, Curve::Gamma24, "LG") == lg);
    CHECK(ProfileKey(LgEdid().gamut, Curve::Gamma24) == ProfileKey(LgEdid().gamut, Curve::Gamma24));
    CHECK(ProfileKey(LgEdid().gamut, Curve::Gamma24) != ProfileKey(LgEdid().gamut, Curve::Srgb));
    CHECK(ProfileKey(LgEdid().gamut, Curve::Gamma24) != ProfileKey(Mo32u2Edid().gamut, Curve::Gamma24));
}

void TestProfileDescription() {
    using namespace displaycolor;
    const std::vector<uint8_t> p = MakeProfile(kSrgb, Curve::Srgb, "Moonbow test screen");
    CHECK(ProfileDescription(p.data(), p.size()) == "Moonbow test screen");
    CHECK(ProfileDescription(p.data(), 100).empty());  // not even a tag table
    for (size_t n = 0; n <= p.size(); n += 5) ProfileDescription(p.data(), n);  // cut anywhere: no read past the end
    CHECK(ProfileDescription(nullptr, 0).empty());
    const uint8_t junk[200] = {};
    CHECK(ProfileDescription(junk, sizeof(junk)).empty());

    // Windows' stock profile is not a profile of the screen; any other one is.
    const std::vector<uint8_t> stock = MakeProfile(kSrgb, Curve::Srgb, "sRGB IEC61966-2.1");
    CHECK(IsStockSrgbProfile(ProfileDescription(stock.data(), stock.size())));
    CHECK(!IsStockSrgbProfile("HDR Calibrated Profile 14-Nov-26 9508"));
    CHECK(!IsStockSrgbProfile("LG ULTRAGEAR (DisplayCAL)"));
    CHECK(!IsStockSrgbProfile(""));

    // A version 4 profile writes the description as UTF-16 ('mluc'): a hand-made one with the tag table at 128.
    std::vector<uint8_t> v4(128, 0);
    std::memcpy(&v4[36], "acsp", 4);
    auto put32 = [&v4](uint32_t v) {
        for (int s = 24; s >= 0; s -= 8) v4.push_back(static_cast<uint8_t>(v >> s));
    };
    const char16_t text[] = u"Calibrated";  // 10 characters
    put32(1);
    v4.insert(v4.end(), {'d', 'e', 's', 'c'});
    put32(144);
    put32(28 + 20);
    v4.insert(v4.end(), {'m', 'l', 'u', 'c'});
    put32(0);
    put32(1);   // records
    put32(12);  // record size
    v4.insert(v4.end(), {'e', 'n', 'U', 'S'});
    put32(20);  // length in bytes
    put32(28);  // offset from the start of the tag
    for (int i = 0; i < 10; ++i) {
        v4.push_back(static_cast<uint8_t>(text[i] >> 8));
        v4.push_back(static_cast<uint8_t>(text[i]));
    }
    CHECK(ProfileDescription(v4.data(), v4.size()) == "Calibrated");
}

void TestPixelFormats() {
    using namespace displaycolor;
    struct Row {
        const char* name;
        int bits;
        const char* sub;
    };
    const Row rows[] = {{"yuv420p", 8, "4:2:0"},   {"yuv420p10", 10, "4:2:0"}, {"yuv420p10le", 10, "4:2:0"},
                        {"yuv422p10", 10, "4:2:2"}, {"yuv444p12", 12, "4:4:4"},  {"yuvj420p", 8, "4:2:0"},
                        {"nv12", 8, "4:2:0"},       {"p010", 10, "4:2:0"},       {"gbrp10", 10, "4:4:4"},
                        {"rgb24", 8, "4:4:4"},      {"bgr0", 8, "4:4:4"},        {"d3d11", 0, ""},
                        {"", 0, ""},                {"yuv420", 8, "4:2:0"},      {"gray10", 10, ""}};
    for (const Row& r : rows) {
        CHECK_MSG(BitDepth(r.name) == r.bits, "%s: %d", r.name, BitDepth(r.name));
        CHECK_MSG(Subsampling(r.name) == r.sub, "%s: %s", r.name, Subsampling(r.name).c_str());
    }
}

// --- what is decided ---------------------------------------------------------------------------------

displaycolor::Screen LgScreen() {  // wide gamut, an 8-bit link, Windows does not manage colour, the stock profile
    displaycolor::Screen s;
    s.name = "LG ULTRAGEAR";
    s.gamut = LgEdid().gamut;
    s.bits = 8;
    s.peakNits = 400;
    return s;
}

displaycolor::Screen OledScreen() {  // wide gamut, a 10-bit link, Windows' automatic colour management is on
    displaycolor::Screen s;
    s.name = "MO32U2";
    s.gamut = Mo32u2Edid().gamut;
    s.bits = 10;
    s.managed = true;
    s.hdrSupported = true;
    s.peakNits = 465;
    return s;
}

displaycolor::Clip Sdr709() {
    displaycolor::Clip c;
    c.video = true;
    c.matrix = c.primaries = "bt.709";
    c.gamma = "bt.1886";
    c.levels = "limited";
    c.width = 1920;
    c.height = 1080;
    return c;
}

displaycolor::Clip Hdr10() {
    displaycolor::Clip c = Sdr709();
    c.matrix = "bt.2020-ncl";
    c.primaries = "bt.2020";
    c.gamma = "pq";
    c.maxLuma = 1000;
    c.maxCll = 1000;
    return c;
}

void TestDecideWideScreen() {
    using namespace displaycolor;
    // A wide screen that Windows leaves alone: sRGB video is converted to the screen's gamut by a profile
    // built from its primaries, with the curve that keeps the video's own grays (2.4 for BT.1886).
    const Plan p = Decide(LgScreen(), Sdr709(), {});
    CHECK(p.route == Route::ScreenProfile && p.UsesProfile());
    CHECK(NearTo(p.built.r.x, LgEdid().gamut.r.x, 1e-12) && p.builtCurve == Curve::Gamma24);
    CHECK(p.gamutMapping == "clip" && p.iccIntent == "1");  // narrow SDR: what fits stays, the rest is clipped
    CHECK(!p.targetPrim && !p.targetTrc);       // the profile takes precedence over those
    CHECK(p.ditherDepth == "8");                // the link is eight bits
    CHECK(!p.toneMapped);

    // HDR on this screen is tone-mapped to SDR first, then converted the same way; its wide gamut is fitted, not clipped.
    const Plan h = Decide(LgScreen(), Hdr10(), {});
    CHECK(h.route == Route::ScreenProfile && h.toneMapped && h.gamutMapping == "relative");

    // Which sources count as narrow: BT.709 and both SD standards clip, BT.2020 SDR is fitted.
    Clip pal = Sdr709();
    pal.matrix = "bt.601";
    pal.primaries = "bt.601-625";
    CHECK(Decide(LgScreen(), pal, {}).gamutMapping == "clip");
    Clip ntsc = pal;
    ntsc.primaries = "bt.601-525";
    CHECK(Decide(LgScreen(), ntsc, {}).gamutMapping == "clip");
    Clip uhd = Sdr709();
    uhd.primaries = "bt.2020";
    CHECK(Decide(LgScreen(), uhd, {}).gamutMapping == "relative");

    // The curve the user picks goes into the profile.
    Choice srgb;
    srgb.gamma = Choice::Gamma::Srgb;
    CHECK(Decide(LgScreen(), Sdr709(), srgb).builtCurve == Curve::Srgb);
    Choice g22;
    g22.gamma = Choice::Gamma::G22;
    CHECK(Decide(LgScreen(), Sdr709(), g22).builtCurve == Curve::Gamma22);

    // An intent outside 0..3 is not passed on.
    Choice odd;
    odd.intent = 9;
    CHECK(Decide(LgScreen(), Sdr709(), odd).iccIntent == "3");
}

// The trap: when Windows converts SDR to the screen itself, a profile of ours on top would fix the
// colour twice.
void TestDecideWindowsManaged() {
    using namespace displaycolor;
    const Plan p = Decide(OledScreen(), Sdr709(), {});
    CHECK(p.route == Route::WindowsManaged);
    CHECK(!p.UsesProfile() && p.profileFile.empty());
    CHECK(p.gamutMapping == "clip" && !p.iccIntent);  // BT.709 and SD fit: clipped, not remapped
    CHECK(p.targetPrim == "bt.709");  // honest sRGB: SD primaries are still converted to it
    Clip wide = Sdr709();
    wide.primaries = "bt.2020";
    CHECK(!Decide(OledScreen(), wide, {}).gamutMapping && !Decide(OledScreen(), Hdr10(), {}).gamutMapping);  // mpv's own fitting
    CHECK(!p.targetTrc);              // the grays stay as the video has them
    CHECK(!p.ditherDepth);            // a 10-bit link

    // Still so with a wide gamut, an HDR file, and a measured profile that Windows has for the screen.
    Screen s = OledScreen();
    s.profile = "C:\\Windows\\System32\\spool\\drivers\\color\\measured.icc";
    CHECK(Decide(s, Hdr10(), {}).route == Route::WindowsManaged);
    CHECK(!Decide(s, Hdr10(), {}).UsesProfile());
    CHECK(Decide(s, Hdr10(), {}).toneMapped);

    // The user's choices are still theirs: "Standard sRGB" is plain; an explicit file is used.
    Choice plain;
    plain.mode = Choice::Mode::Srgb;
    CHECK(Decide(OledScreen(), Sdr709(), plain).route == Route::Plain);
    Choice file;
    file.mode = Choice::Mode::Profile;
    file.profile = "C:\\my.icc";
    const Plan f = Decide(OledScreen(), Sdr709(), file);
    CHECK(f.route == Route::UserProfile && f.profileFile == "C:\\my.icc");
}

void TestDecideHdrScreen() {
    using namespace displaycolor;
    // Windows HDR on: nothing is added, whatever the file or the choice; mpv reads the screen's peak and the
    // SDR white from Windows.
    Screen s = LgScreen();
    s.hdrOn = true;
    s.hdrSupported = true;
    s.sdrWhiteNits = 200;
    for (const Clip& c : {Sdr709(), Hdr10()}) {
        const Plan p = Decide(s, c, {});
        CHECK(p.route == Route::Hdr && !p.UsesProfile() && !p.targetPrim && !p.targetTrc && !p.gamutMapping && !p.toneMapped);
        CHECK(!p.ditherDepth);
    }
    Choice file;
    file.mode = Choice::Mode::Profile;
    file.profile = "C:\\my.icc";
    CHECK(Decide(s, Sdr709(), file).route == Route::Hdr);
}

void TestDecideChoices() {
    using namespace displaycolor;
    // "Standard sRGB" on a wide screen: nothing is converted.
    Choice plain;
    plain.mode = Choice::Mode::Srgb;
    const Plan p = Decide(LgScreen(), Sdr709(), plain);
    CHECK(p.route == Route::Plain && !p.UsesProfile() && p.targetPrim == "bt.709");

    // A profile of the user's own: its file, the intent, and no curve of ours.
    Choice file;
    file.mode = Choice::Mode::Profile;
    file.profile = "C:\\my.icc";
    file.intent = 0;
    file.gamma = Choice::Gamma::G22;
    const Plan u = Decide(LgScreen(), Sdr709(), file);
    CHECK(u.route == Route::UserProfile && u.profileFile == "C:\\my.icc" && u.iccIntent == "0" && !u.targetTrc);

    // "By the screen's profile" without a file: the one Windows has for the screen; none, then plain.
    Choice screenProfile;
    screenProfile.mode = Choice::Mode::Profile;
    Screen s = LgScreen();
    CHECK(Decide(s, Sdr709(), screenProfile).route == Route::Plain);
    s.profile = "C:\\Windows\\measured.icc";
    const Plan w = Decide(s, Sdr709(), screenProfile);
    CHECK(w.route == Route::UserProfile && w.profileFile == s.profile);

    // Automatic: the profile Windows has for an unmanaged screen is used instead of a guess from the EDID.
    const Plan a = Decide(s, Sdr709(), {});
    CHECK(a.route == Route::UserProfile && a.profileFile == s.profile);

    // The grays: a curve other than "as the video" goes to mpv as the display's curve when no profile does it.
    Choice srgb;
    srgb.gamma = Choice::Gamma::Srgb;
    CHECK(Decide(OledScreen(), Sdr709(), srgb).targetTrc == "srgb");
    Choice g24;
    g24.gamma = Choice::Gamma::G24;
    CHECK(Decide(OledScreen(), Sdr709(), g24).targetTrc == "gamma2.4");
    Choice g22;
    g22.gamma = Choice::Gamma::G22;
    CHECK(Decide(OledScreen(), Sdr709(), g22).targetTrc == "gamma2.2");
    CHECK(!Decide(OledScreen(), Sdr709(), {}).targetTrc);

    // A screen that is not wide, or whose gamut is unknown, gets nothing but the BT.709 container.
    Screen plainScreen = LgScreen();
    plainScreen.gamut = kSrgb;
    CHECK(Decide(plainScreen, Sdr709(), {}).route == Route::Plain);
    plainScreen.gamut = {};
    CHECK(Decide(plainScreen, Sdr709(), {}).route == Route::Plain);
    CHECK(Decide(plainScreen, Sdr709(), {}).targetPrim == "bt.709");

    // Nothing playing: no plan.
    CHECK(Decide(LgScreen(), Clip{}, {}).route == Route::None);
}

void TestClipFacts() {
    using namespace displaycolor;
    Clip c = Sdr709();
    CHECK(!c.Hdr() && c.Marked() == 0);
    c.markedMatrix = c.markedGamma = true;
    CHECK(c.Marked() == 2);
    CHECK(Hdr10().Hdr());
    Clip hlg = Hdr10();
    hlg.gamma = "hlg";
    CHECK(hlg.Hdr());
    hlg.gamma = "gamma2.8";
    CHECK(!hlg.Hdr());
}
