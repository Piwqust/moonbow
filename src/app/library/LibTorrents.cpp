// Torrents: the torrents the user added and the files of one of them. A torrent with one video
// plays on a click; one with several opens its list, and any row plays it with the rest queued.
// Nothing of a torrent's content is on the drive: only what plays is held in memory (src/torrent).
#include "Util.h"
#include "app/Dialogs.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/Torrents.h"
#include "app/dialogs/DialogKit.h"
#include "app/library/Pages.h"
#include "library/History.h"
#include "library/MediaTypes.h"
#include "torrent/TorrentEngine.h"
#include "ui/Host.h"

#include <algorithm>

namespace app::lib {

using namespace ui;
using torrent::Engine;
using TorrentEntry = torrent::Entry;

namespace {

std::wstring NameFor(const TorrentEntry& t) {
    return t.name.empty() ? std::wstring(Tr(L"Magnet link")) : t.name;
}

std::wstring CountVideosOrSongs(const std::vector<torrent::File>& playable) {
    const long long n = static_cast<long long>(playable.size());
    if (!playable.empty() && library::KindOf(playable.front().path) == library::MediaKind::Audio) return CountSongs(n);
    return n == 1 ? std::wstring(Tr(L"1 video")) : Fmt(Tr(L"{0} videos"), {std::to_wstring(n)});
}

void CopyMagnet(const TorrentEntry& t) {
    MainWindow* w = TheApp().main();
    if (!w) return;
    const std::wstring magnet = t.magnet.empty() ? L"magnet:?xt=urn:btih:" + Utf8ToWide(t.hash) : Utf8ToWide(t.magnet);
    dlg::SetClipboardText(w->Hwnd(), magnet);
    Toast(Tr(L"Link copied"), "link");
}

void RemoveTorrent(const std::string& hash) {
    const std::optional<TorrentEntry> t = Engine::Get().Find(hash);
    if (!t) return;
    ShowConfirm(Tr(L"Remove torrent"),
                Fmt(Tr(L"“{0}” will leave the list. Nothing of it is saved on your drive."), {NameFor(*t)}), Tr(L"Remove"),
                [hash] {
                    App& app = TheApp();
                    std::string playing;
                    if (const QueueItem* item = app.queue().CurrentItem();
                        item && torrent::ParseStreamUrl(item->path, &playing, nullptr) && playing == hash &&
                        !app.player().State().idle)
                        app.StopPlayback();
                    Engine::Get().Remove(hash);
                    if (app.route() == Route{Section::Torrents, Utf8ToWide(hash)})
                        app.Navigate(Route{Section::Torrents, {}});
                });
}

class TorrentsPage : public Page {
public:
    TorrentsPage(Route r, bool compact) : Page(r, compact, "torrents") {
        hash_ = WideToUtf8(route_.path);
        modes_ = false;
        list_ = true;
        queueName_ = Tr(L"Torrents");
        if (hash_.empty() && !compact) {
            toolbar_->gap = 16;
            add_ = toolbar_->Add<HubCard>("add", Tr(L"Add Magnet Link"), [] { torrents::ShowAddDialog(); });
            add_->text = Tr(L"Or press Ctrl+V on any library page");
            file_ = toolbar_->Add<HubCard>("file", Tr(L"Open .torrent File"), [] { torrents::OpenFiles(); });
            file_->text = Tr(L"Or drop it onto the window");
            toolbar_->visible = true;
        }
        Refresh();
    }

    // The list shows no count: a season's row is a category, which the header's counter leaves out.
    long long ItemCount() const override { return hash_.empty() ? -1 : Page::ItemCount(); }

    std::vector<Crumb> Breadcrumbs() const override {
        auto c = Page::Breadcrumbs();
        if (!hash_.empty())
            if (const auto t = Engine::Get().Find(hash_)) c.push_back({NameFor(*t), route_});
        return c;
    }

