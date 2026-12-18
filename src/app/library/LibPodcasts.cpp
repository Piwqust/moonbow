// Network › Podcasts: the covers of the shows the person follows above the newest episodes of all of them, and
// one box that finds a show by name or takes the address of its feed. A show's own page lists its episodes.
// Episodes play like any address: long ones go on where they stopped (playback.resumeAudio).
//
// What is followed lives in ui.json ("network.shows": address and name); what the feeds say is on the disk
// (net/Podcasts.cpp) and is asked for again when this page opens, at most once an hour.
#include "Util.h"
#include "app/I18n.h"
#include "app/library/Pages.h"
#include "gfx/Text.h"
#include "net/Cache.h"
#include "net/Podcasts.h"
#include "ui/Host.h"
#include "ui/Theme.h"

#include <algorithm>
#include <map>

namespace app::lib {

using namespace ui;

namespace {

constexpr int64_t kAskAgain = 3600;
constexpr size_t kNewest = 10;      // episodes of each show in the common list
constexpr size_t kLatestRows = 60;  // and all of them together

using Show = std::shared_ptr<const net::Podcast>;

Route ShowPage(const std::wstring& feed) { return {Section::Network, L"podcast:" + feed}; }

bool Follows(const std::wstring& feed) {
    const auto list = SavedStreams("shows");
    return std::any_of(list.begin(), list.end(), [&](const SavedStream& s) { return s.url == feed; });
}

void Follow(const std::wstring& feed, const std::wstring& title, bool on) {
    auto list = SavedStreams("shows");
    std::erase_if(list, [&](const SavedStream& s) { return s.url == feed; });
    if (on) list.push_back({feed, title});
    SetSavedStreams("shows", list);
    TheApp().libraryChanged.Emit();
}

// The cover at the head of a show's page.
class CoverView : public Widget {
public:
    CoverView() {
        width = height = Length::Px(72);
        conn_ = Connect(TheApp().images().ready, [this] { Invalidate(); });
    }
    std::wstring image;  // an address
    void Paint(Painter& p) override {
        p.Fill(rect, P().bgCard, kRadiusCard);
        const float s = GetHost() ? GetHost()->Scale() : 1.0f;
        if (ID2D1Bitmap* bmp = TheApp().images().Get(net::podcasts::Cover(image), static_cast<int>(72 * s))) p.Image(bmp, rect, kRadiusCard, true);
        else p.Icon("audio", rect.Center(24, 24), P().textTertiary);
    }

private:
    ScopedConnection conn_;
};

class EpisodesPage : public Page {
protected:
    EpisodesPage(const Route& route, bool compact) : Page(route, compact, "podcasts") {
        list_ = true;
        modes_ = false;
        covers_ = Connect(net::podcasts::Changed(), [this] { Refresh(); });
    }

    unsigned RowColumns() const override { return kColSubtitle | kColDuration | kColDate; }
    std::wstring CountText(long long n) const override { return CountEpisodes(n); }

    void AddEpisode(const net::PodcastEpisode& ep, const net::Podcast& show, const std::wstring& feed) {
        if (!Matches(ep.title + L" " + show.title)) return;
        Entry e;
        e.kind = EntryKind::Media;
        e.audio = true;
        e.path = ep.url;
        e.title = ep.title;
        e.subtitle = show.title;
        e.image = net::podcasts::Cover(show.image);
        e.icon = "audio";
        e.key = WideToUtf8(feed);
        e.duration = ep.duration;
        e.date = ep.date;
        const HistoryInfo h = Progress(ep.url);
        e.progress = h.progress;
        e.watched = h.watched;
        e.favorite = Favorite(ep.url);
        e.ref = static_cast<int>(queue_.size());
        queue_.push_back(MakeQueueItem(ep.url, ep.title, ep.duration));
        Push(std::move(e));
    }

