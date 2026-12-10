// Tests of the person's own word on what is a series: library::SeriesOverride (MediaTypes.h), the way
// ParseEpisodePath, GroupShows, the player's next episode, the card labels and the online guess follow it,
// and its file (library/SeriesOverrides.h). Included by core_tests.cpp, inside its anonymous namespace.

void ClearSeriesWords() {
    for (const auto& [path, o] : library::SeriesOverrides()) library::SetSeriesOverride(path, nullptr);
}

library::SeriesOverride SeriesWord(const wchar_t* show, int season, bool file, bool notSeries = false) {
    library::SeriesOverride o;
    o.show = show;
    o.season = season;
    o.file = file;
    o.notSeries = notSeries;
    return o;
}

// What the library reads of a path, as one string: "film" or "Show S2E4".
std::wstring SeriesReading(const std::wstring& path) {
    library::EpisodeInfo ep;
    if (!library::ParseEpisodePath(path, &ep)) return L"film";
    return ep.show + L" S" + std::to_wstring(ep.season) + L"E" + std::to_wstring(ep.episode);
}

// Every word held, as one string, to compare a round trip whole.
std::wstring SeriesWordsText() {
    std::wstring out;
    for (const auto& [path, o] : library::SeriesOverrides())
        out += std::wstring(o.file ? L"file " : L"folder ") + path + L" | " + o.show + L" | " + std::to_wstring(o.season) +
               (o.notSeries ? L" | not a series\n" : L"\n");
    return out;
}

void TestSeriesWordPrecedence() {
    ClearSeriesWords();
    const std::wstring dir = L"D:\\TV\\Mixed";
    const std::wstring part = dir + L"\\Space Show Part 3.mkv", marked = dir + L"\\Show Name 1x01.mkv",
                       looks = dir + L"\\Fast Cars 2x04 The Movie.mkv", bare = dir + L"\\Lone Special.mkv";
    CHECK(SeriesReading(part) == L"film" && SeriesReading(bare) == L"film");
    CHECK(SeriesReading(marked) == L"Show Name S1E1");
    CHECK(SeriesReading(looks) == L"Fast Cars S2E4");  // a film the names take for an episode

    // A folder's word: its videos are episodes of the show it names; an unnumbered file stays a film.
    library::SeriesOverride folder = SeriesWord(L"Space Show", 5, false);
    CHECK(library::SetSeriesOverride(dir, &folder));
    CHECK(SeriesReading(part) == L"Space Show S5E3");
    CHECK(SeriesReading(marked) == L"Space Show S5E1");  // its own number, the folder's show and season
    CHECK(SeriesReading(bare) == L"film");

    // A file's word beats the folder's: not a series, another show, or an episode without a number.
    library::SeriesOverride film = SeriesWord(L"", 1, true, true);
    CHECK(library::SetSeriesOverride(part, &film));
    CHECK(SeriesReading(part) == L"film" && SeriesReading(marked) == L"Space Show S5E1");
    library::SeriesOverride other = SeriesWord(L"Other Show", 2, true);
    CHECK(library::SetSeriesOverride(part, &other) && library::SetSeriesOverride(bare, &other));
    CHECK(SeriesReading(part) == L"Other Show S2E3");
    CHECK(SeriesReading(bare) == L"Other Show S2E1");  // the person named this file: an episode even with no number

    // "Not a series" on the folder: every video a film, except where a file says otherwise.
    library::SeriesOverride films = SeriesWord(L"", 1, false, true);
    CHECK(library::SetSeriesOverride(dir, &films));
    CHECK(SeriesReading(marked) == L"film" && SeriesReading(looks) == L"film");
    CHECK(SeriesReading(part) == L"Other Show S2E3");

    // The file's word on a file the names read as an episode: a film, or another season.
    library::SeriesOverride season3 = SeriesWord(L"Show Name", 3, true);
    CHECK(library::SetSeriesOverride(marked, &season3));
    CHECK(SeriesReading(marked) == L"Show Name S3E1");

    // Back to automatic, file by file and folder.
    CHECK(library::SetSeriesOverride(marked, nullptr) && library::SetSeriesOverride(part, nullptr));
    CHECK(SeriesReading(part) == L"film" && SeriesReading(bare) == L"Other Show S2E1");
    CHECK(library::SetSeriesOverride(bare, nullptr) && library::SetSeriesOverride(dir, nullptr));
    CHECK(library::SeriesOverrides().empty());
    CHECK(SeriesReading(marked) == L"Show Name S1E1" && SeriesReading(looks) == L"Fast Cars S2E4");
}