    void OnLayout() override {
        // As on the Network page: two cards side by side need about 290 DIP each.
        if (add_) {
            const bool row = rect.w - content_->pad.H() >= 2 * 290 + 16;
            toolbar_->dir = row ? Dir::Row : Dir::Column;
            toolbar_->gap = row ? 16.0f : 8.0f;
        }
        Page::OnLayout();
    }

    std::vector<MenuItem> MoreMenu() override {
        std::vector<MenuItem> m;
        m.push_back(Item(L"Add Magnet Link…", "add", [] { torrents::ShowAddDialog(); }));
        m.push_back(Item(L"Open .torrent File…", "file", [] { torrents::OpenFiles(); }));
        m.push_back(MenuItem::Separator());
        m.push_back(Item(L"Torrent Settings…", "settings", [] { TheApp().OpenSettings("network", "torrents"); }));
        return m;
    }

protected:
    GridStyle CardStyle() const override { return GridStyle::Rows; }
    // The list: one column at the right edge, as the rows of a season have their count and size there.
    unsigned RowColumns() const override { return hash_.empty() ? kColSize : kColSubtitle | kColDuration | kColSize; }

    void Build() override {
        if (hash_.empty())
            BuildList();
        else
            BuildFiles();
    }

    void FillEmpty(EmptyState& e) override {
        if (!hash_.empty()) {
            e.Set("torrent", Tr(L"Nothing to play here"),
                  Tr(L"This torrent has no video or music in it, or it is no longer in the list."));
            return;
        }
        e.Set("torrent", Tr(L"Add a torrent and watch it"),
              Tr(L"Paste a magnet link or open a .torrent file, and it plays right away. Nothing is saved to your "
                 L"drive: only what plays is held in memory."),
              {{Tr(L"Add magnet link"), ButtonKind::Primary, "add", [] { torrents::ShowAddDialog(); }},
               {Tr(L"Open .torrent file"), ButtonKind::Secondary, "file", [] { torrents::OpenFiles(); }}});
    }

    void Activate(int index) override {
        const Entry* e = EntryAt(index);
        // A file plays through the torrent, so the queue is the torrent's files and no others.
        if (!e || e->kind != EntryKind::Media || !torrents::PlayUrl(e->path)) Page::Activate(index);
    }

    void ShowMenu(int index, Point at) override {
        const Entry* e = EntryAt(index);
        if (!e || !GetHost() || e->key.empty()) return;
        const std::string hash = e->key;
        const std::optional<TorrentEntry> t = Engine::Get().Find(hash);
        if (!t) return;
        std::vector<MenuItem> m;
        std::string parsed;
        int file = -1;
        const bool single = e->kind == EntryKind::Media && torrent::ParseStreamUrl(e->path, &parsed, &file);
        m.push_back(Item(L"Play", "playback", [hash, file] { torrents::Play(hash, file); }));
        if (single) {
            const QueueItem item = MakeQueueItem(e->path, torrents::Title(e->path), e->duration);
            m.push_back(Item(L"Play Next", "next_twotone", [item] { PlayNext({item}); }));
            m.push_back(Item(L"Add to Queue", "queue", [item] { AddToQueue({item}); }));
        } else if (e->kind == EntryKind::Category) {
            m.push_back(Item(L"Show Files", "list", [hash] {
                TheApp().Navigate(Route{Section::Torrents, Utf8ToWide(hash)});
            }));
        }
        m.push_back(MenuItem::Separator());
        const TorrentEntry copy = *t;
        m.push_back(Item(L"Copy Magnet Link", "link", [copy] { CopyMagnet(copy); }));
        m.push_back(Item(L"Remove Torrent", "remove", [hash] { RemoveTorrent(hash); }));
        ShowContextMenu(GetHost(), at, std::move(m));
    }

