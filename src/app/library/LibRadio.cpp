// Network › Radio › Find stations: the directory of radio-browser.info. A search box and two
// pickers (country, genre) above the most voted stations; every row plays or saves its station
// (into the Radio list, where the typed-in ones are). The directory is an online service: off
// until the person turns it on, with a page that says so and one button for it, and nothing is
// asked before this page opens (net/RadioDirectory.cpp).
#include "Util.h"
#include "app/I18n.h"
#include "app/library/Pages.h"
#include "gfx/Text.h"
#include "net/RadioDirectory.h"
#include "ui/Host.h"
#include "ui/Theme.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace app::lib {

using namespace ui;

namespace {

constexpr float kRowH = 48;

// "MP3 · 128 kbps"; one half alone when the directory doesn't know the other.
std::wstring FormatOf(const net::RadioStation& s) {
    const std::wstring bitrate = s.bitrate > 0 ? Fmt(Tr(L"{0} kbps"), static_cast<long long>(s.bitrate)) : std::wstring();
    if (s.codec.empty()) return bitrate;
    return bitrate.empty() ? s.codec : s.codec + L" · " + bitrate;
}

void PlayStation(const net::RadioStation& s) {
    QueueItem station = MakeQueueItem(s.url, s.name);
    station.live = true;
    PlayQueue({station}, 0, Tr(L"Radio"));
}

// Adds the station to the saved Radio list, the way "Add station…" does.
bool SaveStation(const net::RadioStation& s) {
    auto list = SavedStreams("radio");
    for (const SavedStream& x : list)
        if (x.url == s.url) return true;
    list.push_back({s.url, s.name});
    SetSavedStreams("radio", list);
    TheApp().libraryChanged.Emit();
    Toast(Fmt(Tr(L"“{0}” saved to Radio"), {s.name}), "save");
    return true;
}

// One station: its name, country and format, and the two things to do with it.
class StationRow : public Widget {
public:
    // `save` runs on a click of Save and says whether the station is saved now.
    StationRow(const net::RadioStation& s, bool saved, float saveW, std::function<void()> play, std::function<bool()> save) {
        dir = Dir::Row;
        align = Align::Center;
        gap = 10;
        width = Length::Grow();
        height = Length::Px(kRowH);
        interactive = true;
        onDoubleClick = play;
        tooltip = s.tags.empty() ? s.name : s.name + L"\n" + s.tags;  // what a cut name or the genres hide
        id = "radio-row";
        Add<IconView>("streaming", 24, Tone::Secondary)->width = Length::Px(32);
        Add<Label>(s.name, TextStyle::Body, Tone::Primary)->width = Length::Grow();
        Add<Label>(s.country, TextStyle::Body, Tone::Tertiary)->width = Length::Px(190);
        Add<Label>(FormatOf(s), TextStyle::Body, Tone::Tertiary)->width = Length::Px(120);
        auto* playBtn = Add<IconButton>("play", Tr(L"Play"));
        playBtn->a11yName = Fmt(Tr(L"Play station {0}"), {s.name});
        playBtn->onClick = std::move(play);
        save_ = Add<Button>(Tr(saved ? L"Saved" : L"Save"), ButtonKind::Ghost);
        save_->width = Length::Px(saveW);
        save_->enabled = !saved;
        save_->a11yName = Fmt(Tr(L"Save station {0}"), {s.name});
        save_->onClick = [this, save = std::move(save)] {
            if (!save()) return;
            save_->SetText(Tr(L"Saved"));
            save_->enabled = false;
            Invalidate();
        };
    }