    std::shared_ptr<int> life_ = std::make_shared<int>(0);  // answers that come after the page is gone find it expired

private:
    ScopedConnection covers_;
};

// --- the shows and what is new ---------------------------------------------------------------------------

class PodcastsPage : public EpisodesPage {
public:
    PodcastsPage(const Route& route, bool compact) : EpisodesPage(route, compact), debounce_(450) {
        queueName_ = Tr(L"Podcasts");
        if (!compact) {
            box_ = toolbar_->Add<TextBox>(Tr(L"Find a podcast or paste its address"), "search");
            box_->width = Length::Grow();
            box_->maxW = 460;
            box_->id = "podcast-search";
            box_->a11yName = box_->placeholder;
            box_->onChange = [this](const std::wstring& text) {
                debounce_.Run(this, text, [this, text] {
                    const net::PodcastAddress a = net::ReadPodcastAddress(text);
                    if (a.feed.empty() && a.appleId.empty()) Search(text);  // an address waits for Enter
                });
            };
            box_->onSubmit = [this](const std::wstring& text) {
                debounce_.Cancel();
                Open(text);
            };
            toolbar_->visible = true;
            cards_ = content_->AddChild(std::make_unique<Widget>(), 1);
            cards_->dir = Dir::Column;
            cards_->width = Length::Grow();
            cards_->pad = {0, 0, 0, 32};
            cards_->gap = 16;
            title_ = cards_->Add<Label>(std::wstring(), TextStyle::Section, Tone::Primary);
            shows_ = cards_->Add<ItemGrid>();
            shows_->SetStyle(GridStyle::SquareCards);
            shows_->stretch = false;
            shows_->smallCards = true;
            shows_->onActivate = [this](int i) { TheApp().Navigate(ShowPage(shows_->Entries()[static_cast<size_t>(i)].path)); };
            shows_->onMenu = [this](int i, Point at) { CardMenu(shows_->Entries()[static_cast<size_t>(i)], at); };
            shows_->onDelete = [this](int i) { AskUnfollow(shows_->Entries()[static_cast<size_t>(i)]); };
        }
        cfg_ = TheApp().config().Subscribe("privacy.podcastSearch", [this](const std::string&) { Search(words_); });
        for (const SavedStream& s : SavedStreams("shows")) LoadShow(s.url);
        Refresh();
    }
    ~PodcastsPage() override { TheApp().config().Unsubscribe(cfg_); }

    std::vector<Crumb> Breadcrumbs() const override { return {{Tr(L"Network"), Route{Section::Network, {}}}, {Tr(L"Podcasts"), route_}}; }
    bool HasSearch() const override { return compact_; }  // the box above the covers is the search
    Widget* InitialFocus() override { return box_ && SavedStreams("shows").empty() ? static_cast<Widget*>(box_) : grid_; }

    std::vector<MenuItem> MoreMenu() override {
        std::vector<MenuItem> m;
        m.push_back(Item(L"Add episode link…", "add", [] { PromptAddLink("podcasts", L"Add episode link…"); }));
        return m;
    }

protected:
    void Build() override {
        const auto followed = SavedStreams("shows");
        std::vector<Entry> cards;
        auto card = [&](const std::wstring& feed, const std::wstring& title, const std::wstring& second, const std::wstring& image) {
            Entry e;
            e.kind = EntryKind::Album;
            e.path = feed;
            e.title = title;
            e.subtitle = second;
            e.image = net::podcasts::Cover(image);
            e.icon = "audio";
            return e;
        };
        if (!words_.empty()) {
            for (const net::PodcastMatch& m : found_) cards.push_back(card(m.feed, m.title, m.author, m.image));
        } else {
            for (const SavedStream& s : followed) {
                const Show& p = loaded_[s.url];
                Entry e = card(s.url, p ? p->title : s.title, p && !p->episodes.empty() ? FormatDate(p->episodes[0].date) : std::wstring(),
                               p ? p->image : std::wstring());
                if (compact_) AddRoute(std::move(e), ShowPage(s.url));
                else cards.push_back(std::move(e));
            }
            BuildLatest(followed);
            const auto saved = SavedStreams("podcasts");
            if (!saved.empty()) AddHeader(Tr(L"Saved Episodes"));
            for (const SavedStream& s : saved) AddSaved(s);
        }
        if (!shows_) return;
        title_->SetText(words_.empty() ? Tr(L"Your Podcasts") : Tr(L"Search results"));
        cards_->visible = !cards.empty();
        shows_->SetEntries(std::move(cards));
    }

