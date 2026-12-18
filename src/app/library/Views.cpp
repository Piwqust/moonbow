// Library pages: shared page base, folder browsing (Videos / Music folders), Recent and the
#include "ui/Host.h"
// CreateLibraryView factory. Home, Music, Network and Playlists live in Lib*.cpp.
#include "Util.h"
#include "app/Dialogs.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/Shell.h"
#include "app/library/Pages.h"
#include "app/Torrents.h"
#include "torrent/TorrentSource.h"
#include "library/MediaTypes.h"

#include <shellapi.h>
#include <shlwapi.h>

#include <algorithm>

namespace app {

using namespace ui;

namespace lib {

// --- EmptyState ------------------------------------------------------------------------------

EmptyState::EmptyState() {
    dir = Dir::Column;
    align = Align::Center;
    justify = Justify::Center;
    gap = 12;
    pad = Insets::All(24);
    width = Length::Grow();
    height = Length::Grow();
}

void EmptyState::Set(const char* icon, const std::wstring& title, const std::wstring& text, std::vector<Btn> buttons) {
    ClearChildren();
    auto* ic = Add<IconView>(icon ? icon : "info", 48, Tone::Tertiary);
    ic->pad = {0, 0, 0, 4};
    auto* t = Add<Label>(title, TextStyle::Title, Tone::Primary);
    t->halign = HAlign::Center;
    if (!text.empty()) {
        auto* l = Add<Label>(text, TextStyle::Body, Tone::Tertiary);
        l->wrap = true;
        l->maxW = 460;
        l->halign = HAlign::Center;
    }
    if (!buttons.empty()) {
        auto* row = Add<Widget>();
        row->dir = Dir::Row;
        row->gap = 8;
        row->pad = {0, 8, 0, 0};
        for (auto& b : buttons) {
            auto* btn = row->Add<Button>(b.label, b.kind, b.icon);
            // Run after the click: the action usually refreshes the page, which rebuilds this
            // empty state (and destroys the button) while it is still being clicked.
            btn->onClick = [this, action = b.action] {
                if (Host* h = GetHost())
                    h->Post(action);
                else if (action)
                    action();
            };
        }
    }
    InvalidateLayout();
}

Widget* EmptyState::HitTest(float x, float y) {
    Widget* hit = Widget::HitTest(x, y);
    if (hit == this) return nullptr;
    for (Widget* w = hit; w && w != this; w = w->Parent())
        if (w->interactive) return hit;
    return nullptr;
}

// --- ScanBanner --------------------------------------------------------------------------------

namespace {

constexpr double kBannerDelayMs = 1000;  // scans shorter than this never show the banner
constexpr UINT kBannerPollMs = 250;
uint64_t g_bannerHidden = 0;  // the scan generation whose banner the user hid

// The first playable file of the kind in a folder, or in its first subfolders that have one: the
// folder card shows its frame or cover (like a series card) instead of a bare folder glyph.
std::wstring FolderCover(const library::Snapshot& s, const library::FolderNode& f, library::MediaKind kind, int depth = 0) {
    for (int i : f.items) {
        if (i < 0 || static_cast<size_t>(i) >= s.items.size()) continue;
        const library::MediaItem& m = s.items[static_cast<size_t>(i)];
        if ((kind == library::MediaKind::Other || m.kind == kind) && !m.offline && !m.damaged) return m.path;
    }
    if (depth < 2)
        for (int c : f.children)
            if (c >= 0 && static_cast<size_t>(c) < s.folders.size())
                if (std::wstring p = FolderCover(s, s.folders[static_cast<size_t>(c)], kind, depth + 1); !p.empty()) return p;
    return {};
}

}  // namespace

ScanBanner::ScanBanner(bool compact) : compact_(compact) {
    dir = Dir::Row;
    align = Align::Center;
    justify = Justify::End;
    width = Length::Grow();
    interactive = true;  // for the tooltip of a cut-off text
    // The strip lines up with the page content beside it and keeps 12 DIP above it.
    box_ = compact ? Insets{12, 6, 12, 0} : Insets{28, 12, 20, 0};
    const float h = compact ? 36.0f : 40.0f;
    height = Length::Px(box_.t + h);
    pad = {box_.l, box_.t, box_.r + 4, 0};
    visible = false;
    id = "scan-banner";
    if (compact) {
        remove_ = Add<IconButton>("remove", Tr(L"Remove"), 28, 16);
        retry_ = Add<IconButton>("refresh", Tr(L"Retry"), 28, 16);
        hide_ = Add<IconButton>("close", Tr(L"Hide"), 28, 16);
    } else {
        remove_ = Add<Button>(Tr(L"Remove"), ButtonKind::Ghost);
        retry_ = Add<Button>(Tr(L"Retry"), ButtonKind::Ghost);
        hide_ = Add<Button>(Tr(L"Hide"), ButtonKind::Ghost);
    }
    remove_->visible = retry_->visible = false;
    remove_->id = "missing-remove";
    remove_->onClick = [this] { RemoveLibraryRoot(missing_); };
    retry_->id = "missing-retry";
    retry_->onClick = [] { RescanLibrary(); };
    hide_->id = "scan-hide";
    hide_->onClick = [this] {
        g_bannerHidden = TheApp().library().Generation();
        following_ = false;
        StopTimer();
        visible = false;
        InvalidateLayout();
    };
}

ScanBanner::~ScanBanner() {
    StopTimer();
}

void ScanBanner::StopTimer() {
    if (!timer_) return;
    // The window may be going away together with its pages.
    const auto& hosts = Host::All();
    if (timerHost_ && std::find(hosts.begin(), hosts.end(), timerHost_) != hosts.end()) timerHost_->CancelTimer(timer_);
    timer_ = 0;
    timerHost_ = nullptr;
}

void ScanBanner::Update(bool suppressed) {
    suppressed_ = suppressed;
    following_ = TheApp().library().Scanning();
    Poll();
}

void ScanBanner::Attach() {
    if (following_ && !timer_) Poll();
}

void ScanBanner::Poll() {
    library::MediaLibrary& lib = TheApp().library();
    const library::ScanProgress pr = lib.Progress();
    // Hidden for this scan: nothing to follow (the page's refresh at the end calls Update anyway).
    if (!pr.scanning || g_bannerHidden == lib.Generation()) following_ = false;
    if (!following_) {
        StopTimer();
    } else if (!timer_) {
        if (Host* h = GetHost()) {
            timerHost_ = h;
            timer_ = h->StartTimer(kBannerPollMs, [this] { Poll(); }, true);
        }
    }
    const bool scan = following_ && !suppressed_ && g_bannerHidden != lib.Generation() && pr.elapsedMs >= kBannerDelayMs;
    // An unplugged drive is named even on an empty page: the empty state can't tell why.
    const auto snap = lib.Current();
    std::wstring missing = !pr.scanning && !snap->missingRoots.empty() ? snap->missingRoots.front() : std::wstring();
    if (missing != missing_) {
        missing_ = std::move(missing);
        hide_->visible = missing_.empty();
        remove_->visible = retry_->visible = !missing_.empty();
        // The name, not the path: a long path would cut off what to do. The tooltip has the path.
        const std::wstring name = FileNameOf(missing_).empty() ? missing_ : FileNameOf(missing_);
        text_ = missing_.empty() ? std::wstring()
                                 : Fmt(Tr(L"Folder “{0}” is unavailable. Connect the drive or remove it from the library."),
                                       {name});
        fraction_ = -1;
        InvalidateLayout();
    }
    const bool show = scan || !missing_.empty();
    if (scan) {
        std::wstring text;
        float fraction = -1;
        const long long total = static_cast<long long>(pr.total);
        if (pr.counting || pr.total == 0) {
            text = Fmt(Tr(compact_ ? L"Indexing… files found: {0}" : L"Indexing your library… files found: {0}"), {Grouped(total)});
        } else {
            const size_t done = std::min(pr.done, pr.total);
            text = Fmt(Tr(compact_ ? L"Indexing… {0} of {1}" : L"Indexing your library… {0} of {1}"),
                       {Grouped(static_cast<long long>(done)), Grouped(total)});
            fraction = static_cast<float>(static_cast<double>(done) / static_cast<double>(pr.total));
        }
        if (text != text_ || fraction != fraction_) {
            text_ = std::move(text);
            fraction_ = fraction;
            UpdateTip();
            Invalidate();
        }
    }
    if (show != visible) {
        if (show) a11y::Announce(GetHost(), text_);
        visible = show;
        InvalidateLayout();
    }
}

float ScanBanner::TextRight() const {
    return (missing_.empty() ? hide_ : remove_)->rect.x - 8;
}

Rect ScanBanner::Box() const {
    return {rect.x + box_.l, rect.y + box_.t, std::max(0.0f, rect.w - box_.l - box_.r), std::max(0.0f, rect.h - box_.t)};
}

void ScanBanner::OnLayout() {
    Widget::OnLayout();
    UpdateTip();
}

void ScanBanner::UpdateTip() {
    const Rect b = Box();
    const float avail = TextRight() - (b.x + 36);
    const float need = gfx::Text::Get().Measure(text_, compact_ ? TextStyle::Small : TextStyle::Body).width;
    tooltip = !missing_.empty() ? missing_ : hide_->rect.w > 0 && need > avail ? text_ : std::wstring();
}

void ScanBanner::DebugInfo(std::string& out) const {
    if (following_) out += " following";
    if (!missing_.empty()) out += " missing";
    if (timer_) out += " timer";
    if (fraction_ >= 0) out += " value=" + std::to_string(std::round(fraction_ * 100) / 100).substr(0, 4);
}

Widget* ScanBanner::HitTest(float x, float y) {
    if (!visible || !Box().Contains(x, y)) return nullptr;
    return Widget::HitTest(x, y);
}

void ScanBanner::Paint(Painter& p) {
    const Palette& c = P();
    const Rect b = Box();
    p.Fill(b, c.bgPanel, 6);
    p.Stroke(b, c.line, 6);
    p.Icon(missing_.empty() ? "refresh" : "warning", {b.x + 12, b.Cy() - 8, 16, 16}, c.textSecondary);
    const float tx = b.x + 36;
    p.Text(text_, {tx, b.y, std::max(0.0f, TextRight() - tx), b.h}, compact_ ? TextStyle::Small : TextStyle::Body,
           c.textSecondary);
    if (!missing_.empty()) return;
    // The progress along the bottom edge, inside the rounded corners.
    p.PushRoundClip(b, 6);
    p.Fill({b.x, b.Bottom() - 2, b.w, 2}, c.line);
    if (fraction_ > 0) p.Fill({b.x, b.Bottom() - 2, std::round(b.w * fraction_), 2}, c.accent);
    p.PopClip();
}

// --- SectionTitle ------------------------------------------------------------------------------

SectionTitle::SectionTitle(std::wstring t, bool compact) : text(std::move(t)), compact_(compact) {
    interactive = true;
    focusable = true;
    cursor = IDC_HAND;
    height = Length::Px(compact ? 32.0f : 24.0f);
    if (compact) width = Length::Grow();
}

void SectionTitle::Describe(A11y& a) {
    a.name = text;
    a.heading = 2;
}

Size SectionTitle::MeasureContent(float availW, float) {
    const float w = gfx::Text::Get().Measure(text, compact_ ? TextStyle::Body : TextStyle::Section).width;
    return {std::min(availW, w + 5 + 24), compact_ ? 32.0f : 24.0f};
}

void SectionTitle::Paint(Painter& p) {
    const Palette& c = P();
    const bool hot = IsHot();
    // A heading reads primary at rest (VIS-4); hover shows as a plate, as on the compact rows.
    const Color fg = c.textPrimary;
    if (!compact_ && hot) p.Fill({rect.x - 8, rect.y - 4, rect.w + 8, rect.h + 8}, c.hover, 6);
    if (compact_) {
        if (hot) p.Fill({rect.x - 8, rect.y, rect.w + 16, rect.h}, c.hover, 6);
        p.Text(text, {rect.x, rect.y, rect.w - 28, rect.h}, TextStyle::Body, fg);
        p.Icon("chevron_right", {rect.Right() - 22, rect.Cy() - 10, 20, 20}, fg);
    } else {
        const float tw = std::min(rect.w - 29, gfx::Text::Get().Measure(text, TextStyle::Section).width + 1);
        p.Text(text, {rect.x, rect.y - 2, tw, rect.h + 4}, TextStyle::Section, fg);
        p.Icon("chevron_right", {rect.x + tw + 5, rect.Cy() - 12, 24, 24}, fg);
    }
    PaintFocusRing(p, rect.Inset(-2), 4);
}

// --- input guard / first focus -----------------------------------------------------------------

Widget* GuardedHit(ItemGrid* grid, Widget* hit) {
    if (hit && grid && grid->JustOpened()) return grid;
    return hit;
}

void TakeFreeFocus(LibraryView& view, bool compact, bool& done) {
    if (done || compact) return;
    Host* h = view.GetHost();
    if (!h) return;
    done = true;
    if (h->Focus() || h->HasPopup() || TheApp().PlayerShown()) return;
    if (Widget* w = view.InitialFocus())
        if (w->visible) h->SetFocus(w);
}

void MarkSeenIfShown(Section section, bool compact) {
    if (compact || TheApp().PlayerShown()) return;
    if (section == Section::Home || section == Section::Videos || section == Section::Music) TheApp().library().MarkSeen();
}

// --- view state (Back / Forward) -----------------------------------------------------------------

void SaveSelection(const ItemGrid& grid, ViewState& st) {
    const int sel = grid.Selected();
    const auto& v = grid.Entries();
    if (sel < 0 || sel >= static_cast<int>(v.size())) return;
    st.selPath = v[static_cast<size_t>(sel)].path;
    st.selTitle = v[static_cast<size_t>(sel)].title;
    st.within = false;
}

int FindStateEntry(const ItemGrid& grid, const ViewState& st) {
    if (st.selPath.empty() && st.selTitle.empty()) return -1;
    const auto& v = grid.Entries();
    int best = -1;
    size_t bestLen = 0;
    for (size_t i = 0; i < v.size(); ++i) {
        const Entry& e = v[i];
        if (e.kind == EntryKind::Header || e.kind == EntryKind::Columns) continue;
        if (!st.within) {
            if (e.path == st.selPath && e.title == st.selTitle) return static_cast<int>(i);
            continue;
        }
        // The folder that holds the page we came from: the longest path that is a prefix of it.
        const std::wstring& p = e.path;
        if (p.empty() || p.size() > st.selPath.size() || p.size() <= bestLen) continue;
        const bool prefix = _wcsnicmp(p.c_str(), st.selPath.c_str(), p.size()) == 0 &&
                            (p.size() == st.selPath.size() || st.selPath[p.size()] == L'\\' || st.selPath[p.size()] == L'/' ||
                             p.back() == L'\\');
        if (prefix) {
            best = static_cast<int>(i);
            bestLen = p.size();
        }
    }
    return best;
}

bool ApplyViewState(ItemGrid& grid, ScrollView& scroll, const ViewState& st) {
    const int i = FindStateEntry(grid, st);
    if (i >= 0) grid.Select(i, false);
    if (st.scroll >= 0) {
        scroll.ScrollTo(st.scroll, false, false);
    } else if (i >= 0) {
        // Only the item is known (going up a level): bring it into view, a third from the top.
        const Rect r = grid.ItemRect(i);
        if (r.y < scroll.rect.y || r.Bottom() > scroll.rect.Bottom())
            scroll.ScrollTo(scroll.Offset() + r.y - scroll.rect.y - scroll.rect.h / 3, false, false);
    }
    return i >= 0;
}

// --- Page ------------------------------------------------------------------------------------

Widget* Page::HitTest(float x, float y) {
    return GuardedHit(grid_, LibraryView::HitTest(x, y));
}

void Page::OnLayout() {
    LibraryView::OnLayout();
    scan_->Attach();
    if (restorePending_) {
        restorePending_ = false;
        if (!empty_->visible) ApplyViewState(*grid_, *scroll_, pendingState_);
    }
    TakeFreeFocus(*this, compact_, focusTaken_);
}

ViewState Page::SaveState() const {
    ViewState st;
    if (empty_->visible) return st;
    // An offset in a filtered list means nothing in the full one Back shows: the selection
    // alone brings its entry into view.
    if (filter_.empty()) st.scroll = scroll_->Offset();
    SaveSelection(*grid_, st);
    return st;
}

void Page::RestoreState(const ViewState& st) {
    pendingState_ = st;
    restorePending_ = true;
    InvalidateLayout();
}

Page::Page(Route route, bool compact, std::string key) : route_(std::move(route)), compact_(compact), key_(std::move(key)) {
    dir = Dir::Stack;
    align = Align::Stretch;
    // The scan banner sits above the scrolling content and pushes it down while it shows.
    auto* body = Add<Widget>();
    body->dir = Dir::Column;
    body->align = Align::Stretch;
    body->width = Length::Grow();
    body->height = Length::Grow();
    scan_ = body->Add<ScanBanner>(compact);
    scroll_ = body->Add<ScrollView>();
    content_ = scroll_->SetContent<Widget>();
    content_->dir = Dir::Column;
    content_->width = Length::Grow();
    content_->pad = compact ? Insets{12, 6, 12, 16} : Insets{28, 20, 20, 32};
    content_->gap = 0;

    toolbar_ = content_->Add<Widget>();
    toolbar_->dir = Dir::Row;
    toolbar_->align = Align::Center;
    toolbar_->gap = 8;
    toolbar_->width = Length::Grow();
    toolbar_->pad = {0, 0, 0, compact ? 12.0f : 24.0f};
    toolbar_->visible = false;

    grid_ = content_->Add<ItemGrid>();
    grid_->onActivate = [this](int i) { Activate(i); };
    grid_->onMenu = [this](int i, Point at) { ShowMenu(i, at); };
    grid_->onDelete = [this](int i) { Delete(i); };
    grid_->onMove = [this](int from, int to) { Move(from, to); };
    grid_->onSort = [this](const std::string& value) { SetSort(value); };
    grid_->multiSelect = true;

    empty_ = Add<EmptyState>();
    empty_->visible = false;

    libConn_ = Connect(TheApp().libraryChanged, [this] { Refresh(); });
    playerConn_ = Connect(TheApp().playerChanged, [this](unsigned m) {
        // Watched progress and history change when a file starts or stops. Behind the player
        // screen nobody sees the page: rebuild it when the library shows again, not on every
        // track of an album (a 20 000-song list costs a few hundred ms).
        if (!(m & kChangeFile)) return;
        // The player about to show (App::PlayerPending) counts: the page must not change just before.
        if (!compact_ && (TheApp().PlayerShown() || TheApp().PlayerPending())) stale_ = true;
        else Refresh();
    });
    screenConn_ = Connect(TheApp().screenChanged, [this] {
        if (stale_ && !TheApp().PlayerShown()) Refresh();
        else MarkSeenIfShown(route_.section, compact_);
    });
}

Page::~Page() = default;

std::vector<Crumb> Page::Breadcrumbs() const {
    return {{Tr(SectionName(route_.section)), Route{route_.section, {}}}};
}

void Page::SetViewMode(ViewMode m) {
    list_ = m == ViewMode::List;
    SetListModeFor(key_, list_);
    Refresh();
}

void Page::SetFilter(const std::wstring& text) {
    searchDebounce_.Run(this, text, [this, text] {
        if (text == filter_) return;
        filter_ = text;
        Refresh();
        if (scroll_) scroll_->ScrollTo(0, false);
    });
}

GridStyle Page::CurrentStyle() const {
    if (compact_) return GridStyle::CompactRows;
    return list_ ? GridStyle::Rows : CardStyle();
}

int Page::Push(Entry e) {
    entries_.push_back(std::move(e));
    nextRoutes_.emplace_back();
    nextActions_.emplace_back();
    return static_cast<int>(entries_.size()) - 1;
}

int Page::AddRoute(Entry e, Route target) {
    const int i = Push(std::move(e));
    nextRoutes_[static_cast<size_t>(i)] = std::move(target);
    return i;
}

void Page::SetSubtitle(int index, std::wstring text) {
    if (index >= 0 && index < static_cast<int>(entries_.size())) entries_[static_cast<size_t>(index)].subtitle = std::move(text);
}

int Page::AddAction(Entry e, std::function<void()> action) {
    e.kind = e.kind == EntryKind::Media ? EntryKind::Action : e.kind;
    const int i = Push(std::move(e));
    nextActions_[static_cast<size_t>(i)] = std::move(action);
    return i;
}

void Page::AddHeader(const std::wstring& title, const std::wstring& right) {
    Entry e;
    e.kind = EntryKind::Header;
    e.title = title;
    e.subtitle = right;
    Push(std::move(e));
}

void Page::AddColumns(const std::string& sort, std::initializer_list<Column> columns) {
    if (!list_ || compact_) return;
    for (const Column& c : columns) heads_[c.head] = {Tr(c.label), c.sort};
    headSort_ = sort;
    Entry e;
    e.kind = EntryKind::Columns;
    Push(std::move(e));
}

HistoryInfo Page::Progress(const std::wstring& path) const {
    auto it = history_.find(library::PathKey(path));
    return it == history_.end() ? HistoryInfo{} : it->second;
}

bool Page::Favorite(const std::wstring& path) const {
    return !favorites_.empty() && favorites_.count(library::PathKey(path)) > 0;
}

bool Page::Matches(const std::wstring& text) const {
    return folded_.empty() || library::FoldedContains(library::SearchFold(text), folded_);
}

int Page::AddMedia(const library::MediaItem& m) {
    Entry e;
    e.kind = EntryKind::Media;
    e.path = m.path;
    e.audio = m.kind == library::MediaKind::Audio;
    e.title = MediaTitle(m.path, &m);
    if (e.audio) {
        // G-08: a card of an untagged song leaves its second line empty instead of repeating
        // "Unknown artist" under every cover; list columns still say it.
        e.subtitle = !m.artist.empty() || list_ || compact_ ? ArtistLabel(m.artist) : std::wstring();
        e.extra = AlbumLabel(m.album);
    }
    if (!m.offline) e.image = m.path;
    e.icon = e.audio ? "music" : "video";
    e.duration = m.duration;
    e.size = m.size;
    e.date = m.mtime;
    const HistoryInfo h = Progress(m.path);
    e.progress = h.progress;
    e.watched = h.watched && !e.audio;
    e.favorite = Favorite(m.path);
    e.damaged = m.damaged;
    e.isNew = ShowsNew(m, h.played);
    e.track = m.track;
    e.ref = static_cast<int>(queue_.size());
    queue_.push_back(MakeQueueItem(m.path, e.audio ? m.DisplayTitle() : std::wstring(), m.duration));
    return Push(std::move(e));
}

Entry Page::FolderEntry(const library::FolderNode& f, library::MediaKind kind) const {
    Entry e;
    e.kind = EntryKind::Folder;
    e.title = f.name.empty() ? f.path : f.name;
    e.path = f.path;
    e.icon = "folder";
    // What the folder page shows: its subfolders with such media plus its own files, the same
    // rule as the page's item count (not the files of all subfolders).
    auto has = [kind](const library::FolderNode& n) {
        return kind == library::MediaKind::Audio   ? n.totalAudios > 0
               : kind == library::MediaKind::Video ? n.totalVideos > 0
                                                   : n.totalAudios + n.totalVideos > 0;
    };
    int n = static_cast<int>(kind == library::MediaKind::Audio   ? f.audios
                             : kind == library::MediaKind::Video ? f.videos
                                                                 : f.audios + f.videos);
    if (snap_)
        for (int c : f.children)
            if (c >= 0 && static_cast<size_t>(c) < snap_->folders.size() && has(snap_->folders[static_cast<size_t>(c)])) ++n;
    e.count = n;
    if (snap_) e.image = FolderCover(*snap_, f, kind);
    return e;
}

const Entry* Page::EntryAt(int index) const {
    const auto& v = grid_->Entries();
    return index >= 0 && index < static_cast<int>(v.size()) ? &v[static_cast<size_t>(index)] : nullptr;
}

const Route* Page::RouteAt(int index) const {
    if (index < 0 || index >= static_cast<int>(routes_.size())) return nullptr;
    const Route& r = routes_[static_cast<size_t>(index)];
    return r.path.empty() && r.section == Section::Home ? nullptr : &r;
}

void Page::Refresh() {
    stale_ = false;
    App& app = TheApp();
    snap_ = app.library().Current();
    folded_ = filter_.empty() ? std::wstring() : library::SearchFold(filter_);
    grid_->highlight = folded_;
    history_.clear();
    for (const library::HistoryEntry& h : app.history().Entries()) {
        HistoryInfo info;
        info.played = true;
        const double p = h.Progress();
        if (h.duration > 0 && p >= 0.95) {
            info.watched = true;
            info.progress = 1;
        } else if (p > 0.02) {
            info.progress = p;
        }
        history_.emplace(library::PathKey(h.path), info);
    }
    favorites_.clear();
    for (const std::wstring& f : app.favorites().All()) favorites_.insert(library::PathKey(f));
    entries_.clear();
    nextRoutes_.clear();
    nextActions_.clear();
    queue_.clear();
    for (ColumnTitle& h : heads_) h = {};
    headSort_.clear();
    Build();

    // Content = everything but group titles and "Add…" actions. The header counts the items
    // themselves, not the category tiles of a hub (Music, Network), which hides the count.
    long long n = 0, categories = 0;
    bool actions = false;
    for (const Entry& e : entries_) {
        if (e.kind == EntryKind::Header || e.kind == EntryKind::Columns) continue;
        if (e.kind == EntryKind::Action) {
            actions = true;
            continue;
        }
        if (e.kind == EntryKind::Category)
            ++categories;
        else
            ++n;
    }
    const bool empty = n + categories == 0;
    count_ = n == 0 && categories > 0 ? -1 : n;
    // One composition when there's nothing to show: the empty state with its buttons, not the
    // "+" tile beside it. The side panel has no room for the empty state and keeps the rows.
    const bool showEmpty = empty && !(actions && compact_);
    if (showEmpty && filter_.empty()) count_ = -1;  // "0 items" above "No playlists yet" says nothing
    if (showEmpty) {
        entries_.clear();
        nextRoutes_.clear();
        nextActions_.clear();
    }
    routes_ = std::move(nextRoutes_);
    actions_ = std::move(nextActions_);
    grid_->SetStyle(CurrentStyle());
    grid_->columns = compact_ ? kColDuration : RowColumns();
    grid_->reorderable = Reorderable() && filter_.empty();
    for (int h = 0; h < kHeadCount; ++h) grid_->heads[h] = heads_[h];
    grid_->sort = headSort_;
    grid_->a11yName = queueName_;  // the list is what "Play All" queues: "Songs", the album, "History"
    grid_->SetEntries(std::move(entries_));
    entries_.clear();

    scan_->Update(showEmpty);  // the empty state explains the scan itself
    MarkSeenIfShown(route_.section, compact_);

    empty_->visible = showEmpty;
    if (showEmpty) {
        if (!filter_.empty())
            FillNoMatch(*empty_);
        else
            FillEmpty(*empty_);
    }
    InvalidateLayout();
    headerChanged.Emit();
}

// A tab or folder that has no match is often not where the file is: Music opens on Albums, and
// "track" names songs. Say what the rest of the library has and go there with the same query (UX-3).
void Page::FillNoMatch(EmptyState& e) {
    const std::wstring q = ShortQuery(filter_);
    const library::MediaKind kind = route_.section == Section::Music    ? library::MediaKind::Audio
                                    : route_.section == Section::Videos ? library::MediaKind::Video
                                                                        : library::MediaKind::Other;
    const size_t all = snap_ && kind != library::MediaKind::Other ? snap_->Search(filter_).size() : 0;
    if (all == 0) {
        e.Set("search", Tr(L"Nothing found"),
              Fmt(Tr(L"No matches for “{0}” here. Try a shorter or different\u00A0word."), {q}));
        return;
    }
    // Posted: the new page replaces this one, and with it the button whose click runs.
    auto searchIn = [text = filter_](Route r) {
        return [text, r] {
            MainWindow* w = TheApp().main();
            if (!w) return;
            w->Post([w, text, r] {
                TheApp().Navigate(r);
                if (w->library()) w->library()->Search(text);
            });
        };
    };
    std::vector<EmptyState::Btn> buttons;
    const size_t songs = kind == library::MediaKind::Audio ? snap_->Search(filter_, kind).size() : 0;
    const bool toSongs = songs > 0 && route_.path != L"songs";
    if (toSongs)
        buttons.push_back({Tr(L"Show in “Songs”"), ButtonKind::Primary, "songs", searchIn(Route{Section::Music, L"songs"})});
    buttons.push_back({Tr(L"Search the whole library"), toSongs ? ButtonKind::Secondary : ButtonKind::Primary, "search",
                       searchIn(Route{Section::Home, {}})});
    const std::wstring found = toSongs ? CountSongs(static_cast<long long>(songs)) : CountFiles(static_cast<long long>(all));
    e.Set("search", Tr(L"Nothing found here"),
          Fmt(Tr(L"No matches for “{0}” on this page. In the library: {1}."), {q, found}), std::move(buttons));
}

void Page::FillEmpty(EmptyState& e) {
    e.Set(SectionIcon(route_.section), Tr(L"Nothing here yet"), {});
}

void Page::Activate(int index) {
    const Entry* e = EntryAt(index);
    if (!e) return;
    if (index < static_cast<int>(actions_.size()) && actions_[static_cast<size_t>(index)]) {
        auto action = actions_[static_cast<size_t>(index)];
        action();
        return;
    }
    if (const Route* r = RouteAt(index)) {
        TheApp().Navigate(*r);
        return;
    }
    if (e->kind == EntryKind::Media && e->ref >= 0) PlayQueue(queue_, e->ref, queueName_);
}

std::vector<QueueItem> Page::FolderQueue(const std::wstring& folder, library::MediaKind kind) const {
    std::vector<QueueItem> q;
    if (!snap_) return q;
    auto items = snap_->ItemsIn(folder, true);
    library::SortItems(items, library::SortKey::Name);
    // Group by subfolder order: ItemsIn already walks folders in natural order; keep paths sorted.
    std::stable_sort(items.begin(), items.end(), [](const library::MediaItem* a, const library::MediaItem* b) {
        return StrCmpLogicalW(a->folder.c_str(), b->folder.c_str()) < 0;
    });
    for (const library::MediaItem* m : items)
        if (kind == library::MediaKind::Other || m->kind == kind)
            q.push_back(MakeQueueItem(m->path, m->kind == library::MediaKind::Audio ? m->DisplayTitle() : std::wstring(),
                                      m->duration));
    return q;
}

std::vector<MenuItem> Page::FolderMenu(const std::wstring& folder, library::MediaKind kind, Section section) const {
    std::vector<MenuItem> m;
    const SharedQueue q = ShareQueue(FolderQueue(folder, kind));
    const std::wstring name = FileNameOf(folder).empty() ? folder : FileNameOf(folder);
    m.push_back(Item(L"Open", "folder", [folder, section] { TheApp().Navigate(Route{section, folder}); }));
    m.push_back(Item(L"Play All", "playback", [q, name] { PlayQueue(*q, 0, name); }, !q->empty()));
    m.push_back(Item(L"Add to Queue", "queue", [q] { AddToQueue(*q); }, !q->empty()));
    MenuItem pl = Item(L"Add to Playlist", "playlist", nullptr, !q->empty());
    if (!q->empty()) pl.submenu = AddToPlaylistMenu(q);
    m.push_back(std::move(pl));
    if (kind == library::MediaKind::Video) {
        m.push_back(Item(L"Add Subtitles…", "subtitles", [folder] { ShowAddSubtitlesDialog(folder); }, !q->empty()));
        AddSeriesItems(m, folder, true);
    }
    m.push_back(MenuItem::Separator());
    m.push_back(Item(L"Show in File Explorer", "open", [folder] { ui::Host::ShellOpen(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }));
    const auto& roots = TheApp().library().Roots();
    if (std::any_of(roots.begin(), roots.end(), [&](const std::wstring& r) { return SamePath(r, folder); })) {
        m.push_back(MenuItem::Separator());
        m.push_back(Item(L"Remove from Library", "remove", [folder, name] {
            ShowConfirm(Tr(L"Remove folder from library"),
                        Fmt(Tr(L"“{0}” will no longer appear in Moonbow. The files stay on your disk."), {name}),
                        Tr(L"Remove"), [folder] { RemoveLibraryRoot(folder); });
        }));
    }
    return m;
}

void Page::ShowMenu(int index, Point at) {
    const Entry* e = EntryAt(index);
    if (!e || !GetHost()) return;
    std::vector<MenuItem> items;
    // Several selected files (Ctrl/Shift+click): the menu acts on all of them (UX-11).
    const std::vector<int> sel = grid_->Selection();
    std::vector<QueueItem> picked;
    if (sel.size() > 1)
        for (int i : sel)
            if (const Entry* s = EntryAt(i); s && s->kind == EntryKind::Media && s->ref >= 0 && s->ref < static_cast<int>(queue_.size()))
                picked.push_back(queue_[static_cast<size_t>(s->ref)]);
    if (picked.size() > 1) {
        const SharedQueue q = ShareQueue(std::move(picked));
        const std::wstring name = queueName_;
        items.push_back(Item(L"Play", "playback", [q, name] { PlayQueue(*q, 0, name); }));
        items.push_back(Item(L"Play Next", "next_twotone", [q] { PlayNext(*q); }));
        items.push_back(Item(L"Add to Queue", "queue", [q] { AddToQueue(*q); }));
        MenuItem pl = Item(L"Add to Playlist", "playlist", nullptr);
        pl.submenu = AddToPlaylistMenu(q);
        items.push_back(std::move(pl));
        AddTagsItem(items, *q);
        ExtraSelectionMenu(sel, items);
    } else {
        if (e->kind == EntryKind::Media) {
            items = MediaMenu(e->path, ShareQueue(queue_), e->ref, queueName_);
        } else if (e->kind == EntryKind::Folder) {
            const Route* r = RouteAt(index);
            const Section sec = r ? r->section : route_.section;
            items = FolderMenu(e->path, sec == Section::Music ? library::MediaKind::Audio : library::MediaKind::Video, sec);
        }
        ExtraMenu(index, items);
    }
    if (!items.empty()) ShowContextMenu(GetHost(), at, std::move(items));
}

std::string Page::SortValue(const std::string& fallback) const {
    return TheApp().UiValue("sort." + key_, fallback);
}

void Page::SetSort(const std::string& value) {
    TheApp().SetUiValue("sort." + key_, value);
    Refresh();
}

void Page::SortMenuItems(std::vector<MenuItem>& out, const std::vector<std::pair<const wchar_t*, std::string>>& options,
                         const std::string& fallback) {
    const std::string cur = SortValue(!fallback.empty() || options.empty() ? fallback : options.front().second);
    for (const auto& [label, value] : options) {
        MenuItem m;
        m.label = Tr(label);
        m.radio = true;
        m.checked = cur == value;
        const std::string v = value;
        m.action = [this, v] { SetSort(v); };
        out.push_back(std::move(m));
    }
}

void Page::SortMedia(std::vector<const library::MediaItem*>& items, const std::string& sort) const {
    const bool desc = sort.size() > 5 && sort.compare(sort.size() - 5, 5, ":desc") == 0;
    const std::string k = desc ? sort.substr(0, sort.size() - 5) : sort;
    auto byText = [&](auto get) {
        std::stable_sort(items.begin(), items.end(), [&](const library::MediaItem* a, const library::MediaItem* b) {
            const std::wstring& x = get(a);
            const std::wstring& y = get(b);
            if (x.empty() != y.empty()) return y.empty();  // untagged last
            const int c = StrCmpLogicalW(x.c_str(), y.c_str());
            return desc ? c > 0 : c < 0;
        });
    };
    if (k == "date") {
        library::SortItems(items, library::SortKey::Date, desc);
    } else if (k == "size") {
        library::SortItems(items, library::SortKey::Size, desc);
    } else if (k == "duration") {
        library::SortItems(items, library::SortKey::Duration, desc);
    } else if (k == "title") {
        library::SortItems(items, library::SortKey::Name);
        byText([](const library::MediaItem* m) -> const std::wstring& { return m->DisplayTitle(); });
    } else if (k == "artist") {
        library::SortItems(items, library::SortKey::Name);
        byText([](const library::MediaItem* m) -> const std::wstring& { return m->artist; });
    } else if (k == "album") {
        library::SortItems(items, library::SortKey::Name);
        byText([](const library::MediaItem* m) -> const std::wstring& { return m->album; });
    } else if (k == "track") {
        library::SortItems(items, library::SortKey::Track, desc);  // album, disc, track, title
    } else if (k == "unwatched" || k == "watched") {
        library::SortItems(items, library::SortKey::Name);
        const bool watchedFirst = k == "watched";
        std::stable_partition(items.begin(), items.end(), [&](const library::MediaItem* m) {
            return Progress(m->path).watched == watchedFirst;
        });
    } else {
        library::SortItems(items, library::SortKey::Name, desc);
    }
}

std::vector<Crumb> FolderCrumbs(const library::Snapshot& snap, Section section, const std::wstring& folder,
                                const std::wstring& sectionRoot) {
    std::vector<Crumb> out;
    out.push_back({Tr(SectionName(section)), Route{section, section == Section::Music ? LastMusicTab() : std::wstring()}});
    int idx = snap.FindFolder(folder);
    std::vector<Crumb> chain;
    for (int guard = 0; idx >= 0 && guard < 256; ++guard) {
        const library::FolderNode& f = snap.folders[static_cast<size_t>(idx)];
        if (!sectionRoot.empty() && SamePath(f.path, sectionRoot)) break;  // shown as the section itself
        chain.push_back({f.name.empty() ? f.path : f.name, Route{section, f.path}});
        idx = f.parent;
    }
    if (chain.empty() && !folder.empty() && snap.FindFolder(folder) < 0) chain.push_back({FileNameOf(folder).empty() ? folder : FileNameOf(folder), Route{section, folder}});
    out.insert(out.end(), chain.rbegin(), chain.rend());
    return out;
}

// --- Folder page (Videos and Music folders) -------------------------------------------------------

namespace {

class FolderPage : public Page {
public:
    FolderPage(Route r, bool compact)
        : Page(r, compact, r.section == Section::Music ? "music.folders" : "videos"),
          kind_(r.section == Section::Music ? library::MediaKind::Audio : library::MediaKind::Video) {
        list_ = ListModeFor(key_, false);
        const std::wstring name = FileNameOf(route_.path);
        queueName_ = route_.path.empty() ? std::wstring(Tr(SectionName(route_.section))) : name;
        if (kind_ == library::MediaKind::Video) {
            // The folder browser is the Videos page's third tab.
            tabs_ = route_.path.empty();
            if (tabs_) AddVideoTabs(toolbar_, 2);
            // A folder of episodes gets "Continue S01E02" and "Play All", like an album page.
            next_ = toolbar_->Add<Button>(L"", ButtonKind::Primary, "play");
            next_->onClick = [this] {
                if (nextRef_ >= 0) PlayQueue(queue_, nextRef_, queueName_);
            };
            if (!compact) {
                all_ = toolbar_->Add<Button>(Tr(L"Play All"), ButtonKind::Secondary, "playback");
                all_->onClick = [this] {
                    if (!episodeQueue_.empty()) PlayQueue(episodeQueue_, 0, queueName_);
                };
            }
        }
        Refresh();
    }

    std::vector<Crumb> Breadcrumbs() const override {
        auto c = route_.path.empty() || !snap_ ? Page::Breadcrumbs()
                                               : FolderCrumbs(*snap_, route_.section, route_.path, SoleRoot());
        // Up from a folder leads to the folder browser, not to the last Videos tab.
        if (kind_ == library::MediaKind::Video) c.front().route.path = L"folders";
        return c;
    }

    std::vector<MenuItem> SortMenu() override {
        std::vector<MenuItem> m;
        std::vector<std::pair<const wchar_t*, std::string>> o = {
            {L"Title A-Z", "name"},          {L"Title Z-A", "name:desc"},     {L"Newest First", "date:desc"},
            {L"Oldest First", "date"},       {L"Largest First", "size:desc"}, {L"Smallest First", "size"},
            {L"Longest First", "duration:desc"}, {L"Shortest First", "duration"}};
        if (kind_ == library::MediaKind::Video)
            o.insert(o.begin(), {{L"Unwatched First", "unwatched"}, {L"Watched First", "watched"}});
        // "Title A-Z" stays the default although unwatched comes first in the list.
        SortMenuItems(m, o, "name");
        return m;
    }

    std::vector<MenuItem> MoreMenu() override {
        std::vector<MenuItem> m;
        const std::wstring path = Folder();
        if (!path.empty()) {
            const SharedQueue q = ShareQueue(FolderQueue(path, kind_));
            const std::wstring name = FileNameOf(path);
            m.push_back(Item(L"Play All", "playback", [q, name] { PlayQueue(*q, 0, name); }, !q->empty()));
            m.push_back(Item(L"Show in File Explorer", "open",
                             [path] { ui::Host::ShellOpen(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }));
            if (kind_ == library::MediaKind::Video) AddSeriesItems(m, path, true);
            m.push_back(MenuItem::Separator());
        }
        m.push_back(Item(L"Rescan Library", "refresh", [] { RescanLibrary(); }, !TheApp().library().Scanning()));
        m.push_back(LibraryFoldersItem());
        MenuItem hidden = Item(L"Show Hidden Files", "view", [] {
            Config& cfg = TheApp().config();
            cfg.SetBool("library.showHidden", !cfg.GetBool("library.showHidden"));
        });
        hidden.checked = TheApp().config().GetBool("library.showHidden");
        m.push_back(std::move(hidden));
        return m;
    }

protected:
    GridStyle CardStyle() const override {
        return kind_ == library::MediaKind::Audio ? GridStyle::SquareCards : GridStyle::VideoCards;
    }
    unsigned RowColumns() const override {
        return kind_ == library::MediaKind::Audio ? (kColSubtitle | kColDuration | kColSize)
                                                  : (kColDuration | kColSize | kColDate);
    }

    void Build() override {
        if (!snap_) return;
        const bool video = kind_ == library::MediaKind::Video;
        const std::string sort = SortValue("name");
        const bool desc = sort == "name:desc";

        const std::wstring path = Folder();
        nextRef_ = -1;
        episodeQueue_.clear();
        UpdateToolbar();
        if (video)
            AddColumns(sort, {{kHeadTitle, L"Title", "name"},
                              {kHeadDuration, L"Length", "duration"},
                              {kHeadSize, L"Size", "size"},
                              {kHeadDate, L"Modified", "date"}});
        else
            AddColumns(sort, {{kHeadTitle, L"Title", "name"},
                              {kHeadSubtitle, L"Artist", ""},
                              {kHeadDuration, L"Length", "duration"},
                              {kHeadSize, L"Size", "size"}});
        if (!filter_.empty()) {
            std::vector<const library::MediaItem*> items;
            if (path.empty()) {
                items = snap_->Search(filter_, kind_);
            } else {
                for (const library::MediaItem* m : snap_->ItemsIn(path, true))
                    if (m->kind == kind_ && library::FoldedContains(m->searchKey, folded_)) items.push_back(m);
                for (const library::FolderNode* f : snap_->Children(path))
                    if (Matches(f->name) && (video ? f->totalVideos : f->totalAudios) > 0)
                        AddRoute(FolderEntry(*f, kind_), Route{route_.section, f->path});
            }
            SortMedia(items, sort);
            for (const library::MediaItem* m : items) AddMedia(*m);
            UpdateToolbar();
            return;
        }

        // The side panel's landing level leads with the design's "Add folder" row. The page keeps it
        // in the header's "⋯" menu (and the empty state): a tile beside the folders read as one more
        // item that the header's count left out, and filled a narrow window on its own.
        const bool landing = route_.path.empty() || SamePath(path, SoleRoot());
        if (landing && compact_) {
            Entry add;
            add.kind = EntryKind::Action;
            add.title = Tr(L"Add folder");
            add.icon = "add";
            AddAction(std::move(add), [] { AddFolderToLibrary(); });
        }

        if (path.empty()) {
            auto roots = snap_->Roots();
            if (desc) std::reverse(roots.begin(), roots.end());
            for (const library::FolderNode* f : roots) {
                // A music-only folder doesn't belong on the Videos page (and vice versa).
                if ((video ? f->totalVideos : f->totalAudios) == 0) continue;
                Entry e = FolderEntry(*f, kind_);
                if (compact_ || list_) e.subtitle = f->path;
                AddRoute(std::move(e), Route{route_.section, f->path});
            }
            return;
        }

        const library::FolderNode* folder = snap_->Folder(path);
        if (!folder) {
            UpdateToolbar();
            return;
        }
        auto children = snap_->Children(path);
        if (desc) std::reverse(children.begin(), children.end());
        for (const library::FolderNode* f : children)
            if ((video ? f->totalVideos : f->totalAudios) > 0) AddRoute(FolderEntry(*f, kind_), Route{route_.section, f->path});
        std::vector<const library::MediaItem*> items;
        for (int i : folder->items) {
            const library::MediaItem& m = snap_->items[static_cast<size_t>(i)];
            if (m.kind == kind_) items.push_back(&m);
        }
        SortMedia(items, sort);
        if (!(video && sort == "name" && AddEpisodes(items)))
            for (const library::MediaItem* m : items) AddMedia(*m);
        UpdateToolbar();
    }

    // Episodes ("Show S01E02", "Show 1x02") grouped by show and season, in episode order, with
    // the rest of the folder after them. False (nothing added) when fewer than two files are episodes.
    bool AddEpisodes(const std::vector<const library::MediaItem*>& items) {
        struct Ep {
            const library::MediaItem* m;
            library::EpisodeInfo info;
            std::wstring showKey;
        };
        std::vector<Ep> eps;
        std::vector<const library::MediaItem*> rest;
        for (const library::MediaItem* m : items) {
            library::EpisodeInfo info;
            // Where the person has spoken the library's own reading decides, as on the Shows tab.
            const bool episode = library::SeriesOverrideOf(m->path, nullptr) ? library::ParseEpisodePath(m->path, &info)
                                                                             : library::ParseEpisode(m->name, &info);
            if (episode)
                eps.push_back({m, info, library::SearchFold(info.show)});
            else
                rest.push_back(m);
        }
        if (eps.size() < 2) return false;
        std::stable_sort(eps.begin(), eps.end(), [](const Ep& a, const Ep& b) {
            if (a.showKey != b.showKey) return StrCmpLogicalW(a.showKey.c_str(), b.showKey.c_str()) < 0;
            if (a.info.season != b.info.season) return a.info.season < b.info.season;
            return a.info.episode < b.info.episode;
        });
        std::wstring lastShow = L"\x01";
        int lastSeason = -1;
        const library::MediaItem* firstOpen = nullptr;  // first episode not watched to the end
        for (const Ep& ep : eps) {
            if (ep.showKey != lastShow || ep.info.season != lastSeason) {
                const std::wstring season = Fmt(Tr(L"Season {0}"), static_cast<long long>(ep.info.season));
                AddHeader(ep.info.show.empty() ? season : ep.info.show + L" · " + season);
                lastShow = ep.showKey;
                lastSeason = ep.info.season;
            }
            AddMedia(*ep.m);
            const HistoryInfo h = Progress(ep.m->path);
            if (!firstOpen && !h.watched) {
                firstOpen = ep.m;
                nextRef_ = static_cast<int>(queue_.size()) - 1;
                wchar_t code[32];
                swprintf_s(code, L"S%02dE%02d", ep.info.season, ep.info.episode);
                nextLabel_ = h.progress > 0 ? Fmt(Tr(L"Continue {0}"), {std::wstring(code)})
                                            : Fmt(Tr(L"Play {0}"), {std::wstring(code)});
            }
        }
        episodeQueue_ = queue_;
        if (!rest.empty()) AddHeader(Tr(L"Other videos"));
        for (const library::MediaItem* m : rest) AddMedia(*m);
        return true;
    }

    void UpdateToolbar() {
        if (!next_) return;
        const bool show = nextRef_ >= 0;
        toolbar_->visible = show || tabs_;
        next_->visible = show;
        if (all_) all_->visible = show;
        if (show) next_->SetText(nextLabel_);
    }

    void FillEmpty(EmptyState& e) override {
        App& app = TheApp();
        const bool scanning = app.library().Scanning();
        const bool video = kind_ == library::MediaKind::Video;
        if (route_.path.empty()) {
            if (app.library().Roots().empty()) {
                e.Set("new-folder", Tr(L"Add your media folders"),
                      video ? Tr(L"Moonbow shows the videos from the folders you add. Nothing is moved or copied.")
                            : Tr(L"Moonbow shows the music from the folders you add. Nothing is moved or copied."),
                      {{Tr(L"Add folder"), ButtonKind::Primary, "new-folder", [] { AddFolderToLibrary(); }},
                       {Tr(L"Open file"), ButtonKind::Secondary, "file", [] { TheApp().OpenFileDialog(); }}});
            } else if (scanning) {
                e.Set("refresh", Tr(L"Scanning your folders…"), Tr(L"Files appear here as soon as they are found."));
            } else {
                e.Set(video ? "videos" : "songs", video ? Tr(L"No videos found") : Tr(L"No music found"),
                      Tr(L"The library folders don't contain supported files yet."),
                      {{Tr(L"Add folder"), ButtonKind::Primary, "new-folder", [] { AddFolderToLibrary(); }},
                       {Tr(L"Rescan"), ButtonKind::Secondary, "refresh", [] { RescanLibrary(); }}});
            }
            return;
        }
        if (!snap_ || !snap_->Folder(route_.path)) {
            if (scanning) {
                e.Set("refresh", Tr(L"Scanning your folders…"), Tr(L"Files appear here as soon as they are found."));
                return;
            }
            const std::wstring path = route_.path;
            const Section sec = route_.section;
            e.Set("folder", Tr(L"This folder isn't in the library"),
                  Tr(L"It may have been removed, renamed or it lives outside your library folders."),
                  {{Tr(L"Play folder"), ButtonKind::Primary, "play", [path] { TheApp().Open({path}); }},
                   {Tr(SectionName(sec)), ButtonKind::Secondary, SectionIcon(sec), [sec] { TheApp().Navigate(Route{sec, {}}); }}});
            return;
        }
        e.Set("folder", video ? Tr(L"No videos in this folder") : Tr(L"No music in this folder"), {});
    }

private:
    // With one library folder for this kind, the section page shows that folder's content
    // directly: the nav item always lands on the same, useful level.
    std::wstring SoleRoot() const {
        if (!snap_) return {};
        const library::FolderNode* only = nullptr;
        for (const library::FolderNode* f : snap_->Roots()) {
            if ((kind_ == library::MediaKind::Video ? f->totalVideos : f->totalAudios) == 0) continue;
            if (only) return {};
            only = f;
        }
        return only ? only->path : std::wstring();
    }
    // The folder whose content is shown ("" = the list of library folders).
    std::wstring Folder() const { return route_.path.empty() ? SoleRoot() : route_.path; }

    library::MediaKind kind_;
    bool tabs_ = false;               // the Videos tabs lead the toolbar
    Button* next_ = nullptr;          // "Continue S01E02" in a folder of episodes
    Button* all_ = nullptr;           // its "Play All"
    int nextRef_ = -1;                // its queue index
    std::wstring nextLabel_;
    std::vector<QueueItem> episodeQueue_;  // the episodes in order, for "Play All"
};

// --- Recent ----------------------------------------------------------------------------------------

class RecentPage : public Page {
public:
    RecentPage(Route r, bool compact) : Page(r, compact, "recent") {
        modes_ = false;
        list_ = true;
        queueName_ = Tr(Favorites() ? L"Favorites" : L"History");
        // Favorites live on the Playlists page (UX-17); the old History route still shows them, without tabs.
        if (!compact && !Favorites()) {
            // The views as visible tabs, not hidden in "⋯" (the side panel keeps them in its menu).
            int current = 0;
            for (int i = 0; i < static_cast<int>(std::size(kViews)); ++i)
                if (route_.path == kViews[i].path) current = i;
            std::vector<Choice> choices;
            float widest = 96;  // segments share one width: the longest label sets it
            for (const View& v : kViews) {
                choices.push_back({Tr(v.label), {}, {}});
                widest = std::max(widest, std::ceil(gfx::Text::Get().Measure(choices.back().label, TextStyle::Body).width) + 24);
            }
            auto* tabs = toolbar_->Add<Segmented>(std::move(choices), current);
            tabs->segmentWidth = widest;
            tabs->a11yName = Tr(L"History");
            tabs->onChange = [this](int i) {
                const std::wstring path = kViews[i].path;
                // Posted: navigating replaces this page while its control is still handling the click.
                if (Host* h = GetHost()) h->Post([path] { TheApp().Navigate(Route{Section::Recent, path}); });
            };
            toolbar_->visible = true;
        }
        Refresh();
    }

    void Activate(int index) override {
        const Entry* e = EntryAt(index);
        if (!e || e->kind != EntryKind::Media || !torrents::PlayUrl(e->path)) Page::Activate(index);
    }

    std::vector<Crumb> Breadcrumbs() const override {
        auto c = Page::Breadcrumbs();
        if (route_.path == L"continue") c.push_back({Tr(L"Continue Watching"), route_});
        if (route_.path == L"audio") c.push_back({Tr(L"Listen Again"), route_});
        if (Favorites()) c.push_back({Tr(L"Favorites"), route_});
        return c;
    }

    std::vector<MenuItem> MoreMenu() override {
        std::vector<MenuItem> m;
        if (compact_) {
            for (const View& v : kViews) {
                MenuItem it;
                it.label = Tr(v.label);
                it.radio = true;
                it.checked = route_.path == v.path;
                const std::wstring p = v.path;
                it.action = [p] { TheApp().Navigate(Route{Section::Recent, p}); };
                m.push_back(std::move(it));
            }
            m.push_back(MenuItem::Separator());
        }
        m.push_back(Item(L"Clear History…", "remove", [] {
            ShowConfirm(Tr(L"Clear history"),
                        Tr(L"Recently played items, saved positions, per-file settings and online data (posters, "
                           L"descriptions, lyrics) will be forgotten."),
                        Tr(L"Clear"), [] { ClearHistory(); });
        }));  // always enabled: per-file settings and online data may be there without any history
        return m;
    }

protected:
    unsigned RowColumns() const override { return kColSubtitle | kColDuration | kColDate | kColTime; }

    void Build() override {
        AddColumns({}, {{kHeadTitle, L"Title", ""},
                        {kHeadSubtitle, L"Details", ""},
                        {kHeadDuration, L"Length", ""},
                        {kHeadDate, L"Last played", ""}});
        if (Favorites()) {
            BuildFavorites();
            return;
        }
        library::History& h = TheApp().history();
        std::vector<library::HistoryEntry> list;
        if (route_.path == L"continue")
            list = h.ContinueWatching(library::History::kMaxEntries);
        else if (route_.path == L"audio")
            list = h.ListenAgain(library::History::kMaxEntries);
        else
            list = h.Entries();
        const bool grouped = route_.path.empty();
        int lastBucket = -1;
        // Counts per group for the header's right side.
        int counts[3] = {0, 0, 0};
        std::vector<const library::HistoryEntry*> shown;
        for (const library::HistoryEntry& he : list) {
            const std::wstring title = MediaTitle(he.path, snap_ ? snap_->FindItem(he.path) : nullptr, he.title);
            if (!Matches(title + L" " + he.path)) continue;
            shown.push_back(&he);
            ++counts[DayBucket(he.lastPlayed)];
        }
        static const wchar_t* kGroups[] = {L"Today", L"Yesterday", L"Earlier"};
        // With a single group its count would repeat the page header's.
        const bool oneGroup = (counts[0] > 0) + (counts[1] > 0) + (counts[2] > 0) <= 1;
        for (const library::HistoryEntry* hp : shown) {
            const library::HistoryEntry& he = *hp;
            const int bucket = DayBucket(he.lastPlayed);
            if (grouped && bucket != lastBucket) {
                AddHeader(Tr(kGroups[bucket]), oneGroup ? std::wstring() : CountItems(counts[bucket]));
                lastBucket = bucket;
            }
            Push(Row(he.path, &he));
        }
    }

    Entry Row(const std::wstring& path, const library::HistoryEntry* he) {
        const library::MediaItem* m = snap_ ? snap_->FindItem(path) : nullptr;
        Entry e;
        e.kind = EntryKind::Media;
        e.path = path;
        const bool url = IsUrl(path);
        e.audio = m ? m->kind == library::MediaKind::Audio
                    : he ? he->kind == library::MediaKind::Audio : library::KindOf(path) != library::MediaKind::Video;
        e.title = MediaTitle(path, m, he ? he->title : std::wstring());
        if (!url && !(m && m->offline)) e.image = path;
        e.icon = url ? "streaming" : e.audio ? "music" : "video";
        e.duration = he && he->duration > 0 ? he->duration : (m ? m->duration : 0);
        e.date = he ? he->lastPlayed : 0;
        const double p = he ? he->Progress() : 0.0;
        if (he && he->duration > 0 && p >= 0.95) {
            e.watched = !e.audio;
            e.progress = 1;
        } else if (p > 0.02) {
            e.progress = p;
        }
        if (e.progress > 0 && e.progress < 1 && he && he->duration > 0)
            e.subtitle = Fmt(Tr(L"{0} left"), {FormatDuration(he->duration - he->position)});
        else if (m && e.audio)
            e.subtitle = ArtistLabel(m->artist);
        else if (torrent::IsStreamUrl(path))
            e.subtitle = torrents::NameOf(path);
        else if (url)
            e.subtitle = Tr(L"Network stream");
        else
            e.subtitle = FileNameOf(library::ParentFolder(path));
        e.favorite = !Favorites() && Favorite(path);
        e.ref = static_cast<int>(queue_.size());
        queue_.push_back(MakeQueueItem(path, he ? he->title : (e.audio ? e.title : std::wstring()), e.duration));
        return e;
    }

    // Favorites, latest first; files gone from the disk are left out.
    void BuildFavorites() {
        const auto& favs = TheApp().favorites().All();
        for (auto it = favs.rbegin(); it != favs.rend(); ++it) {
            const std::wstring& path = *it;
            const library::MediaItem* m = snap_ && !IsUrl(path) ? snap_->FindItem(path) : nullptr;
            if (!m && !IsUrl(path) && !MaybeExists(path)) continue;
            const library::HistoryEntry* he = TheApp().history().Find(path);
            Entry e = Row(path, he);
            if (!Matches(e.title + L" " + e.subtitle + L" " + path)) {
                queue_.pop_back();
                continue;
            }
            Push(std::move(e));
        }
    }

    void ExtraMenu(int index, std::vector<MenuItem>& m) override {
        const Entry* e = EntryAt(index);
        if (!e || Favorites()) return;  // MediaMenu already offers "Remove from Favorites"
        const std::wstring path = e->path;
        m.push_back(MenuItem::Separator());
        m.push_back(Item(L"Remove from History", "remove", [path] { RemoveFromHistory(path); }));
    }

    void Delete(int index) override {
        const Entry* e = EntryAt(index);
        if (!e || e->kind != EntryKind::Media) return;
        const int keep = index;
        if (Favorites()) {
            TheApp().favorites().Remove(e->path);
            TheApp().libraryChanged.Emit();
        } else {
            RemoveFromHistory(e->path);
        }
        // Keep the keyboard position on the next row.
        const int n = static_cast<int>(grid_->Entries().size());
        for (int i = std::min(keep, n - 1); i >= 0; --i)
            if (grid_->Entries()[static_cast<size_t>(i)].kind != EntryKind::Header) {
                grid_->Select(i, true);
                break;
            }
    }

    void FillEmpty(EmptyState& e) override {
        if (route_.path == L"continue")
            e.Set("videos", Tr(L"Nothing to continue"), Tr(L"Videos you stop halfway will wait for you here."));
        else if (route_.path == L"audio")
            e.Set("songs", Tr(L"No music played yet"), Tr(L"Songs you listen to will appear here."));
        else if (Favorites())
            e.Set("favorite", Tr(L"No favorites yet"),
                  Tr(L"Right-click a video, song or stream and choose “Add to Favorites” to keep it here."));
        else
            e.Set("recent", Tr(L"No recent items"), Tr(L"Files and streams you play will appear here."),
                  {{Tr(L"Open file"), ButtonKind::Secondary, "file", [] { TheApp().OpenFileDialog(); }}});
    }

private:
    struct View {
        const wchar_t* label;
        const wchar_t* path;
    };
    static constexpr View kViews[3] = {
        {L"Everything", L""}, {L"Continue Watching", L"continue"}, {L"Listen Again", L"audio"}};

    bool Favorites() const { return route_.path == L"favorites"; }
};

}  // namespace

std::unique_ptr<LibraryView> MakeFolderPage(const Route& route, bool compact) {
    return std::make_unique<FolderPage>(route, compact);
}

std::unique_ptr<LibraryView> MakeRecentPage(const Route& route, bool compact) {
    return std::make_unique<RecentPage>(route, compact);
}

}  // namespace lib

std::unique_ptr<LibraryView> CreateLibraryView(const Route& route, bool compact) {
    switch (route.section) {
        case Section::Home: return lib::MakeHomePage(compact);
        case Section::Videos: return lib::MakeVideosPage(route, compact);
        case Section::Music: return lib::MakeMusicPage(route, compact);
        case Section::Network: return lib::MakeNetworkPage(route, compact);
        case Section::Playlists:
            if (route.path == L"favorites") return lib::MakeRecentPage(route, compact);  // the pinned Favorites (UX-17)
            return lib::MakePlaylistsPage(route, compact);
        case Section::Recent: return lib::MakeRecentPage(route, compact);
        case Section::Torrents: return lib::MakeTorrentsPage(route, compact);
    }
    return lib::MakeHomePage(compact);
}

}  // namespace app
