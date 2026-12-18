// What the player shows while nothing is open and Moonbow is only a player (core/Parts.h, HasLibrary): where to
// drop a file, two buttons, and the videos left halfway.
#include "app/Actions.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/library/ItemGrid.h"
#include "app/library/LibraryCommon.h"
#include "app/library/Pages.h"
#include "app/player/Episodes.h"
#include "app/player/PlayerView.h"
#include "torrent/TorrentSource.h"
#include "ui/Painter.h"

namespace app {

using namespace ui;

namespace {

constexpr size_t kCards = 3;
constexpr float kCardW = 193, kCardGap = 20;  // ItemGrid's small video cards
// Under these heights of the picture area the cards, and then the logo, give their room to the buttons.
constexpr float kCardsFrom = 470, kLogoFrom = 250;

class StartView : public lib::EmptyState {
public:
    StartView() {
        Refresh();
        // Not kChangeFile: it comes while the file that closes still counts as loaded.
        playerConn_ = Connect(TheApp().playerChanged, [this](unsigned) {
            if (PS().fileLoaded == loaded_) return;
            loaded_ = !loaded_;
            Refresh();
        });
        libraryConn_ = Connect(TheApp().libraryChanged, [this] { Refresh(); });
        langConn_ = Connect(TheApp().languageChanged, [this] { Refresh(); });
    }

    void OnLayout() override {
        Children().front()->visible = rect.h >= kLogoFrom;
        grid_->visible = rect.h >= kCardsFrom && !grid_->Entries().empty();
        lib::EmptyState::OnLayout();
    }

private:
    void Refresh() {
        if (HasLibrary() || PS().fileLoaded) {
            if (!grid_) Build();
            return;
        }
        Build();
        std::vector<lib::Entry> cards;
        for (const library::HistoryEntry& h : TheApp().history().ContinueWatching(20)) {
            if (cards.size() == kCards) break;
            const bool url = lib::IsUrl(h.path);
            if (url ? torrent::IsStreamUrl(h.path) : !lib::MaybeExists(h.path)) continue;
            lib::Entry e;
            e.path = h.path;
            const std::wstring episode = episodes::Title(h.path);
            e.title = episode.empty() ? lib::MediaTitle(h.path, nullptr, h.title) : episode;
            e.subtitle = Fmt(Tr(L"{0} left"), {lib::FormatDuration(h.duration - h.position)});
            e.icon = url ? "streaming" : "video";
            if (!url) e.image = library::FramePath(h.path, h.position);
            e.progress = h.Progress();
            e.duration = h.duration;
            cards.push_back(std::move(e));
        }
        // As wide as its cards, so one or two stand in the middle too.
        grid_->Parent()->width = Length::Px(static_cast<float>(cards.size()) * (kCardW + kCardGap) - kCardGap);
        grid_->SetEntries(std::move(cards));
    }

    void Build() {
        Set("moonbow", Tr(L"Drop a video or music here"), Tr(L"or open a file, a folder or a link"),
            {{Tr(L"Open file"), ButtonKind::Primary, "file", [] { Run(Action::OpenFile); }},
             {Tr(L"Open folder"), ButtonKind::Secondary, "folder", [] { Run(Action::OpenFolder); }}});
        if (auto* logo = dynamic_cast<IconView*>(Children().front().get())) logo->size = 72;
        auto* box = Add<Widget>();
        box->dir = Dir::Column;
        box->pad = {0, 24, 0, 0};
        grid_ = box->Add<lib::ItemGrid>();
        grid_->SetStyle(lib::GridStyle::VideoCards);
        grid_->smallCards = true;
        grid_->maxRows = 1;
        grid_->stretch = false;
        grid_->clickOpens = true;
        grid_->onActivate = [this](int i) {
            if (const lib::Entry* e = At(i)) TheApp().Open({e->path});
        };
        grid_->onMenu = [this](int i, Point at) {
            const lib::Entry* e = At(i);
            if (!e || !GetHost()) return;
            std::vector<MenuItem> m = lib::MediaMenu(e->path, lib::ShareQueue({lib::MakeQueueItem(e->path)}), 0, {});
            m.push_back(lib::Item(L"Remove from History", "remove", [path = e->path] { lib::RemoveFromHistory(path); }));
            ShowContextMenu(GetHost(), at, std::move(m));
        };
    }

    const lib::Entry* At(int i) const {
        return i >= 0 && i < static_cast<int>(grid_->Entries().size()) ? &grid_->Entries()[static_cast<size_t>(i)] : nullptr;
    }
    static const PlayerState& PS() { return TheApp().player().State(); }

    lib::ItemGrid* grid_ = nullptr;
    bool loaded_ = false;
    ScopedConnection playerConn_, libraryConn_, langConn_;
};

}  // namespace

std::unique_ptr<Widget> CreateStartView() {
    return std::make_unique<StartView>();
}

}  // namespace app