void TestSeriesWordKeys() {
    ClearSeriesWords();
    const uint64_t r0 = library::SeriesOverrideRevision();
    library::SeriesOverride w = SeriesWord(L"Show", 1, true);
    CHECK(library::SetSeriesOverride(L"d:/tv/MIXED/Some Episode.MKV", &w));  // slashes and case do not matter
    CHECK(library::SeriesOverrideRevision() > r0);
    CHECK(library::SeriesOverrideFor(L"D:\\TV\\Mixed\\some episode.mkv", nullptr));
    CHECK(!library::SeriesOverrideFor(L"D:\\TV\\Mixed", nullptr));  // exactly the path, not what is above it
    CHECK(library::SeriesOverrideOf(L"D:\\TV\\Mixed\\Some Episode.mkv", nullptr));
    w.season = 4;
    CHECK(library::SetSeriesOverride(L"D:\\TV\\Mixed\\Some Episode.mkv", &w));
    CHECK(library::SeriesOverrides().size() == 1 && library::SeriesOverrides()[0].second.season == 4);
    const uint64_t r1 = library::SeriesOverrideRevision();
    library::SetSeriesOverride(L"D:\\never\\said.mkv", nullptr);  // nothing to forget: nothing changes
    CHECK(library::SeriesOverrideRevision() == r1);
    library::SetSeriesOverride(L"D:\\TV\\Mixed\\Some Episode.mkv", nullptr);
    CHECK(library::SeriesOverrideRevision() > r1 && library::SeriesOverrides().empty());

    // The limit: a new word is refused, a word already held can still change and go.
    bool accepted = true;
    for (size_t i = 0; i < library::kMaxSeriesOverrides; ++i)
        accepted = library::SetSeriesOverride(L"D:\\cap\\" + std::to_wstring(i) + L".mkv", &w) && accepted;
    CHECK(accepted && library::SeriesOverrides().size() == library::kMaxSeriesOverrides);
    CHECK(!library::SetSeriesOverride(L"D:\\cap\\one more.mkv", &w));
    CHECK(library::SetSeriesOverride(L"D:\\cap\\7.mkv", &w) && library::SetSeriesOverride(L"D:\\cap\\8.mkv", nullptr));
    CHECK(library::SetSeriesOverride(L"D:\\cap\\one more.mkv", &w));
    CHECK(library::SeriesOverrides().size() == library::kMaxSeriesOverrides);
    ClearSeriesWords();
}