    void FillEmpty(EmptyState& e) override {
        if (cards_ && cards_->visible) {
            empty_->visible = false;  // the covers are this page's content too
            return;
        }
        const std::weak_ptr<int> alive = life_;
        if (words_.empty()) {
            e.Set("audio", Tr(L"No podcasts yet"), Tr(L"Type a name in the box above, or paste a link to a show. New episodes of the podcasts you follow appear here."));
        } else if (!net::podcasts::SearchOn()) {
            e.Set("search", Tr(L"Podcast search is off"),
                  Tr(L"Shows are found in the Apple Podcasts directory. Once it is on, what you type here is sent to apple.com. Links to feeds work without it."),
                  {{Tr(L"Turn on"), ButtonKind::Primary, {}, [] { TheApp().config().SetBool("privacy.podcastSearch", true); }}});
        } else if (busy_) {
            e.Set("search", Tr(L"Searching…"), {});
        } else if (failed_) {
            e.Set("search", Tr(L"Couldn't reach Apple Podcasts"), Tr(L"Check your internet connection, then try again."),
                  {{Tr(L"Retry"), ButtonKind::Secondary, "refresh", [this, alive] {
                        if (alive.lock()) Search(words_);
                    }}});
        } else {
            e.Set("search", Tr(L"Nothing found"), Tr(L"Try another name, or paste the address of the show's feed."));
        }
    }

    void ExtraMenu(int index, std::vector<MenuItem>& m) override {
        const Entry* e = EntryAt(index);
        if (!e || e->kind != EntryKind::Media) return;
        m.push_back(MenuItem::Separator());
        if (e->key == "podcasts") {
            AddLinkItems(m, e->key, e->path, e->title);
            return;
        }
        m.push_back(Item(L"Go to Podcast", "audio", [feed = Utf8ToWide(e->key)] { TheApp().Navigate(ShowPage(feed)); }));
        m.push_back(Item(L"Copy Link", "link", [url = e->path] { CopyLink(url); }));
    }

    void Delete(int index) override {
        if (const Entry* e = EntryAt(index); e && e->key == "podcasts") AskRemoveLink(e->key, e->path, e->title);
    }

private:
    void LoadShow(const std::wstring& feed) {
        net::podcasts::Load(feed, kNewest, kAskAgain, [this, alive = std::weak_ptr<int>(life_), feed](Show show, bool) {
            if (!alive.lock() || !show) return;
            loaded_[feed] = std::move(show);
            Refresh();
        });
    }

    void BuildLatest(const std::vector<SavedStream>& followed) {
        struct Row {
            const net::PodcastEpisode* ep;
            const SavedStream* from;
        };
        std::vector<Row> rows;
        for (const SavedStream& s : followed)
            if (const Show& p = loaded_[s.url])
                for (const net::PodcastEpisode& ep : p->episodes) rows.push_back({&ep, &s});
        std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.ep->date > b.ep->date; });
        if (rows.size() > kLatestRows) rows.resize(kLatestRows);
        if (rows.empty()) return;
        AddHeader(Tr(L"Latest Episodes"));
        for (const Row& r : rows) AddEpisode(*r.ep, *loaded_[r.from->url], r.from->url);
    }