    // The row's own highlight also covers the pointer being over one of its buttons.
    void Paint(Painter& p) override {
        Host* host = GetHost();
        const Widget* hot = host ? host->Hot() : nullptr;
        if (hot && (hot == this || IsAncestorOf(hot)))
            p.Fill({rect.x - 8, rect.y + 1, rect.w + 16, rect.h - 2}, P().hover, 6);
    }

private:
    Button* save_ = nullptr;
};

float SaveWidth() {
    float w = 0;
    for (const wchar_t* t : {L"Save", L"Saved"}) w = std::max(w, gfx::Text::Get().Measure(Tr(t), TextStyle::BodyStrong).width);
    return std::ceil(w) + 32;  // the button's own padding
}

class RadioPage : public LibraryView {
public:
    explicit RadioPage(const Route& route) : route_(route), debounce_(450) {
        dir = Dir::Stack;
        align = Align::Stretch;
        auto* body = Add<Widget>();
        body->dir = Dir::Column;
        body->align = Align::Stretch;
        body->width = Length::Grow();
        body->height = Length::Grow();

        bar_ = body->Add<Widget>();
        bar_->dir = Dir::Row;
        bar_->align = Align::Center;
        bar_->gap = 8;
        bar_->width = Length::Grow();
        bar_->pad = {28, 20, 20, 16};
        AddRadioTabs(bar_, 1);
        search_ = bar_->Add<TextBox>(Tr(L"Search stations"), "search");
        search_->width = Length::Grow();
        search_->minW = 140;
        search_->maxW = 320;
        search_->id = "radio-search";
        search_->a11yName = Tr(L"Search stations");
        country_ = bar_->Add<Dropdown>(std::vector<Choice>{{Tr(L"Any country"), {}, {}}}, 0);
        country_->id = "radio-country";
        country_->a11yName = Tr(L"Country");
        genre_ = bar_->Add<Dropdown>(std::vector<Choice>{{Tr(L"Any genre"), {}, {}}}, 0);
        genre_->id = "radio-genre";
        genre_->a11yName = Tr(L"Genre");
        for (Dropdown* d : {country_, genre_}) {
            // Both sizes fixed: the country list has 250 names that a measure would walk at every layout.
            d->width = Length::Px(156);
            d->height = Length::Px(36);
        }
        search_->onChange = [this](const std::wstring& text) { debounce_.Run(this, text, [this, text] { Searched(text); }); };
        search_->onSubmit = [this](const std::wstring& text) {
            debounce_.Cancel();
            Searched(text);
        };
        country_->onChange = [this](int i) {
            query_.countryCode = i > 0 && static_cast<size_t>(i) <= countries_.size() ? countries_[static_cast<size_t>(i) - 1].code : L"";
            Search();
        };
        genre_->onChange = [this](int i) {
            query_.tag = i > 0 && static_cast<size_t>(i) <= tags_.size() ? tags_[static_cast<size_t>(i) - 1].name : L"";
            Search();
        };

        scroll_ = body->Add<ScrollView>();
        list_ = scroll_->SetContent<Widget>();
        list_->dir = Dir::Column;
        list_->width = Length::Grow();
        list_->pad = {28, 0, 20, 32};
        empty_ = Add<EmptyState>();
        empty_->visible = false;

        cfg_ = TheApp().config().Subscribe("privacy.radioDirectory", [this](const std::string&) { OnToggle(); });
        if (net::radio::On())
            Start();
        else
            Rebuild();
    }

    ~RadioPage() override { TheApp().config().Unsubscribe(cfg_); }

    std::vector<Crumb> Breadcrumbs() const override {
        return {{Tr(L"Network"), Route{Section::Network, {}}}, {Tr(L"Radio"), route_}};
    }
    bool HasSearch() const override { return false; }  // the search is the one above the list

private:
    // The first page of the current query; the lists of countries and genres come along.
    void Start() {
        LoadLists();
        query_.offset = 0;
        Request();
    }

    void Search() {
        query_.offset = 0;
        Request();
    }

    void More() {
        query_.offset += net::kRadioPage;
        Request();
    }