// Pages group by ParseEpisodePath: the Shows tab, Continue Watching and the show's page follow the words.
void TestSeriesWordGroups() {
    ClearSeriesWords();
    const wchar_t* paths[] = {
        L"D:\\TV\\Mixed\\Show Name 1x01.mkv", L"D:\\TV\\Mixed\\Show Name 1x02.mkv", L"D:\\TV\\Mixed\\Fast Cars 2x04 The Movie.mkv",
        L"D:\\TV\\Odd\\Odd Part 10.mkv",      L"D:\\TV\\Odd\\Odd Part 2.mkv",       L"D:\\TV\\Odd\\Odd Part 3.mkv",
    };
    std::vector<library::MediaItem> items(std::size(paths));
    std::vector<const library::MediaItem*> videos;
    for (size_t i = 0; i < items.size(); ++i) {
        items[i].path = paths[i];
        items[i].folder = library::ParentFolder(paths[i]);
        videos.push_back(&items[i]);
    }
    // One string per grouping: shows with their episodes in order, then the films.
    auto grouped = [&] {
        std::vector<const library::MediaItem*> movies;
        std::wstring out;
        for (const library::Show& s : library::GroupShows(videos, &movies)) {
            out += s.name + L":";
            for (const library::Episode& e : s.episodes)
                out += std::to_wstring(e.info.season) + L"x" + std::to_wstring(e.info.episode) + L",";
            out += L" ";
        }
        for (const library::MediaItem* m : movies) out += L"[" + library::FileNameOf(m->path) + L"]";
        return out;
    };
    CHECK(grouped() == L"Fast Cars:2x4, Show Name:1x1,1x2, [Odd Part 10.mkv][Odd Part 2.mkv][Odd Part 3.mkv]");

    const uint64_t before = library::SeriesOverrideRevision();
    library::SeriesOverride film = SeriesWord(L"", 1, true, true);
    library::SetSeriesOverride(paths[2], &film);  // "Fast Cars" was a film
    library::SeriesOverride odd = SeriesWord(L"Odd", 1, false);
    library::SetSeriesOverride(L"D:\\TV\\Odd", &odd);  // the folder of unrecognised episodes
    CHECK(library::SeriesOverrideRevision() > before);
    CHECK(grouped() == L"Odd:1x2,1x3,1x10, Show Name:1x1,1x2, [Fast Cars 2x04 The Movie.mkv]");  // by number, not by name

    // One of them is a special of season 0, one a second season: the order follows season, then episode.
    library::SeriesOverride special = SeriesWord(L"Odd", 0, true), later = SeriesWord(L"Odd", 2, true);
    library::SetSeriesOverride(paths[5], &special);
    library::SetSeriesOverride(paths[3], &later);
    CHECK(grouped() == L"Odd:0x3,1x2,2x10, Show Name:1x1,1x2, [Fast Cars 2x04 The Movie.mkv]");

    // The next episode the player looks for among the neighbours reads the same words.
    namespace ep = app::episodes;
    const std::vector<std::wstring> neighbours = {paths[3], paths[4], paths[5]};
    CHECK(ep::FindNext(paths[4], neighbours) < 0);  // Part 2 is season 1: Part 3 is a special, Part 10 is season 2 episode 10
    library::SetSeriesOverride(paths[5], nullptr);
    CHECK(ep::FindNext(paths[4], neighbours) == 2);  // Part 3 is season 1 again: it follows Part 2
    CHECK(ep::IsNext(paths[4], paths[5]) && !ep::IsNext(paths[5], paths[3]));
    CHECK(!ep::Parse(paths[2]).Valid());            // a film: no next episode, no intro search
    CHECK(ep::Parse(paths[3]).season == 2 && ep::Parse(paths[3]).number == 10);
    ClearSeriesWords();
    CHECK(!ep::Parse(paths[4]).Valid() && ep::Parse(paths[2]).Valid());
}

// Card titles and the online guess say what the library says, not what the bare name says.
void TestSeriesWordLabels() {
    ClearSeriesWords();
    const std::wstring path = L"D:\\TV\\Show.S01E02.Pilot.mkv", name = L"Show.S01E02.Pilot";
    CHECK(library::EpisodeLabelFor(path, name) == L"S01E02 · Pilot");
    CHECK(net::GuessVideo(path).kind == net::VideoGuess::Episode);
    library::SeriesOverride season3 = SeriesWord(L"Show", 3, true);
    library::SetSeriesOverride(path, &season3);
    CHECK(library::EpisodeLabelFor(path, name) == L"S03E02 · Pilot");
    CHECK(net::GuessVideo(path).season == 3);
    library::SeriesOverride film = SeriesWord(L"", 1, true, true);
    library::SetSeriesOverride(path, &film);
    CHECK(library::EpisodeLabelFor(path, name).empty());
    CHECK(net::GuessVideo(path).kind == net::VideoGuess::Movie);
    library::SetSeriesOverride(path, nullptr);
    library::SetSeriesOverride(L"D:\\TV", &film);  // the folder's word reaches the file the same way
    CHECK(library::EpisodeLabelFor(path, name).empty() && net::GuessVideo(path).kind == net::VideoGuess::Movie);
    ClearSeriesWords();
    CHECK(library::EpisodeLabelFor(path, name) == L"S01E02 · Pilot");
}

