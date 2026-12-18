#pragma once
// Virtualized collection of library entries: card grids (video 16:9 or square covers),
// list rows with columns, or compact side-panel rows. Items are painted directly (no
// child widgets), only those intersecting the painter's clip, so folders with thousands
// of files stay smooth. Selection (Ctrl/Shift for several items where multiSelect is on),
// keyboard navigation, drag and Alt+Up/Down to reorder (rows).
#include "app/Signal.h"
#include "ui/Controls.h"

#include <functional>
#include <string>
#include <vector>

namespace app::lib {

// Header = group title; Columns = the list's column titles (Rows style only, hidden otherwise).
enum class EntryKind : uint8_t { Media, Folder, Playlist, Album, Artist, Genre, Category, Action, Stream, Header, Columns };

struct Entry {
    EntryKind kind = EntryKind::Media;
    std::wstring title, subtitle, extra;  // extra = album column in song lists
    std::wstring path;                     // file / folder / URL (identity, "now playing")
    std::wstring image;                    // thumbnail source, empty = placeholder icon
    std::string icon;                      // placeholder / action icon
    std::string key;                       // playlist id, route key...
    double progress = -1;                  // 0..1 watched part, < 0 none
    double duration = 0;
    uint64_t size = 0;
    int64_t date = 0;   // Unix ms
    int count = -1;     // badge on folder/category cards
    bool watched = false;
    bool audio = false;  // media entry is audio (square cover placeholder)
    bool favorite = false;  // small heart mark
    bool damaged = false;   // the scanner found the file unplayable: dimmed, with a warning mark
    bool isNew = false;     // found since the user last looked at the library: a "New" chip
    int track = 0;          // track number column (kColTrack), 0 = none
    int ref = -1;        // owner's index (queue position etc.)
};

enum class GridStyle : uint8_t { VideoCards, SquareCards, Rows, CompactRows };

// Entries that would read the same (title, subtitle and album alike: "Clip" from two folders)
// get their folder added to the subtitle, or the folder above it when those match too.
void Disambiguate(std::vector<Entry>& entries);

enum Columns : unsigned {
    kColSubtitle = 1u << 0,
    kColExtra = 1u << 1,
    kColDuration = 1u << 2,
    kColSize = 1u << 3,
    kColDate = 1u << 4,
    kColTime = 1u << 5,  // date column shows "today 14:05"-style clock for recent items
    kColTrack = 1u << 6,  // track number before the thumbnail
};

// Titles of the list columns, painted by an EntryKind::Columns entry. A column with a sort
// value is clickable: the first click sorts by it, the next one reverses (":desc").
enum ColumnHead : uint8_t { kHeadTrack, kHeadTitle, kHeadSubtitle, kHeadExtra, kHeadDuration, kHeadSize, kHeadDate, kHeadCount };
struct ColumnTitle {
    std::wstring label;  // translated
    std::string sort;    // empty = not sortable
};

class ItemGrid : public ui::Widget {
public:
    ItemGrid();
    ~ItemGrid() override;

    void SetEntries(std::vector<Entry> entries);
    const std::vector<Entry>& Entries() const { return entries_; }
    void SetStyle(GridStyle s);
    GridStyle Style() const { return style_; }

    int maxRows = 0;          // 0 = all rows; home sections show one row of cards
    bool stretch = true;      // cards grow to fill the width (pages); fixed size on home
    unsigned columns = kColDuration;
    bool reorderable = false;  // Rows only
    std::wstring highlight;    // folded search query: its words are underlined in the texts (VIS-17)
    bool multiSelect = false;  // Ctrl+click toggles an item, Shift+click / Shift+arrows select a range
    bool roundImages = false;  // artist cards
    bool smallCards = false;   // cards beside something that matters more
    bool clickOpens = false;   // media opens on a single click too: a place where nothing is selected
    bool thumbs = true;        // Rows: artwork before the title (album pages show only the track number)
    ColumnTitle heads[kHeadCount];
    std::string sort;  // current sort value, marks the sorted column
    std::function<void(const std::string&)> onSort;  // a column title was clicked: the new sort value

    int Selected() const { return selected_; }  // the focused item (one of the selection)
    void Select(int index, bool scrollIntoView = true);  // that item alone
    bool Marked(int index) const;  // in the selection
    std::vector<int> Selection() const;  // in order
    // Absolute rect of an entry's slot (empty when hidden by maxRows).
    ui::Rect ItemRect(int index) const;
    int IndexAt(float x, float y) const;
    // True for a double-click time after the grid was created. A page opened by a single click
    // ignores input meanwhile, so the second click of a double-click can't start what lands
    // under the cursor on the new page.
    bool JustOpened() const;