    void Delete(int index) override {
        const Entry* e = EntryAt(index);
        // Only a torrent is removed, never one file of it.
        if (e && hash_.empty() && !e->key.empty()) RemoveTorrent(e->key);
    }

private:
    // A row for one file of a torrent.
    Entry FileEntry(const TorrentEntry& t, const torrent::File& f) {
        Entry e;
        e.kind = EntryKind::Media;
        e.path = torrent::StreamUrl(t.hash, f.index, f.path);
        e.key = t.hash;
        e.audio = library::KindOf(f.path) == library::MediaKind::Audio;
        e.icon = e.audio ? "music" : "video";
        e.title = torrents::Title(e.path);
        e.size = static_cast<uint64_t>(f.size);
        if (const library::HistoryEntry* h = TheApp().history().Find(e.path)) e.duration = h->duration;
        const HistoryInfo info = Progress(e.path);
        e.progress = info.progress;
        e.watched = info.watched && !e.audio;
        return e;
    }

    void BuildList() {
        const std::vector<TorrentEntry> torrents = Engine::Get().Entries();
        // An empty list has its two buttons in the middle: the cards would say them twice.
        if (add_) toolbar_->visible = !torrents.empty();
        if (!add_) {
            Entry add;
            add.kind = EntryKind::Action;
            add.title = Tr(L"Add Magnet Link");
            add.icon = "add";
            AddAction(std::move(add), [] { torrents::ShowAddDialog(); });
        }
        for (const TorrentEntry& t : torrents) {
            const std::wstring name = NameFor(t);
            if (!Matches(name)) continue;
            const std::vector<torrent::File> playable = torrent::PlayableFiles(t);
            Entry e;
            if (playable.size() == 1) {
                e = FileEntry(t, playable.front());
                e.title = name;
                e.icon = "torrent";
            } else {
                e.key = t.hash;
                e.title = name;
                e.icon = "torrent";
                e.size = static_cast<uint64_t>(t.TotalSize());
                if (!t.HasMetadata()) {
                    e.kind = EntryKind::Action;
                    e.subtitle = Tr(L"The list of files is not here yet: open to try again");
                    const std::string hash = t.hash;
                    AddAction(std::move(e), [hash] { torrents::Play(hash); });
                    continue;
                }
                e.kind = EntryKind::Category;
                e.count = static_cast<int>(playable.size());
                e.subtitle = CountVideosOrSongs(playable) + L" · " + FormatSize(static_cast<uint64_t>(t.TotalSize()));
                AddRoute(std::move(e), Route{Section::Torrents, Utf8ToWide(t.hash)});
                continue;
            }
            Push(std::move(e));
        }
    }

    void BuildFiles() {
        const std::optional<TorrentEntry> t = Engine::Get().Find(hash_);
        if (!t) return;
        queueName_ = NameFor(*t);
        const std::vector<torrent::File> playable = torrent::PlayableFiles(*t);
        if (playable.empty()) return;
        if (filter_.empty()) {
            Entry play;
            play.kind = EntryKind::Action;
            play.title = Tr(t->lastFile >= 0 ? L"Continue watching" : L"Play all");
            play.icon = "playback";
            play.key = hash_;
            const std::string hash = hash_;
            AddAction(std::move(play), [hash] { torrents::Play(hash); });
        }
        std::wstring folder;
        for (const torrent::File& f : playable) {
            Entry e = FileEntry(*t, f);
            // The folder inside the torrent tells seasons apart; the torrent's own name does not.
            std::wstring in = library::ParentFolder(f.path);
            const size_t slash = in.find(L'\\');
            e.subtitle = slash == std::wstring::npos ? std::wstring() : in.substr(slash + 1);
            if (!Matches(e.title + L" " + f.path)) continue;
            Push(std::move(e));
        }
    }

    std::string hash_;  // empty: the list of torrents
    HubCard* add_ = nullptr;
    HubCard* file_ = nullptr;
};

}  // namespace

std::unique_ptr<LibraryView> MakeTorrentsPage(const Route& route, bool compact) {
    return std::make_unique<TorrentsPage>(route, compact);
}

}  // namespace app::lib