void TestSeriesWordStore() {
    ClearSeriesWords();
    const std::wstring dir = FreshDataDir(L"series-words");
    CHECK(library::LoadSeriesOverrides() && library::SeriesOverrides().empty());  // no file: no words

    library::SeriesOverride physics = SeriesWord(L"Физика", 2, false), clips = SeriesWord(L"", 1, false, true);
    library::SeriesOverride one = SeriesWord(L"Show \"One\"", 3, true), film = SeriesWord(L"", 1, true, true);
    library::SetSeriesOverride(L"D:\\TV\\Лекции", &physics);
    library::SetSeriesOverride(L"D:\\TV\\Clips", &clips);
    library::SetSeriesOverride(L"D:\\TV\\Лекции\\Odd 1.mkv", &one);
    library::SetSeriesOverride(L"D:\\TV\\Film S01E01.mkv", &film);
    const std::wstring held = SeriesWordsText();
    CHECK(library::SeriesOverrides().size() == 4);
    CHECK(library::SaveSeriesOverrides());
    const std::string text = library::WriteSeriesOverrides();
    CHECK(text.find("\"folders\"") != std::string::npos && text.find("\"files\"") != std::string::npos);
    CHECK(json::Parse(text).has_value());

    ClearSeriesWords();
    CHECK(library::LoadSeriesOverrides() && SeriesWordsText() == held);  // the same words after a restart
    CHECK(SeriesReading(L"d:\\tv\\ЛЕКЦИИ\\odd 1.MKV") == L"Show \"One\" S3E1");
    CHECK(library::SaveSeriesOverrides() && library::WriteSeriesOverrides() == text);  // and the same file again

    // What an older Moonbow wrote (folders only) still loads, and replaces what was held.
    WriteFile(dir + L"\\series.json", R"({"version": 1, "folders": [{"folder": "D:\\Anime\\Show", "show": "Show", "season": 2},
                                        {"folder": "D:\\Clips", "notSeries": true}]})");
    CHECK(library::LoadSeriesOverrides() && library::SeriesOverrides().size() == 2);
    library::SeriesOverride o;
    CHECK(library::SeriesOverrideFor(L"D:\\Anime\\Show", &o) && o.show == L"Show" && o.season == 2 && !o.file && !o.notSeries);
    CHECK(library::SeriesOverrideFor(L"D:\\Clips", &o) && o.notSeries && !o.file);
    CHECK(!library::SeriesOverrideFor(L"D:\\TV\\Clips", nullptr));
    ClearSeriesWords();
}