    void Searched(const std::wstring& text) {
        const size_t b = text.find_first_not_of(L" \t");
        const std::wstring q = b == std::wstring::npos ? std::wstring() : text.substr(b, text.find_last_not_of(L" \t") - b + 1);
        if (q == query_.text && !failed_) return;
        query_.text = q;
        Search();
    }

    void OnToggle() {
        ++serial_;  // an answer still on its way is not wanted any more
        stations_.clear();
        more_ = loading_ = failed_ = false;
        if (net::radio::On())
            Start();
        else
            Rebuild();
    }

    void Request() {
        const uint64_t serial = ++serial_;
        const bool first = query_.offset == 0;
        loading_ = true;
        failed_ = false;
        Rebuild();
        net::radio::Search(query_, [this, alive = std::weak_ptr<int>(life_), serial, first](bool ok, std::vector<net::RadioStation> found, bool more) {
            if (!alive.lock() || serial != serial_) return;
            loading_ = false;
            if (ok) {
                if (first) stations_.clear();
                std::unordered_set<std::wstring> have;  // the directory's order shifts between pages
                for (const net::RadioStation& s : stations_) have.insert(s.url);
                for (net::RadioStation& s : found)
                    if (have.insert(s.url).second) stations_.push_back(std::move(s));
                more_ = more;
            } else if (first) {
                stations_.clear();
                more_ = false;
                failed_ = true;
            } else {
                query_.offset -= net::kRadioPage;  // the same page again on the next click
                Toast(Tr(L"Couldn't reach the station directory"), "info");
            }
            Rebuild();
            if (ok && first) scroll_->ScrollTo(0, false);
        });
    }

    // Countries and genres for the pickers; the lists come cached after the first time, and stay empty
    // (the pickers offer "Any") while the directory can't be reached.
    void LoadLists() {
        net::radio::Countries([this, alive = std::weak_ptr<int>(life_)](bool ok, std::vector<net::RadioCountry> countries) {
            if (!alive.lock() || !ok) return;
            countries_ = std::move(countries);
            std::vector<Choice> choices{{Tr(L"Any country"), {}, {}}};
            int selected = 0;
            for (const net::RadioCountry& c : countries_) {
                choices.push_back({c.name, {}, {}});
                if (c.code == query_.countryCode) selected = static_cast<int>(choices.size()) - 1;
            }
            country_->SetChoices(std::move(choices), selected);
        });
        net::radio::Tags([this, alive = std::weak_ptr<int>(life_)](bool ok, std::vector<net::RadioTag> tags) {
            if (!alive.lock() || !ok) return;
            tags_ = std::move(tags);
            std::sort(tags_.begin(), tags_.end(), [](const net::RadioTag& a, const net::RadioTag& b) { return a.name < b.name; });
            std::vector<Choice> choices{{Tr(L"Any genre"), {}, {}}};
            int selected = 0;
            for (const net::RadioTag& t : tags_) {
                choices.push_back({t.name, {}, {}});
                if (t.name == query_.tag) selected = static_cast<int>(choices.size()) - 1;
            }
            genre_->SetChoices(std::move(choices), selected);
        });
    }

    void Rebuild() {
        list_->ClearChildren();
        const bool on = net::radio::On();
        Widget* controls[] = {search_, country_, genre_};
        for (Widget* w : controls) w->visible = on;
        empty_->visible = true;
        const std::weak_ptr<int> alive = life_;
        if (!on) {
            empty_->Set("streaming", Tr(L"The station directory is off"),
                        Tr(L"Find internet radio stations by name, country and genre. Once it is on, what you search for is "
                           L"sent to radio-browser.info."),
                        {{Tr(L"Turn on"), ButtonKind::Primary, {}, [] { TheApp().config().SetBool("privacy.radioDirectory", true); }}});
        } else if (failed_) {
            empty_->Set("streaming", Tr(L"Couldn't reach the station directory"),
                        Tr(L"Check your internet connection, then try again."),
                        {{Tr(L"Retry"), ButtonKind::Secondary, "refresh", [this, alive] {
                              if (alive.lock()) Start();
                          }}});
        } else if (!loading_ && stations_.empty()) {
            empty_->Set("search", Tr(L"No stations found"), Tr(L"Try another word, country or genre."));
        } else {
            empty_->visible = false;
            BuildRows();
        }
        InvalidateLayout();
    }