    void AddSaved(const SavedStream& s) {
        if (!Matches(s.title + L" " + s.url)) return;
        Entry e;
        e.kind = EntryKind::Media;
        e.audio = true;
        e.path = s.url;
        e.title = s.title.empty() ? s.url : s.title;
        e.icon = "link";
        e.key = "podcasts";
        e.progress = Progress(s.url).progress;
        e.favorite = Favorite(s.url);
        e.ref = static_cast<int>(queue_.size());
        queue_.push_back(MakeQueueItem(s.url, e.title));
        Push(std::move(e));
    }

    void Search(const std::wstring& text) {
        const size_t b = text.find_first_not_of(L" \t");
        words_ = b == std::wstring::npos ? std::wstring() : text.substr(b, text.find_last_not_of(L" \t") - b + 1);
        const uint64_t serial = ++serial_;
        failed_ = false;
        busy_ = !words_.empty() && net::podcasts::SearchOn();
        if (!busy_) found_.clear();
        Refresh();
        if (!busy_) return;
        net::podcasts::Search(words_, [this, alive = std::weak_ptr<int>(life_), serial](bool ok, std::vector<net::PodcastMatch> shows) {
            if (!alive.lock() || serial != serial_) return;
            busy_ = false;
            failed_ = !ok;
            found_ = std::move(shows);
            Refresh();
            scroll_->ScrollTo(0, false);
        });
    }

    void Open(const std::wstring& text) {
        const net::PodcastAddress a = net::ReadPodcastAddress(text);
        if (!a.feed.empty()) {
            // Posted: the new page replaces this one while its box still handles the key.
            if (Host* h = GetHost()) h->Post([feed = a.feed] { TheApp().Navigate(ShowPage(feed)); });
        } else if (!a.appleId.empty()) {
            net::podcasts::Lookup(a.appleId, [alive = std::weak_ptr<int>(life_)](const std::wstring& feed) {
                if (!alive.lock()) return;
                if (feed.empty()) Toast(Tr(L"Couldn't find this show"), "info");
                else TheApp().Navigate(ShowPage(feed));
            });
        } else {
            Search(text);
        }
    }

    void CardMenu(const Entry& e, Point at) {
        const std::wstring feed = e.path, title = e.title;
        const bool on = Follows(feed);
        std::vector<MenuItem> m;
        m.push_back(Item(L"Open", "audio", [feed] { TheApp().Navigate(ShowPage(feed)); }));
        m.push_back(Item(on ? L"Unfollow" : L"Follow", on ? "remove" : "add", [feed, title, on] { Follow(feed, title, !on); }));
        m.push_back(Item(L"Copy Link", "link", [feed] { CopyLink(feed); }));
        ShowContextMenu(GetHost(), at, std::move(m));
    }

    void AskUnfollow(const Entry& e) {
        if (!Follows(e.path)) return;
        ShowConfirm(Tr(L"Unfollow"), Fmt(Tr(L"“{0}” will be removed from your podcasts."), {e.title}), Tr(L"Unfollow"),
                    [feed = e.path, title = e.title] { Follow(feed, title, false); });
    }

    SearchDebounce debounce_;
    Config::Token cfg_ = 0;
    std::map<std::wstring, Show> loaded_;  // by feed; null until read
    std::wstring words_;                   // searched for; empty = the person's own shows
    std::vector<net::PodcastMatch> found_;
    uint64_t serial_ = 0;
    bool busy_ = false, failed_ = false;
    TextBox* box_ = nullptr;
    Widget* cards_ = nullptr;  // the covers with their title; not in the side panel
    Label* title_ = nullptr;
    ItemGrid* shows_ = nullptr;
};

// --- one show --------------------------------------------------------------------------------------------