void TestSeriesWordHostile() {
    ClearSeriesWords();
    const std::wstring dir = FreshDataDir(L"series-hostile");
    library::SeriesOverride keep = SeriesWord(L"Keep", 1, true);
    library::SetSeriesOverride(L"D:\\keep.mkv", &keep);

    // Not our document: refused, and what was held stays.
    for (const char* text : {"", "   ", "null", "[]", "42", "\"folders\"", "{", "{\"folders\":", "{\"folders\":5}",
                             "{\"folders\":{}}", "{\"files\":\"x\"}", "{\"files\":null,\"folders\":7}", "\xFF\xFE"})
        CHECK_MSG(!library::ReadSeriesOverrides(text) && library::SeriesOverrides().size() == 1, "%s", text);

    // Our document with bad entries inside: the bad ones are skipped one by one, duplicates keep the last.
    const char* mixed = R"json({"folders": [
        {"folder": "D:\\Good", "show": "G", "season": 2}, {"folder": ""}, {"folder": 5}, {"show": "no path"}, null, 7, "text", [],
        {"folder": "relative\\path"}, {"folder": "C:no-slash"}, {"folder": "D:\\Neg", "season": -4}, {"folder": "D:\\Huge", "season": 1e300},
        {"folder": "D:\\Frac", "season": 2.6}, {"folder": "D:\\Word", "season": "x", "show": 12}, {"folder": "d:/good/", "show": "dup"},
        {"folder": "D:\\Nul\u0000x"}, {"folder": "\\\\server\\share\\TV", "notSeries": true}],
      "files": [{"file": "D:\\TV\\a.mkv", "notSeries": true}, {"file": "D:\\TV\\a.mkv", "show": "B"}, {"folder": "D:\\x"}, 7]})json";
    CHECK(library::ReadSeriesOverrides(mixed));  // `keep` is gone: a good file replaces what was held
    library::SeriesOverride o;
    CHECK(library::SeriesOverrideFor(L"D:\\Good", &o) && o.show == L"dup" && o.season == 1 && !o.file);  // the last one wins
    CHECK(library::SeriesOverrideFor(L"D:\\Neg", &o) && o.season == 0);
    CHECK(library::SeriesOverrideFor(L"D:\\Huge", &o) && o.season == 99);
    CHECK(library::SeriesOverrideFor(L"D:\\Frac", &o) && o.season == 3);
    CHECK(library::SeriesOverrideFor(L"D:\\Word", &o) && o.season == 1 && o.show.empty());
    CHECK(library::SeriesOverrideFor(L"\\\\server\\share\\TV", &o) && o.notSeries);
    CHECK(library::SeriesOverrideFor(L"D:\\TV\\a.mkv", &o) && o.show == L"B" && !o.notSeries && o.file);
    CHECK(library::SeriesOverrides().size() == 7);
    CHECK(!library::SeriesOverrideFor(L"D:\\keep.mkv", nullptr));

    // A runaway file: the limit holds. 6000 entries are far over it.
    std::string many = "{\"files\":[";
    for (int i = 0; i < 6000; ++i) many += std::string(i ? "," : "") + "{\"file\":\"D:\\\\many\\\\" + std::to_string(i) + ".mkv\"}";
    many += "]}";
    CHECK(many.size() < library::kMaxSeriesFileBytes);
    CHECK(library::ReadSeriesOverrides(many) && library::SeriesOverrides().size() == library::kMaxSeriesOverrides);
    // A file too big to be ours is refused unparsed.
    CHECK(!library::ReadSeriesOverrides(std::string(library::kMaxSeriesFileBytes + 1, ' ')));
    ClearSeriesWords();

    // The file: too big (left alone, never overwritten), the wrong shape (kept as a backup), then good again.
    const std::wstring file = dir + L"\\series.json";
    WriteFile(file, std::string(library::kMaxSeriesFileBytes + 1, ' '));
    CHECK(!library::LoadSeriesOverrides() && library::SeriesOverrides().empty());
    library::SetSeriesOverride(L"D:\\after.mkv", &keep);
    CHECK(!library::SaveSeriesOverrides());
    WIN32_FILE_ATTRIBUTE_DATA big{};
    CHECK(GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &big) && big.nFileSizeLow == library::kMaxSeriesFileBytes + 1);
    WriteFile(file, "{\"folders\": 5}");
    CHECK(!library::LoadSeriesOverrides() && CountFiles(dir, L"series.corrupt-*.json") == 1);
    CHECK(library::SaveSeriesOverrides());  // a wrong-shaped file was backed up first: saving may replace it
    CHECK(library::LoadSeriesOverrides() && library::SeriesOverrides().size() == 1);
    ClearSeriesWords();
}