    // Media plays on a double click, Enter or a click on its card's ▶; folders, albums, artists,
    // genres, playlists, categories and actions open on a single click.
    std::function<void(int)> onActivate;
    // Album cards show a ▶ on hover too, and a click on it plays the album here instead of opening it.
    std::function<void(int)> onPlay;
    std::function<void(int, ui::Point)> onMenu;      // right click / menu key / "…" button
    std::function<void(int)> onDelete;               // Delete key
    std::function<void(int from, int to)> onMove;    // drag reorder: item ends up at `to`
    std::function<void(int)> onSelectionChanged;

    ui::Size MeasureContent(float availW, float availH) override;
    void OnLayout() override;
    void Paint(ui::Painter& p) override;
    bool OnMouseDown(const ui::MouseEvent& e) override;
    bool OnMouseMove(const ui::MouseEvent& e) override;
    bool OnMouseUp(const ui::MouseEvent& e) override;
    bool OnDoubleClick(const ui::MouseEvent& e) override;
    bool OnKeyDown(const ui::KeyEvent& e) override;
    void OnMouseLeave() override;
    void OnFocusChanged(bool focused) override;
    void OnClick() override;
    void DebugInfo(std::string& out) const override;
    void Describe(ui::A11y& a) override;

private:
    bool OpensOnClick(int i) const;
    struct RowCells {
        ui::Rect track, thumb, title, sub, extra, duration, size, date, heart;
    };
    RowCells MediaCells(const ui::Rect& r) const;
    int HeadAt(int index, float x) const;
    void PaintColumns(ui::Painter& p, const ui::Rect& r);
    struct Geometry {
        float cardW = 0, thumbH = 0, labelH = 0;
        int cols = 1;
    };
    void Compute(float width);
    bool Selectable(int i) const;
    void PaintCard(ui::Painter& p, int i, const ui::Rect& r, bool hot, bool now);
    void PaintRow(ui::Painter& p, int i, const ui::Rect& r, bool hot, bool now);
    void PaintHeader(ui::Painter& p, int i, const ui::Rect& r);
    // zoom 0..1: how far a hovered card's picture has grown inside its frame.
    void PaintThumb(ui::Painter& p, const Entry& e, const ui::Rect& t, float radius, int iconSize, float opacity,
                    float zoom = 0);
    ui::Rect MoreButtonRect(const ui::Rect& slot) const;
    bool OnPlayButton(int index, float x, float y) const;  // over the ▶ of a media card
    ui::ScrollView* Scroller() const;
    int Navigate(int from, int dx, int dy) const;
    int DropIndexAt(float y) const;
    void UpdateHover(float x, float y);
    void SetCursor(int index, bool scrollIntoView);  // moves selected_, keeps the marks
    void ToggleMark(int index);
    void SelectRange(int to, bool scrollIntoView);  // anchor_ .. to
    // Paints one text of item `i`; for the hovered item it also notes whether the text was cut.
    void ItemText(ui::Painter& p, int i, const std::wstring& text, const ui::Rect& box, ui::TextStyle style, ui::Color c,
                  ui::HAlign h = ui::HAlign::Leading);
    void ResetTip();
    // Which columns a list row shows at this width (narrow lists drop the album, then the artist).
    unsigned RowColumnsFor(float flex) const;
    void Activate(int index);  // onActivate, as a copy: it may destroy this grid

    std::vector<Entry> entries_;
    std::vector<ui::Rect> slots_;  // relative to the widget origin; empty rect = hidden
    GridStyle style_ = GridStyle::VideoCards;
    Geometry geo_;
    float computedW_ = -1;
    float height_ = 0;
    uint64_t version_ = 1, computedVersion_ = 0;

    int selected_ = -1;
    std::vector<bool> marked_;  // several selected (multiSelect); empty = just selected_
    int anchor_ = -1;           // where a Shift range starts
    int hover_ = -1;
    bool hoverMore_ = false;
    int hoverHead_ = -1;
    // Tooltip of the hovered item (its full text when a part of it was cut), worked out while
    // that item is painted: the key says for which item, list and width it is current.
    bool collectTip_ = false, tipCut_ = false;
    int tipIndex_ = -2;
    uint64_t tipVersion_ = 0;
    float tipW_ = -1;
    int press_ = -1;
    ui::Point pressAt_;
    bool pressPlay_ = false, pressMods_ = false;  // the press hit a card's ▶; Ctrl or Shift was held
    bool hoverPlay_ = false;
    // The hovered card (warm_) eases in, the one just left (cooling_) eases out.
    int warm_ = -1, cooling_ = -1;
    ui::AnimFloat warmIn_{0, ui::AnimFloat::Impact::Paint}, warmOut_{0, ui::AnimFloat::Impact::Paint};
    bool dragging_ = false;
    int dropAt_ = -1;
    uint64_t created_ = 0;
    bool keyFocusPending_ = false;  // opened from the keyboard: select the first item after layout
    ScopedConnection imagesConn_, playerConn_;
};

}  // namespace app::lib