class ShowEpisodesPage : public EpisodesPage {
public:
    ShowEpisodesPage(const Route& route, bool compact) : EpisodesPage(route, compact), feed_(route.path.substr(8)) {
        key_ = "podcast";
        grid_->thumbs = false;
        if (!compact) {
            toolbar_->gap = 16;
            cover_ = toolbar_->Add<CoverView>();
            auto* text = toolbar_->Add<Widget>();
            text->dir = Dir::Column;
            text->width = Length::Grow();
            text->gap = 4;
            name_ = text->Add<Label>(std::wstring(), TextStyle::Section, Tone::Primary);
            author_ = text->Add<Label>(std::wstring(), TextStyle::Body, Tone::Tertiary);
            name_->width = author_->width = Length::Grow();
            follow_ = toolbar_->Add<Button>(std::wstring());
            follow_->onClick = [this] { Follow(feed_, show_->title, !Follows(feed_)); };
        }
        Load();
        Refresh();
    }

    std::vector<Crumb> Breadcrumbs() const override {
        return {{Tr(L"Network"), Route{Section::Network, {}}}, {Tr(L"Podcasts"), Route{Section::Network, L"podcasts"}},
                {show_ ? show_->title : std::wstring(Tr(L"Podcast")), route_}};
    }

    std::vector<MenuItem> SortMenu() override {
        std::vector<MenuItem> m;
        SortMenuItems(m, {{L"Newest First", "date:desc"}, {L"Oldest First", "date"}});
        return m;
    }

protected:
    unsigned RowColumns() const override { return kColDuration | kColDate; }

    void Build() override {
        toolbar_->visible = show_ && !compact_;
        if (!show_) return;
        queueName_ = show_->title;
        if (!compact_) {
            const bool on = Follows(feed_);
            cover_->image = show_->image;
            name_->SetText(show_->title);
            author_->SetText(show_->author);
            author_->visible = !show_->author.empty();
            follow_->SetText(Tr(on ? L"Unfollow" : L"Follow"));
            follow_->kind = on ? ButtonKind::Secondary : ButtonKind::Primary;
            follow_->icon = on ? "" : "add";
        }
        const auto& list = show_->episodes;
        const bool oldest = SortValue("date:desc") == "date";
        for (size_t i = 0; i < list.size(); ++i) AddEpisode(list[oldest ? list.size() - 1 - i : i], *show_, feed_);
    }

    void FillEmpty(EmptyState& e) override {
        const std::weak_ptr<int> alive = life_;
        if (failed_)
            e.Set("audio", Tr(L"Couldn't read this podcast"), Tr(L"Check your internet connection and the address of the feed, then try again."),
                  {{Tr(L"Retry"), ButtonKind::Secondary, "refresh", [this, alive] {
                        if (alive.lock()) Load();
                    }}});
        else
            e.Set("audio", Tr(show_ ? L"No episodes yet" : L"Loading…"), {});
    }

    void ExtraMenu(int index, std::vector<MenuItem>& m) override {
        const Entry* e = EntryAt(index);
        if (!e || e->kind != EntryKind::Media) return;
        m.push_back(MenuItem::Separator());
        m.push_back(Item(L"Copy Link", "link", [url = e->path] { CopyLink(url); }));
    }

private:
    void Load() {
        failed_ = false;
        net::podcasts::Load(feed_, net::kPodcastEpisodes, kAskAgain, [this, alive = std::weak_ptr<int>(life_)](Show show, bool last) {
            if (!alive.lock()) return;
            if (show) show_ = std::move(show);
            else failed_ = last && !show_;
            Refresh();
        });
    }

    std::wstring feed_;
    Show show_;
    bool failed_ = false;
    CoverView* cover_ = nullptr;
    Label* name_ = nullptr;
    Label* author_ = nullptr;
    Button* follow_ = nullptr;
};

}  // namespace

std::unique_ptr<LibraryView> MakePodcastsPage(const Route& route, bool compact) {
    if (route.path.compare(0, 8, L"podcast:") == 0) return std::make_unique<ShowEpisodesPage>(route, compact);
    return std::make_unique<PodcastsPage>(route, compact);
}

}  // namespace app::lib
