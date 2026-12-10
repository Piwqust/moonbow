// "This Is a Series…" in the library's menus, for a video or a folder: the person says what the file
// names don't (library::SeriesOverride; library/SeriesOverrides.cpp keeps it in <data>\series.json).
// Also the one-click answers ("This Is Not a Series", "Back to Automatic") and the --automation verb.
#include "app/Dialogs.h"

#include "Util.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/dialogs/DialogKit.h"
#include "core/Json.h"
#include "library/MediaTypes.h"
#include "library/SeriesOverrides.h"

#include <algorithm>

namespace app {

using namespace ui;
using namespace dlg;

namespace {

// Every answer is saved at once and the pages group again (ShowsOf follows the overrides' revision).
void Apply(const std::vector<std::wstring>& paths, const library::SeriesOverride* answer) {
    for (const std::wstring& p : paths) library::SetSeriesOverride(p, answer);
    library::SaveSeriesOverrides();
    TheApp().libraryChanged.Emit();
}

std::wstring Trimmed(std::wstring s) {
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && iswspace(s[i])) ++i;
    return s.substr(i);
}

// What the library reads now, to start from: a video's own episode, or a folder's first one; else the
// folder's name and season 1.
library::SeriesOverride Thinks(const std::wstring& path, bool folder) {
    library::EpisodeInfo ep;
    bool found = false;
    if (!folder) {
        found = library::ParseEpisodePath(path, &ep);
    } else if (const auto snap = TheApp().library().Current()) {
        for (const library::MediaItem* m : snap->ItemsIn(path, false))
            if (m->kind == library::MediaKind::Video && (found = library::ParseEpisodePath(m->path, &ep))) break;
    }
    library::SeriesOverride o;
    if (found) {
        o.show = ep.show;
        o.season = ep.season;
    } else {
        o.show = library::FileNameOf(folder ? path : library::ParentFolder(path));
    }
    return o;
}

}  // namespace

void MarkNotSeries(const std::vector<std::wstring>& paths, bool folder) {
    library::SeriesOverride o;
    o.notSeries = true;
    o.file = !folder;
    Apply(paths, &o);
}

void ForgetSeries(const std::vector<std::wstring>& paths) {
    Apply(paths, nullptr);
}

void ShowSeriesDialog(const std::wstring& path, bool folder) {
    MainWindow* w = TheApp().main();
    if (!w || path.empty()) return;
    const library::SeriesOverride start = Thinks(path, folder);

    auto frame = std::make_unique<Frame>(Tr(L"This Is a Series"), FitWidth(w, 560));
    Frame* f = frame.get();
    Widget* body = f->Body();
    AddFieldHeader(body, Tr(folder ? L"Folder" : L"File"), Breadcrumb(path));
    AddFieldHeader(body, Tr(L"Series name"), Tr(L"Episodes of the same name in other folders join it."));
    auto* name = body->Add<TextBox>(Tr(L"e.g., The Office"));
    name->width = Length::Grow();
    name->height = Length::Px(37);
    name->SetText(start.show);
    AddFieldHeader(body, Tr(L"Season"), Tr(L"Episode numbers come from the file names."));
    auto* season = body->Add<TextBox>(L"1");
    season->width = Length::Px(120);
    season->height = Length::Px(37);
    season->SetText(std::to_wstring(std::max(start.season, 0)));
    season->onChange = [season](const std::wstring& t) {  // a season is one or two digits, not "a2"
        std::wstring digits;
        for (wchar_t c : t)
            if (c >= L'0' && c <= L'9' && digits.size() < 2) digits.push_back(c);
        if (digits != t) season->SetText(digits);
    };

    f->Footer()->Add<DButton>(Tr(L"Cancel"), BtnStyle::Neutral)->onClick = [f] { f->Close(); };
    f->Footer()->Add<Spacer>();
    auto* save = f->Footer()->Add<DButton>(Tr(L"Save"), BtnStyle::Accent);
    auto submit = [f, path, folder, name, season] {
        library::SeriesOverride o;
        o.file = !folder;
        o.show = Trimmed(name->Text());
        o.season = Trimmed(season->Text()).empty() ? 1 : std::clamp(_wtoi(season->Text().c_str()), 0, 99);
        Apply({path}, &o);
        f->Close();
    };
    save->onClick = submit;
    f->onSubmit = submit;
    ShowFrame(w, std::move(frame), name);
}

// series list | series clear <path> | series set {"path":"D:\\x.mkv","file":true,"show":"X","season":2,"notSeries":false}
bool RunSeriesTestCommand(const std::wstring& args, std::wstring* reply) {
    const size_t space = args.find(L' ');
    const std::wstring verb = args.substr(0, space);
    const std::wstring rest = space == std::wstring::npos ? std::wstring() : Trimmed(args.substr(space + 1));
    if (verb == L"list") {
        for (const auto& [path, o] : library::SeriesOverrides())
            *reply += std::wstring(o.file ? L"file" : L"folder") + L"\t" + path + L"\t" +
                      (o.notSeries ? std::wstring(L"not a series") : o.show + L"\tseason " + std::to_wstring(o.season)) + L"\n";
        return true;
    }
    if (verb == L"clear" && !rest.empty()) {
        Apply({rest}, nullptr);
        return true;
    }
    if (verb != L"set") return false;
    const std::optional<json::Value> doc = json::Parse(json::ToUtf8(rest));
    if (!doc || !doc->IsObject() || doc->GetWString("path").empty()) return false;
    library::SeriesOverride o;
    o.file = doc->GetBool("file");
    o.notSeries = doc->GetBool("notSeries");
    o.show = doc->GetWString("show");
    o.season = static_cast<int>(std::clamp<int64_t>(doc->GetInt("season", 1), 0, 99));
    Apply({doc->GetWString("path")}, &o);
    return true;
}

}  // namespace app
