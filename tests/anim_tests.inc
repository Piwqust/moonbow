// Tests of src/anim: what animation files are packed in, the frames as video, and rlottie itself. Nothing here starts
// the browser (src/anim/WebFrames.cpp). Included by core_tests.cpp, inside its anonymous namespace.

std::string FromHex(std::string_view hex) {
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) out += static_cast<char>(std::stoi(std::string(hex.substr(i, 2)), nullptr, 16));
    return out;
}

// A red square of 60 in the middle of 100 x 100, 30 frames at 30 a second, as a sticker (gzip).
const char kStickerHex[] =
    "1f8b080000000000020a7592dfaec2200cc6dfa5d7c4303df38257315ce0fee8327584124fccc2bb9fb623c76c62b2adf0f56bf9956c"
    "862718a877f56e0f0afa00e6a0150c1e0c85c92fdb5f3095a678cdf171a79a48feb66dc5e810bb88604e56c1cdbdbac0ebf93f3d3c28"
    "560ae20bcc4f2e472ac720f248ee1926fe38f18f724e5210561a2b7ea59c6aade8d196326e9d2175d171adf300f9b589cb2649e1d5f9"
    "6ea1664ab804e21be25b080dcf2bbc9b8e47ad8e7292ff20b0c51964fe0049e5d6fd8d5a371b4cc6571537f87231556ed4bf1b45862e"
    "53b8a25abe9b32750903c70f1bba8d946c06bd002f37bf1646d99eef6cb5e90f4b1bb7098f020000";
// A .lottie of two animations whose first has an image beside it (deflated).
const char kDotLottieHex[] =
    "504b03041400000008000000215c951405da260000002a0000000d0000006d616e69666573742e6a736f6eab564acccbcc4d2cc9cccf"
    "2b56b28aae56ca4c51b2522a29cf57aad58172f2f352956a636b01504b03041400000008000000215c27453d950f0000000d00000013"
    "000000616e696d6174696f6e732f6f6e652e6a736f6eab56ca49ac4c2d2a56b28a8ead0500504b03041400000008000000215cb6c167"
    "6f590000007300000013000000616e696d6174696f6e732f74776f2e6a736f6e258c4b0a80300c44ef32ebe00777b98a745130d6829f"
    "d22a22a57737a59bbc4c32bc8c3582a781e00358712946c2ab53d3d66053923b81e70cbf80e1d11aad4078eaedb04e52af1f35c076e1"
    "74ba8b4a8b21ecf693580da6fc504b03041400000008000000215cbba48cd3110000000f0000000c000000696d616765732f612e706e"
    "67eb0cf07357c8cb2f51284a4dccc9a90400504b010214001400000008000000215c951405da260000002a0000000d00000000000000"
    "000000008001000000006d616e69666573742e6a736f6e504b010214001400000008000000215c27453d950f0000000d000000130000"
    "000000000000000000800151000000616e696d6174696f6e732f6f6e652e6a736f6e504b010214001400000008000000215cb6c1676f"
    "5900000073000000130000000000000000000000800191000000616e696d6174696f6e732f74776f2e6a736f6e504b01021400140000"
    "0008000000215cbba48cd3110000000f0000000c000000000000000000000080011b010000696d616765732f612e706e67504b050600"
    "00000004000400f7000000560100000000";

