// Tests of src/library/TagWriter: the edited fields change, nothing else does, and no damaged file makes it
// write something that does not read back. Included by core_tests.cpp, inside its anonymous namespace.

// The file with the edit applied; empty when the writer refuses.
std::string EditBytes(const std::string& bytes, const library::TagEdit& e, bool* inPlace = nullptr) {
    library::MemorySource src(bytes.data(), bytes.size());
    library::FilePatch patch;
    if (!library::PlanTags(src, e, &patch)) return {};
    if (inPlace) *inPlace = patch.InPlace(bytes.size());
    library::PatchedSource after(src, patch);
    std::string out(static_cast<size_t>(after.Size()), '\0');
    CHECK(after.Read(0, out.data(), out.size()) == out.size());
    // In odd pieces the same comes back.
    std::string pieces;
    for (size_t at = 0; at < out.size(); at += 37) {
        char b[37];
        pieces.append(b, after.Read(at, b, sizeof(b)));
    }
    CHECK(pieces == out);
    return out;
}

void TestTagWriter() {
    const auto s = TagSamples();
    library::TagEdit e;
    e.title = L"Новое имя";
    e.album = L"Plain";
    e.year = 2001;
    e.track = 7;  // of as many as before
    library::TagInfo was, t;
    for (const size_t i : {0, 1, 2, 4, 5, 6, 7, 8}) {
        CHECK(ParseBytes(s[i], &was));
        bool inPlace = false;
        const std::string once = EditBytes(s[i], e, &inPlace);
        const bool grew = !inPlace;
        CHECK_MSG(!once.empty(), "sample %zu", i);
        CHECK(ParseBytes(once, &t) && t.title == L"Новое имя" && t.album == L"Plain" && t.year == 2001 && t.track == 7);
        CHECK_MSG(t.artist == was.artist && t.albumArtist == was.albumArtist && t.genre == was.genre && t.trackTotal == was.trackTotal &&
                      t.disc == was.disc && t.discTotal == was.discTotal && t.lyrics == was.lyrics && t.cover == was.cover &&
                      t.syncedLyrics.size() == was.syncedLyrics.size() && t.duration == was.duration,
                  "sample %zu", i);
        // Another edit finds room where the first one left it (Ogg has none to leave).
        library::TagEdit more;
        more.title = L"A title that is a good deal longer than the one before it";
        more.genre = L"Jazz";
        const std::string twice = EditBytes(once, more, &inPlace);
        CHECK(ParseBytes(twice, &t) && t.title == *more.title && t.genre == L"Jazz" && t.album == L"Plain" && t.artist == was.artist);
        if (grew && i != 7) CHECK_MSG(inPlace && twice.size() == once.size(), "sample %zu", i);
        // Away again.
        library::TagEdit none;
        none.title = L"";
        none.year = 0;
        none.track = none.trackTotal = 0;
        none.cover = library::TagEdit::Cover::Remove;
        CHECK(ParseBytes(EditBytes(twice, none), &t) && t.year == 0 && t.track == 0 && t.trackTotal == 0 && !t.hasCover && t.genre == L"Jazz");
        if (i != 0) CHECK(t.title.empty());
    }
    // The ID3v1 copy follows (sample 0: its own title, not the ID3v2 one).
    const std::string v1 = EditBytes(s[0], e);
    CHECK(v1.substr(v1.size() - 128, 3) == "TAG" && v1.substr(v1.size() - 65, 5) == "Plain" && v1.substr(v1.size() - 35, 4) == "2001" &&
          v1[v1.size() - 2] == 7);

    // A cover that doesn't fit the old room: an MP4 keeps its data where it was and gets a new index at the end.
    library::TagEdit cover;
    cover.cover = library::TagEdit::Cover::Set;
    cover.picture.assign(50000, 0xAB);
    cover.picture[0] = 0xFF, cover.picture[1] = 0xD8;
    for (const size_t i : {0, 6, 7, 8}) {
        bool inPlace = false;
        const std::string with = EditBytes(s[i], cover, &inPlace);
        CHECK_MSG(ParseBytes(with, &t) && t.cover == cover.picture && t.coverType == 3 && t.coverMime == "image/jpeg", "sample %zu", i);
        CHECK(inPlace == (i == 8));
        if (i == 8) CHECK(with.find(std::string(256, 'm')) == s[8].find(std::string(256, 'm')) && with.size() > s[8].size() + 50000);
    }
    cover.picture = {'n', 'o', ' ', 'p', 'i', 'c', 't', 'u', 'r', 'e'};
    CHECK(EditBytes(s[0], cover).empty());

    // A song without any tag, and what is not written here.
    CHECK(ParseBytes(EditBytes(tagbytes::Mpeg(40, true), e), &t) && t.title == L"Новое имя" && t.track == 7);
    for (const size_t i : {9, 10, 11, 12}) CHECK(EditBytes(s[i], e).empty());
    CHECK(EditBytes(s[0], {}).empty());
    CHECK(library::WritesTags(L"C:\\a.b\\x.FLAC") && !library::WritesTags(L"C:\\a.mp3\\x") && !library::WritesTags(L"x.wav"));
}