    void BuildRows() {
        const bool filtered = !query_.text.empty() || !query_.countryCode.empty() || !query_.tag.empty();
        // The rows of the last answer stay until the new ones arrive; the heading says they are not the answer.
        auto* head = list_->Add<Label>(Tr(loading_ && query_.offset == 0 ? L"Searching…" : filtered ? L"Results" : L"Most voted stations"),
                                       TextStyle::BodyMedium, Tone::Primary);
        head->height = Length::Px(32);
        std::unordered_set<std::wstring> saved;
        for (const SavedStream& s : SavedStreams("radio")) saved.insert(s.url);
        const float saveW = SaveWidth();
        for (const net::RadioStation& s : stations_)
            list_->Add<StationRow>(s, saved.count(s.url) > 0, saveW, [s] { PlayStation(s); }, [s] { return SaveStation(s); });
        if (more_ || (loading_ && !stations_.empty())) {
            auto* row = list_->Add<Widget>();
            row->dir = Dir::Row;
            row->align = Align::Center;
            row->height = Length::Px(60);
            auto* more = row->Add<Button>(Tr(loading_ ? L"Loading…" : L"Show more"), ButtonKind::Secondary);
            more->enabled = !loading_;
            more->id = "radio-more";
            // Posted: the page is rebuilt (and this button destroyed) while its click is handled.
            more->onClick = [this, alive = std::weak_ptr<int>(life_)] {
                if (Host* h = GetHost())
                    h->Post([this, alive] {
                        if (alive.lock()) More();
                    });
            };
        }
    }

    Route route_;
    SearchDebounce debounce_;
    std::shared_ptr<int> life_ = std::make_shared<int>(0);  // answers that arrive after the page is gone find it expired
    Config::Token cfg_ = 0;
    uint64_t serial_ = 0;  // of the newest request; older answers are dropped

    net::RadioQuery query_;
    std::vector<net::RadioStation> stations_;
    std::vector<net::RadioCountry> countries_;
    std::vector<net::RadioTag> tags_;
    bool more_ = false, loading_ = false, failed_ = false;

    Widget* bar_ = nullptr;
    TextBox* search_ = nullptr;
    Dropdown* country_ = nullptr;
    Dropdown* genre_ = nullptr;
    ScrollView* scroll_ = nullptr;
    Widget* list_ = nullptr;
    EmptyState* empty_ = nullptr;
};

}  // namespace

void AddRadioTabs(Widget* toolbar, int current) {
    static const wchar_t* const kLabels[] = {L"My stations", L"Find stations"};
    static const wchar_t* const kPaths[] = {L"radio", L"stations"};
    std::vector<Choice> choices;
    float widest = 96;  // segments share one width: the longest label sets it
    for (const wchar_t* label : kLabels) {
        choices.push_back({Tr(label), {}, {}});
        widest = std::max(widest, std::ceil(gfx::Text::Get().Measure(choices.back().label, TextStyle::Body).width) + 24);
    }
    auto* tabs = toolbar->Add<Segmented>(std::move(choices), current);
    tabs->segmentWidth = widest;
    tabs->a11yName = Tr(L"Radio");
    tabs->onChange = [tabs](int i) {
        const std::wstring path = kPaths[i];
        // Posted: navigating replaces this page while its control is still handling the click.
        if (Host* h = tabs->GetHost()) h->Post([path] { TheApp().Navigate(Route{Section::Network, path}); });
    };
    toolbar->visible = true;
}

std::unique_ptr<LibraryView> MakeRadioPage(const Route& route) {
    return std::make_unique<RadioPage>(route);
}

}  // namespace app::lib