void TestAnimationUnpack() {
    const std::string sticker = FromHex(kStickerHex);
    std::string text;
    CHECK(anim::Gunzip(sticker, &text) && text.size() == 655 && anim::LooksLikeLottie(text));
    for (size_t n = 0; n < sticker.size(); n += 7) CHECK(!anim::Gunzip(std::string_view(sticker).substr(0, n), &text));
    std::string liar = sticker;
    liar[liar.size() - 1] = '\x7F';  // claims 2 GB
    CHECK(!anim::Gunzip(liar, &text));
    CHECK(!anim::Gunzip("not gzip at all, but long enough", &text));

    const std::string zip = FromHex(kDotLottieHex);
    anim::ZipFiles files;
    CHECK(anim::Unzip(zip, &files) && files.size() == 4 && files[0].first == "manifest.json");
    const auto doc = json::Parse(anim::FromDotLottie(files));
    CHECK(doc && (*doc->Find("assets"))[0].GetString("p") == "data:image/png;base64,iVBORyBub3QgcmVhbGx5");
    CHECK(doc && (*doc->Find("assets"))[0].GetInt("e") == 1);
    for (size_t n = 0; n < zip.size(); n += 11) anim::Unzip(std::string_view(zip).substr(0, n), &files);  // no crash
    for (size_t n = 0; n < zip.size(); ++n) {
        std::string broken = zip;
        broken[n] = static_cast<char>(broken[n] ^ 0xFF);
        anim::Unzip(broken, &files);
    }

    // An image's name stays in the animation's folder.
    auto outside = json::Parse(R"({"assets":[{"p":"..\\..\\a.png"},{"p":"\\\\server\\a.png"},{"u":"C:/","p":"a.png"},{"u":"/x/","p":"a.png"},{"p":"b.png"}]})");
    std::string asked;
    CHECK(outside.has_value());
    if (outside) anim::InlineImages(*outside, [&](const std::string& name) { return asked += name, std::string(); });
    CHECK(asked == "b.png");

    CHECK(!anim::LooksLikeLottie(R"({"name":"package","layers":[]})") && !anim::LooksLikeLottie("") && !anim::LooksLikeLottie("[1]"));
    const auto unfolds = [](const std::string& s) {
        const auto v = json::Parse(s);
        return v && anim::Unfolds(*v);
    };
    CHECK(unfolds(R"({"layers":[{"refId":"a"},{"refId":"a"}],"assets":[{"id":"a","layers":[{},{"refId":"none"}]}]})"));
    CHECK(!unfolds(R"({"layers":[{"refId":"a"}],"assets":[{"id":"a","layers":[{"refId":"b"}]},{"id":"b","layers":[{"refId":"a"}]}]})"));
    std::string bomb = R"({"layers":[{"refId":"9"}],"assets":[{"id":"0","layers":[{}]})";
    for (char c = '1'; c <= '9'; ++c) {
        const std::string inner = std::string(R"({"refId":")") + static_cast<char>(c - 1) + R"("})";
        bomb += std::string(R"(,{"id":")") + c + R"(","layers":[)" + inner + "," + inner + "," + inner + "," + inner + "]}";
    }
    CHECK(!unfolds(bomb + "]}"));
    const auto needs = [](const char* s) {
        const auto v = json::Parse(s);
        return v && anim::NeedsLottieWeb(*v);
    };
    CHECK(needs(R"({"layers":[{"ty":5,"t":{"d":{}}}]})") && needs(R"({"layers":[{"ks":{"r":{"a":0,"k":0,"x":"var $bm_rt;"}}}]})"));
    CHECK(needs(R"({"layers":[{"ty":4,"ef":[{"ty":21}]}]})"));
    CHECK(!needs(R"({"layers":[{"ty":4,"ef":[],"ks":{"p":{"k":[{"i":{"x":0.5,"y":1},"t":5}]}}}]})"));
}

void TestAnimationPlanes() {
    // Opaque white, black and red, half-transparent green, nothing.
    const uint32_t px[] = {0xFFFFFFFF, 0xFF000000, 0xFFFF0000, 0x80008000, 0};
    uint8_t out[5 * 4];
    const auto at = [&](int plane, int i) { return static_cast<int>(out[plane * 5 + i]); };
    anim::ToPlanes(px, 5, 1, false, out);  // a small picture: BT.601
    CHECK(at(0, 0) == 255 && at(1, 0) == 128 && at(2, 0) == 128 && at(3, 0) == 255);
    CHECK(at(0, 1) == 0 && at(1, 1) == 128 && at(2, 1) == 128);
    CHECK(at(0, 2) == 76 && at(1, 2) == 85 && at(2, 2) == 255);
    CHECK(at(0, 3) == 150 && at(3, 3) == 128);  // full green again, half there
    CHECK(at(0, 4) == 0 && at(3, 4) == 0);
    anim::ToPlanes(px, 5, 1, true, out);
    CHECK(at(0, 0) == 255 && at(0, 4) == 255 && at(0, 2) == 76 && at(0, 3) == 202);
    std::vector<uint32_t> wide(1280, 0xFFFF0000);
    std::vector<uint8_t> planes(1280 * 4);
    anim::ToPlanes(wide.data(), 1280, 1, false, planes.data());  // a large one: BT.709
    CHECK(planes[0] == 54 && planes[1280] == 99 && planes[2560] == 255);

    anim::Info i;
    anim::FitSide(512, 512, 1080, &i);
    CHECK(i.w == 1080 && i.h == 1080);
    anim::FitSide(1920, 1080, 1080, &i);
    CHECK(i.w == 1920 && i.h == 1080);
    anim::FitSide(1000, 100, 1080, &i);
    CHECK(i.w == 1920 && i.h == 192);
    anim::FitSide(100, 100, 480, &i);
    CHECK(i.h == 482);

    const std::wstring sticker = L"C:\\a b\\x.TGS", film = L"C:\\a\\x.mkv";
    CHECK(anim::MpvPath(sticker) == L"anim://|" + sticker && anim::MpvPath(sticker, true, 300) == L"anim://flat300|" + sticker);
    CHECK(anim::PlainPath(anim::MpvPath(sticker, true, 300)) == sticker);
    CHECK(anim::MpvPath(film) == film && anim::PlainPath(film) == film);
    CHECK(library::IsAnimationPath(L"a.json") && library::IsAnimationPath(L"a.lottie") && library::IsAnimationPath(L"a.svg"));
    CHECK(!library::IsAnimationPath(film) && !library::IsAnimationPath(L"https://x.org/a.svg"));
    CHECK(!library::IsMediaPath(sticker));  // the library leaves them out
}

void TestAnimationOpen() {
    const std::wstring dir = MakeDir(L"anim");
    const auto write = [&](const wchar_t* name, const std::string& bytes) {
        const std::wstring path = dir + L"\\" + name;
        CHECK(json::WriteFileAtomic(path, bytes));
        return path;
    };
    const std::string gz = FromHex(kStickerHex);
    std::string text;
    anim::Gunzip(gz, &text);
    const std::atomic<bool> cancel{false};
    for (const std::wstring& path : {write(L"sticker.tgs", gz), write(L"plain.json", text), write(L"wrong name.svg", text)}) {
        const auto s = anim::Open(path, 200, false);
        CHECK(s != nullptr);
        if (!s) continue;
        const anim::Info& i = s->Get();
        CHECK(i.w == 200 && i.h == 200 && i.frames == 30 && i.fps == 30);
        std::vector<uint32_t> px(static_cast<size_t>(i.w) * static_cast<size_t>(i.h), 0x12345678);
        CHECK(s->Frame(29, px.data(), cancel) && px[100 * 200 + 100] == 0xFFFF0000 && px[0] == 0 && px[200 * 200 - 1] == 0);
    }
    CHECK(!anim::Open(write(L"package.json", R"({"name":"x","version":"1.0"})"), 200, false));
    CHECK(!anim::Open(write(L"empty.json", ""), 200, false) && !anim::Open(dir + L"\\missing.tgs", 200, false));
    CHECK(!anim::Open(write(L"cut.tgs", gz.substr(0, gz.size() / 2)), 200, false));
    CHECK(!anim::Open(write(L"zero.json", R"({"fr":0,"ip":0,"op":0,"w":0,"h":0,"layers":[]})"), 200, false));

    // As mpv reads it: the second time round comes from memory, after a jump too, and is the same.
    std::string uri = WideToUtf8(anim::MpvPath(dir + L"\\sticker.tgs", false, 120));
    mpv_stream_cb_info stream{};
    CHECK(anim::OpenStream(nullptr, uri.data(), &stream) == 0);
    if (stream.cookie) {
        const size_t size = static_cast<size_t>(stream.size_fn(stream.cookie)), frame = 6 + 120 * 120 * 4;
        CHECK((size - 1) / frame == 30);
        const auto read = [&](size_t from, size_t bytes) {
            std::string all(bytes, '\0');
            CHECK(stream.seek_fn(stream.cookie, static_cast<int64_t>(from)) == static_cast<int64_t>(from));
            size_t at = 0;
            for (int64_t n = 1; at < bytes && n > 0; at += static_cast<size_t>(std::max<int64_t>(n, 0))) n = stream.read_fn(stream.cookie, all.data() + at, bytes - at);
            CHECK(at == bytes);
            return all;
        };
        const std::string first = read(0, size);
        CHECK(first.starts_with("YUV4MPEG2 W120 H120") && first.find("FRAME", size - 2 * frame) != std::string::npos);
        CHECK(read(0, size) == first && read(0, size) == first && read(size - 5 * frame, 2 * frame) == first.substr(size - 5 * frame, 2 * frame));
        CHECK(stream.seek_fn(stream.cookie, static_cast<int64_t>(size) + 1) < 0);
        stream.close_fn(stream.cookie);
    }

    // One animation's folder lists the others, and no other .json.
    write(L"film.mkv", "x");
    std::vector<std::wstring> names;
    for (const std::wstring& f : ListSiblingMedia(dir + L"\\plain.json")) names.push_back(FileNameOf(f));
    CHECK((names == std::vector<std::wstring>{L"cut.tgs", L"plain.json", L"sticker.tgs", L"wrong name.svg", L"zero.json"}));
    CHECK(ListSiblingMedia(dir + L"\\film.mkv").size() == 1);
}