void TestTagWriterFuzz() {
    uint64_t rng = 99;
    auto next = [&rng] {
        rng = rng * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(rng >> 33);
    };
    library::TagEdit e;
    e.title = L"Fuzz";
    e.albumArtist = L"Все";
    e.disc = 2;
    size_t written = 0, refused = 0;
    for (const std::string& seed : TagSamples()) {
        for (int m = 0; m < 3000; ++m) {
            std::string b = seed;
            for (uint32_t k = 0, n = 1 + next() % 5; k < n; ++k) {
                const size_t at = next() % 3 ? next() % std::min<size_t>(b.size(), 600) : next() % b.size();  // the tag is mostly in front
                if (next() % 2) b[at] = static_cast<char>(next());
                else b.replace(at, std::min<size_t>(4, b.size() - at), next() % 2 ? std::string(4, '\xFF') : std::string(4, '\0'));
            }
            if (next() % 4 == 0) b.resize(next() % b.size() + 1);
            library::TagInfo t;
            const std::string out = EditBytes(b, e);
            (out.empty() ? refused : written) += 1;
            if (!out.empty() && !(ParseBytes(out, &t) && t.title == L"Fuzz" && t.albumArtist == L"Все" && t.disc == 2)) CHECK(false);
        }
    }
    std::printf("  %zu written, %zu refused\n", written, refused);
    CHECK(written > 5000 && refused > 5000);
}

// On the disk: in place, through a copy, while another program reads it, and a file that can't be written.
void TestTagWriterFiles() {
    const std::wstring dir = MakeDir(L"tag-writer");
    const auto s = TagSamples();
    library::TagEdit e;
    e.title = L"Tiny";
    library::TagInfo t;
    for (const auto& [name, i] : {std::pair{L"\\a.mp3", 0}, {L"\\a.flac", 6}, {L"\\a.opus", 7}, {L"\\a.m4a", 8}}) {
        const std::wstring path = dir + name;
        WriteFile(path, s[static_cast<size_t>(i)]);
        library::FileSource playing(path);  // the player has it open
        e.title = L"Tiny";
        CHECK(library::WriteTags(path, e) == library::TagWrite::Ok);
        CHECK(library::ReadTagsFromFile(path, &t) && t.title == L"Tiny");
        e.title = std::wstring(9000, L'x');  // no room for this one
        CHECK(library::WriteTags(path, e) == library::TagWrite::Unsupported);  // longer than the reader takes: refused, not cut
        e.title = std::wstring(4000, L'y');
        CHECK(library::WriteTags(path, e) == library::TagWrite::Ok);
        CHECK(library::ReadTagsFromFile(path, &t) && t.title == *e.title);
        CHECK(!FileExists(path + L".moonbow-tmp"));
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_READONLY);
        e.title = L"Other";
        CHECK(library::WriteTags(path, e) == library::TagWrite::Failed);
        CHECK(library::ReadTagsFromFile(path, &t) && t.title == std::wstring(4000, L'y'));
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
    }
    CHECK(library::WriteTags(dir + L"\\none.mp3", e) == library::TagWrite::Failed);
}
