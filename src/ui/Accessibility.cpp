#include "ui/Accessibility.h"

#include "ui/Controls.h"
#include "ui/Host.h"

#include <ole2.h>
#include <uiautomation.h>

#include <algorithm>
#include <typeinfo>
#include <unordered_map>
#include <utility>

namespace ui::a11y {

namespace {

bool g_connected = false;  // a client asked for a window: uiautomationcore.dll is loaded
bool g_recordOnce = false;
LCID g_culture = 0;

// Leaked on purpose: widgets of static objects die after a static map would.
// Per live widget that has had an element: a serial no other widget gets, so an element of a
// destroyed widget (or of a new one at the same address) is recognised as gone.
std::unordered_map<const Widget*, int>& Serials() {
    static auto* m = new std::unordered_map<const Widget*, int>;
    return *m;
}
int g_nextSerial = 0;
// What each widget painted in the last recorded frame of its window: the names of custom widgets.
std::unordered_map<const Widget*, std::wstring>& Painted() {
    static auto* m = new std::unordered_map<const Widget*, std::wstring>;
    return *m;
}

bool IsLeaf(Role r) {
    switch (r) {
        case Role::Button: case Role::CheckBox: case Role::ComboBox: case Role::Edit: case Role::Slider:
        case Role::ListItem: case Role::MenuItem: case Role::TabItem:
            return true;
        default:
            return false;
    }
}

bool HasInteractiveDescendant(const Widget* w) {
    for (auto& c : w->Children())
        if (c->visible && (c->interactive || c->focusable || HasInteractiveDescendant(c.get()))) return true;
    return false;
}

std::wstring PaintedBy(const Widget* w) {
    auto it = Painted().find(w);
    if (it != Painted().end()) return it->second;
    // Not painted yet (scrolled out of view): a label still knows its text.
    if (auto* l = dynamic_cast<const Label*>(w)) return l->Text();
    return {};
}

// The texts a widget and its visible descendants paint, in tree order; `labels` leaves out the
// controls among the descendants.
void PaintedDeep(const Widget* w, std::wstring& out, bool labels = false) {
    if (out.size() > 300) return;
    std::wstring own = PaintedBy(w);
    if (!own.empty()) out += (out.empty() ? L"" : L" ") + own;
    for (auto& c : w->Children())
        if (c->visible && !(labels && (c->interactive || c->focusable))) PaintedDeep(c.get(), out, labels);
}

A11y Describe(Widget* w);
std::wstring NameOf(Widget* w, const A11y& a, std::wstring* keys = nullptr);

// The label right before a control (settings rows: "Label [control]", or a "Label [value]" row
// above a slider), looking up through wrappers the control is the first child of. A control,
// tabs or a list right before it mean a row of controls or another section: no label. A list
// takes only its section title, a text or a "Title >" button.
std::wstring LabelBefore(const Widget* w, bool list = false) {
    for (int depth = 0; w && w->Parent() && depth < 3; ++depth, w = w->Parent()) {
        const auto& sib = w->Parent()->Children();
        size_t at = 0;
        while (at < sib.size() && sib[at].get() != w) ++at;
        while (at > 0 && !sib[at - 1]->visible) --at;
        if (at == 0) continue;
        Widget* s = sib[at - 1].get();
        const A11y d = Describe(s);
        if (list) return d.role == Role::Text || d.role == Role::Button ? NameOf(s, d) : std::wstring();
        if (s->focusable || IsLeaf(d.role) || d.role == Role::Tab || d.role == Role::List) return {};
        // A label with an "i" button names itself in Describe; a header with buttons is no label.
        if (HasInteractiveDescendant(s)) return d.name;
        std::wstring t;
        PaintedDeep(s, t, true);
        return t;
    }
    return {};
}

std::wstring Widen(const std::string& s) {
    std::wstring out;
    for (char c : s) out += static_cast<wchar_t>(static_cast<unsigned char>(c));
    return out;
}

Host* HostOf(HWND hwnd) {
    if (!hwnd) return nullptr;
    for (Host* h : Host::All())
        if (h->Hwnd() == hwnd) return h;
    return nullptr;
}

bool IsPopupRoot(const Widget* w) {
    Host* h = w->GetHost();
    return !w->Parent() && h && h->Root() != w;
}

A11y Describe(Widget* w) {
    A11y a;
    // Named from their own text, not the last painted frame: scrolled out of view, they still have it.
    if (auto* l = dynamic_cast<Label*>(w)) {
        a.role = l->Text().empty() ? Role::Skip : Role::Text;
        a.name = l->Text();
        if (l->style <= TextStyle::Heading) a.heading = l->style <= TextStyle::Title ? 1 : 2;
    } else if (auto* b = dynamic_cast<Button*>(w)) {
        a.name = b->Text();
    } else if (auto* lb = dynamic_cast<LinkButton*>(w)) {
        a.name = lb->text;
    } else if (auto* t = dynamic_cast<Toggle*>(w)) {
        a.role = Role::CheckBox;
        a.toggle = t->Value() ? 1 : 0;
    } else if (auto* c = dynamic_cast<Checkbox*>(w)) {
        a.role = Role::CheckBox;
        a.name = c->Text();
        a.toggle = c->Value() ? 1 : 0;
    } else if (auto* d = dynamic_cast<Dropdown*>(w)) {
        a.role = Role::ComboBox;
        const int i = d->Selected();
        a.value = i >= 0 && i < static_cast<int>(d->Choices().size()) ? d->Choices()[static_cast<size_t>(i)].label
                                                                       : d->placeholder;
    } else if (auto* s = dynamic_cast<Slider*>(w)) {
        a.role = Role::Slider;
        a.min = s->min;
        a.max = s->max;
        a.now = s->Value();
        a.step = s->step;
        if (s->format) a.value = s->format(s->Value());
        a.setRange = [s](double v) {  // like the arrow keys
            s->SetValue(static_cast<float>(v));
            const float value = s->Value();
            const auto change = s->onChange, commit = s->onCommit;  // copies: either may destroy it
            if (change) change(value);
            if (commit) commit(value);
        };
    } else if (auto* tb = dynamic_cast<TextBox*>(w)) {
        a.role = Role::Edit;
        a.help = tb->placeholder;  // the name is its label; a search field has only this
        a.password = tb->password;
        if (!tb->password) a.value = tb->Text();
        if (!tb->readOnly) a.setValue = [tb](const std::wstring& v) { tb->SetText(v, true); };
    } else if (dynamic_cast<ScrollView*>(w) || dynamic_cast<IconView*>(w) || dynamic_cast<Divider*>(w)) {
        a.role = Role::Skip;
    } else if (dynamic_cast<Dialog*>(w)) {
        a.role = Role::Window;
    }
    if (!w->a11yName.empty()) a.name = w->a11yName;
    w->Describe(a);
    if (a.role == Role::Auto) {
        const bool text = Painted().count(w) > 0;
        if (!w->interactive)
            a.role = text ? Role::Text : Role::Skip;
        else if (HasInteractiveDescendant(w))
            a.role = Role::Group;
        else  // a nameless surface the keyboard can't reach (the video, a panel's background) is no button
            a.role = w->focusable || text || !w->tooltip.empty() ? Role::Button : Role::Skip;
    }
    // Popups (dialogs, panels) are windows of their own; menus, tooltips and toasts keep their role.
    if ((a.role == Role::Skip || a.role == Role::Group) && IsPopupRoot(w)) a.role = Role::Window;
    return a;
}

Role RoleOf(Widget* w) {
    return Describe(w).role;
}

// `keys` gets the shortcut a tooltip names ("Pause (Space)"), which is no part of the name.
std::wstring NameOf(Widget* w, const A11y& a, std::wstring* keys) {
    if (keys) *keys = a.keys;
    if (!a.name.empty()) return a.name;
    std::wstring n;
    switch (a.role) {
        case Role::Text:
            n = PaintedBy(w);
            break;
        case Role::Button: case Role::ListItem: case Role::MenuItem: case Role::TabItem:
            PaintedDeep(w, n);
            break;
        case Role::CheckBox:
            // A switch paints only "ON"/"OFF".
            if (!dynamic_cast<Toggle*>(w)) PaintedDeep(w, n);
            if (n.empty()) n = LabelBefore(w);
            break;
        case Role::ComboBox: case Role::Edit: case Role::Slider:
            n = LabelBefore(w);
            // A "Label  value" row above a slider: the value is the slider's, not part of its name.
            if (!a.value.empty() && n.size() > a.value.size() && n.ends_with(L" " + a.value))
                n.resize(n.size() - a.value.size() - 1);
            if (n.empty() && a.role == Role::Edit && w->tooltip.empty()) n = a.help;
            break;
        case Role::Group:  // a row or a panel: named in Describe, else nothing (its tooltip is help)
            return n;
        case Role::List:
            n = LabelBefore(w, true);
            break;
        case Role::Window: {
            // A dialog or panel: its first text (the title).
            std::vector<const Widget*> stack{w};
            while (!stack.empty() && n.empty()) {
                const Widget* x = stack.front();
                stack.erase(stack.begin());
                if (x != w && !x->interactive) n = PaintedBy(x);
                for (auto& c : x->Children())
                    if (c->visible) stack.push_back(c.get());
            }
            break;
        }
        default:
            break;
    }
    if (n.empty()) {
        n = w->tooltip;
        // shortcut: any button tooltip ending in " (…)" is taken for "Action (Key)" (app::WithKey);
        // set A11y::keys in Describe instead if a tooltip ever ends in another parenthesis.
        const size_t open = n.rfind(L" (");
        if (a.role == Role::Button && open != std::wstring::npos && n.back() == L')') {
            if (keys) *keys = n.substr(open + 2, n.size() - open - 3);
            n.resize(open);
        }
    }
    if (n.empty() && (IsLeaf(a.role) || a.role == Role::Tab)) n = LabelBefore(w);
    if (n.empty())
        if (auto* ib = dynamic_cast<IconButton*>(w)) n = Widen(ib->icon);  // shortcut: icon id, until it has a tooltip
    if (n.size() > 400) n.resize(400);
    return n;
}

CONTROLTYPEID ControlType(Role r) {
    switch (r) {
        case Role::Text: return UIA_TextControlTypeId;
        case Role::Button: return UIA_ButtonControlTypeId;
        case Role::CheckBox: return UIA_CheckBoxControlTypeId;
        case Role::ComboBox: return UIA_ComboBoxControlTypeId;
        case Role::Edit: return UIA_EditControlTypeId;
        case Role::Slider: return UIA_SliderControlTypeId;
        case Role::List: return UIA_ListControlTypeId;
        case Role::ListItem: return UIA_ListItemControlTypeId;
        case Role::Menu: return UIA_MenuControlTypeId;
        case Role::MenuItem: return UIA_MenuItemControlTypeId;
        case Role::Tab: return UIA_TabControlTypeId;
        case Role::TabItem: return UIA_TabItemControlTypeId;
        case Role::Window: return UIA_WindowControlTypeId;
        default: return UIA_GroupControlTypeId;
    }
}

// An element: the window (w == nullptr), a widget (item < 0) or one of its painted entries.
struct Ref {
    Widget* w = nullptr;
    int item = -1;
    bool operator==(const Ref& o) const { return w == o.w && item == o.item; }
};

// Elements directly under `w` that are widgets: Skip widgets hand their children up.
void Collect(Widget* w, std::vector<Ref>& out) {
    for (auto& c : w->Children()) {
        if (!c->visible) continue;
        if (RoleOf(c.get()) == Role::Skip)
            Collect(c.get(), out);
        else
            out.push_back({c.get(), -1});
    }
}

// The widgets directly under `r` (the window: its tree and the popups). A leaf control has none: it
// swallows the widgets it is drawn with.
std::vector<Ref> WidgetChildren(Host* h, const Ref& r) {
    std::vector<Ref> out;
    if (!r.w) {
        const size_t modalIdx = h->TopModalPopupIndex();
        const size_t start = modalIdx < h->PopupCount() ? modalIdx : 0;
        if (modalIdx >= h->PopupCount() && h->Root()) Collect(h->Root(), out);
        for (size_t i = start; i < h->PopupCount(); ++i)
            if (Widget* p = h->PopupAt(i); p && p->visible) out.push_back({p, -1});
        return out;
    }
    if (r.item < 0 && !IsLeaf(RoleOf(r.w))) Collect(r.w, out);
    return out;
}

// The first painted entry from `from` on, forwards (`step` 1) or backwards (-1), that is not Skip;
// -1: none. Only the entries on the way are built: a screen reader walks a 10 000-row list one step
// at a time, and building every row at every step froze the player.
int EntryFrom(const A11y& a, int from, int step) {
    for (int i = from; a.item && i >= 0 && i < a.items; i += step) {
        A11y::Item it;
        a.item(i, it);
        if (it.role != Role::Skip) return i;
    }
    return -1;
}

Ref ParentOf(Host* h, const Ref& r) {
    if (!r.w) return {};
    if (r.item >= 0) return {r.w, -1};
    for (Widget* p = r.w->Parent(); p && p != h->Root(); p = p->Parent())
        if (RoleOf(p) != Role::Skip) return {p, -1};
    return {};
}

// The children of an element are its painted entries, then its child widgets: the first or last.
bool EndChild(Host* h, const Ref& r, bool first, Ref& out) {
    if (r.item >= 0) return false;
    int entry = -1;
    if (r.w) {
        const A11y a = Describe(r.w);
        entry = EntryFrom(a, first ? 0 : a.items - 1, first ? 1 : -1);
    }
    if (!first || entry < 0) {
        const std::vector<Ref> kids = WidgetChildren(h, r);
        if (!kids.empty()) {
            out = first ? kids.front() : kids.back();
            return true;
        }
    }
    if (entry < 0) return false;
    out = {r.w, entry};
    return true;
}

// The element after (or before) `self` among its parent's children, in the same order.
bool Sibling(Host* h, const Ref& self, bool next, Ref& out) {
    const Ref parent = ParentOf(h, self);
    const int step = next ? 1 : -1;
    if (self.item >= 0) {  // an entry: after the last one come the child widgets
        const int i = EntryFrom(Describe(self.w), self.item + step, step);
        if (i >= 0) {
            out = {self.w, i};
            return true;
        }
        const std::vector<Ref> kids = next ? WidgetChildren(h, parent) : std::vector<Ref>{};
        if (kids.empty()) return false;
        out = kids.front();
        return true;
    }
    const std::vector<Ref> kids = WidgetChildren(h, parent);
    const auto at = std::find(kids.begin(), kids.end(), self);
    if (at == kids.end()) return false;
    if (next ? at + 1 != kids.end() : at != kids.begin()) {
        out = *(at + step);
        return true;
    }
    if (next || !parent.w) return false;
    const A11y a = Describe(parent.w);  // before the first child widget: the parent's last entry
    const int i = EntryFrom(a, a.items - 1, -1);
    if (i < 0) return false;
    out = {parent.w, i};
    return true;
}

// The element that stands for widget `w`: a control swallows the widgets it is drawn with.
Ref Exposed(Host* h, Widget* w) {
    Widget* top = nullptr;
    for (Widget* a = w; a && a != h->Root(); a = a->Parent())
        if (IsLeaf(RoleOf(a))) top = a;
    if (top) return {top, -1};
    for (Widget* a = w; a && a != h->Root(); a = a->Parent())
        if (RoleOf(a) != Role::Skip) return {a, -1};
    return {};
}

Ref FocusRef(Host* h) {
    Widget* f = h->Focus();
    if (!f) return {};
    Ref r = Exposed(h, f);
    if (r.w == f) {
        const A11y a = Describe(f);
        if (a.focusedItem >= 0 && a.focusedItem < a.items) r.item = a.focusedItem;
    }
    return r;
}

bool Offscreen(Host* h, const Widget* w, Rect r) {
    if (r.Empty()) return true;
    const Size c = h->ClientSize();
    if (!r.Intersects({0, 0, c.w, c.h})) return true;
    for (const Widget* a = w; a; a = a->Parent()) {
        if (!a->visible) return true;
        if (a != w && a->clipChildren && !r.Intersects(a->rect)) return true;
    }
    return false;
}

// The widget a client last toggled, set or invoked: its changes are reported like the focused one's.
struct Acted {
    const Widget* w = nullptr;
    int serial = 0;
} g_acted;

// Everything one call needs, checked: the element still exists.
struct Ctx {
    Host* host = nullptr;
    Widget* w = nullptr;
    int item = -1;
    A11y a;
    A11y::Item it;
    Role Kind() const { return item >= 0 ? it.role : a.role; }
};

bool Load(HWND hwnd, Widget* w, int serial, int item, Ctx& c, const std::wstring& expectedKey = {}) {
    c.host = HostOf(hwnd);
    if (!c.host) return false;
    c.w = w;
    c.item = item;
    if (!w) return true;
    auto s = Serials().find(w);
    if (s == Serials().end() || s->second != serial || w->GetHost() != c.host) return false;
    c.a = Describe(w);
    if (item >= 0) {
        if (item >= c.a.items || !c.a.item) return false;
        c.a.item(item, c.it);
        if (!expectedKey.empty()) {
            const std::wstring& cur = !c.it.key.empty() ? c.it.key : c.it.name;
            if (cur != expectedKey) return false;
        }
    }
    return true;
}

// --- Text pattern of a field ------------------------------------------------------------------

bool WordChar(wchar_t c) {
    return iswalnum(c) || c == L'_';
}

bool WordStart(const std::wstring& t, size_t i) {
    return i == 0 || (i < t.size() && WordChar(t[i]) && !WordChar(t[i - 1]));
}

// `at` moved by `count` units inside `t` (a single line: lines, paragraphs and pages are all of
// it); `moved` gets the units crossed.
size_t MoveBy(const std::wstring& t, size_t at, TextUnit unit, int count, int* moved) {
    *moved = 0;
    if (unit == TextUnit_Character || unit == TextUnit_Word) {
        for (; count > 0 && at < t.size(); --count, ++*moved)
            do ++at; while (unit == TextUnit_Word && at < t.size() && !WordStart(t, at));
        for (; count < 0 && at > 0; ++count, --*moved)
            do --at; while (unit == TextUnit_Word && at > 0 && !WordStart(t, at));
    } else if (count > 0 && at < t.size()) {
        at = t.size();
        *moved = 1;
    } else if (count < 0 && at > 0) {
        at = 0;
        *moved = -1;
    }
    return at;
}

// A span of an Edit's text: [from, to) as UTF-16 offsets, checked against the field on every call.
class TextRange final : public ITextRangeProvider {
public:
    TextRange(HWND hwnd, Widget* w, int serial, size_t from, size_t to)
        : hwnd_(hwnd), w_(w), serial_(serial), from_(from), to_(to) {}

    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs_); }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = InterlockedDecrement(&refs_);
        if (n == 0) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(ITextRangeProvider)) return E_NOINTERFACE;
        *out = static_cast<ITextRangeProvider*>(this);
        AddRef();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Clone(ITextRangeProvider** out) override {
        if (!out) return E_POINTER;
        *out = new TextRange(hwnd_, w_, serial_, from_, to_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Compare(ITextRangeProvider* other, BOOL* out) override {
        if (!other || !out) return E_POINTER;
        const auto* o = static_cast<TextRange*>(other);  // UI Automation hands back only ranges of this provider
        *out = o->w_ == w_ && o->from_ == from_ && o->to_ == to_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE CompareEndpoints(TextPatternRangeEndpoint end, ITextRangeProvider* other,
                                               TextPatternRangeEndpoint otherEnd, int* out) override {
        if (!other || !out) return E_POINTER;
        const auto* o = static_cast<TextRange*>(other);
        *out = static_cast<int>(At(end)) - static_cast<int>(o->At(otherEnd));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ExpandToEnclosingUnit(TextUnit unit) override {
        std::wstring t;
        if (!Text(t)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (unit == TextUnit_Character || unit == TextUnit_Word) {
            from_ = std::min(from_, t.empty() ? 0 : t.size() - 1);
            while (unit == TextUnit_Word && !WordStart(t, from_)) --from_;
            int moved = 0;
            to_ = MoveBy(t, from_, unit, 1, &moved);
        } else {
            from_ = 0;
            to_ = t.size();
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE FindAttribute(TEXTATTRIBUTEID, VARIANT, BOOL, ITextRangeProvider** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE FindText(BSTR what, BOOL backward, BOOL ignoreCase, ITextRangeProvider** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        std::wstring t;
        if (!Text(t)) return UIA_E_ELEMENTNOTAVAILABLE;
        const size_t n = what ? SysStringLen(what) : 0;
        if (n == 0 || to_ - from_ < n) return S_OK;
        for (size_t k = 0; k <= to_ - from_ - n; ++k) {
            const size_t i = backward ? to_ - n - k : from_ + k;
            if (CompareStringOrdinal(t.data() + i, static_cast<int>(n), what, static_cast<int>(n), ignoreCase) == CSTR_EQUAL) {
                *out = new TextRange(hwnd_, w_, serial_, i, i + n);
                break;
            }
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetAttributeValue(TEXTATTRIBUTEID, VARIANT* out) override {
        if (!out) return E_POINTER;
        out->vt = VT_UNKNOWN;
        return UiaGetReservedNotSupportedValue(&out->punkVal);
    }
    HRESULT STDMETHODCALLTYPE GetBoundingRectangles(SAFEARRAY** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        Ctx c;
        if (!Load(c)) return UIA_E_ELEMENTNOTAVAILABLE;
        const Rect r = c.a.textRect ? c.a.textRect(from_, to_) : c.w->rect;
        POINT o{0, 0};
        ClientToScreen(hwnd_, &o);
        const double s = c.host->Scale();
        const double box[4] = {o.x + r.x * s, o.y + r.y * s, r.w * s, r.h * s};
        *out = SafeArrayCreateVector(VT_R8, 0, 4);
        if (!*out) return E_OUTOFMEMORY;
        for (LONG i = 0; i < 4; ++i) SafeArrayPutElement(*out, &i, const_cast<double*>(&box[i]));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetEnclosingElement(IRawElementProviderSimple** out) override;
    HRESULT STDMETHODCALLTYPE GetText(int maxLength, BSTR* out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        std::wstring t;
        if (!Text(t)) return UIA_E_ELEMENTNOTAVAILABLE;
        std::wstring part = t.substr(std::min(from_, t.size()), to_ - from_);
        if (maxLength >= 0 && part.size() > static_cast<size_t>(maxLength)) part.resize(static_cast<size_t>(maxLength));
        *out = SysAllocStringLen(part.data(), static_cast<UINT>(part.size()));
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE Move(TextUnit unit, int count, int* moved) override {
        if (!moved) return E_POINTER;
        std::wstring t;
        if (!Text(t)) return UIA_E_ELEMENTNOTAVAILABLE;
        const bool caret = from_ == to_;
        from_ = to_ = MoveBy(t, from_, unit, count, moved);
        return caret ? S_OK : ExpandToEnclosingUnit(unit);
    }
    HRESULT STDMETHODCALLTYPE MoveEndpointByUnit(TextPatternRangeEndpoint end, TextUnit unit, int count,
                                                 int* moved) override {
        if (!moved) return E_POINTER;
        std::wstring t;
        if (!Text(t)) return UIA_E_ELEMENTNOTAVAILABLE;
        Set(end, MoveBy(t, At(end), unit, count, moved));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE MoveEndpointByRange(TextPatternRangeEndpoint end, ITextRangeProvider* other,
                                                  TextPatternRangeEndpoint otherEnd) override {
        if (!other) return E_POINTER;
        Set(end, static_cast<TextRange*>(other)->At(otherEnd));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Select() override {
        Ctx c;
        if (!Load(c)) return UIA_E_ELEMENTNOTAVAILABLE;
        c.a.select(from_, to_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE AddToSelection() override { return UIA_E_INVALIDOPERATION; }
    HRESULT STDMETHODCALLTYPE RemoveFromSelection() override { return UIA_E_INVALIDOPERATION; }
    HRESULT STDMETHODCALLTYPE ScrollIntoView(BOOL) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetChildren(SAFEARRAY** out) override {
        if (!out) return E_POINTER;
        *out = SafeArrayCreateVector(VT_UNKNOWN, 0, 0);
        return *out ? S_OK : E_OUTOFMEMORY;
    }

private:
    ~TextRange() = default;
    bool Load(Ctx& c) const { return a11y::Load(hwnd_, w_, serial_, -1, c) && c.w && c.a.select; }
    bool Text(std::wstring& t) {
        Ctx c;
        if (!Load(c)) return false;
        t = c.a.value;
        to_ = std::min(to_, t.size());  // the text may have got shorter since
        from_ = std::min(from_, to_);
        return true;
    }
    size_t At(TextPatternRangeEndpoint end) const { return end == TextPatternRangeEndpoint_Start ? from_ : to_; }
    void Set(TextPatternRangeEndpoint end, size_t at) {
        if (end == TextPatternRangeEndpoint_Start) {
            from_ = at;
            to_ = std::max(to_, at);
        } else {
            to_ = at;
            from_ = std::min(from_, at);
        }
    }

    LONG refs_ = 1;
    HWND hwnd_;
    Widget* w_;  // checked against Serials() before every use, never dereferenced unchecked
    int serial_;
    size_t from_, to_;
};

class Node final : public IRawElementProviderSimple,
                   public IRawElementProviderFragment,
                   public IRawElementProviderFragmentRoot,
                   public IInvokeProvider,
                   public IToggleProvider,
                   public IValueProvider,
                   public IRangeValueProvider,
                   public ISelectionItemProvider,
                   public IExpandCollapseProvider,
                   public ITextProvider {
public:
    Node(HWND hwnd, const Ref& r) : hwnd_(hwnd), w_(r.w), item_(r.item) {
        if (w_) serial_ = Serials().try_emplace(w_, ++g_nextSerial).first->second;
        if (w_ && item_ >= 0) {
            Ctx c;
            if (a11y::Load(hwnd_, w_, serial_, item_, c)) itemKey_ = !c.it.key.empty() ? c.it.key : c.it.name;
        }
    }
    // A new reference (count 1) to the element `r` of the window, or nullptr.
    static Node* Make(HWND hwnd, const Ref& r) { return new Node(hwnd, r); }

    // IUnknown
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs_); }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = InterlockedDecrement(&refs_);
        if (n == 0) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IRawElementProviderSimple))
            *out = static_cast<IRawElementProviderSimple*>(this);
        else if (iid == __uuidof(IRawElementProviderFragment))
            *out = static_cast<IRawElementProviderFragment*>(this);
        else if (iid == __uuidof(IRawElementProviderFragmentRoot) && !w_)
            *out = static_cast<IRawElementProviderFragmentRoot*>(this);
        else if (iid == __uuidof(IInvokeProvider))
            *out = static_cast<IInvokeProvider*>(this);
        else if (iid == __uuidof(IToggleProvider))
            *out = static_cast<IToggleProvider*>(this);
        else if (iid == __uuidof(IValueProvider))
            *out = static_cast<IValueProvider*>(this);
        else if (iid == __uuidof(IRangeValueProvider))
            *out = static_cast<IRangeValueProvider*>(this);
        else if (iid == __uuidof(ISelectionItemProvider))
            *out = static_cast<ISelectionItemProvider*>(this);
        else if (iid == __uuidof(IExpandCollapseProvider))
            *out = static_cast<IExpandCollapseProvider*>(this);
        else if (iid == __uuidof(ITextProvider))
            *out = static_cast<ITextProvider*>(this);
        else
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }

    // IRawElementProviderSimple
    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* out) override {
        if (!out) return E_POINTER;
        // UseComThreading: calls come on the UI thread (STA, OleInitialize), not on RPC threads while
        // it rebuilds the widgets they read.
        *out = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID id, IUnknown** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        Ctx c;
        if (!Load(c)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (!c.w) return S_OK;
        const Role r = c.Kind();
        const int toggle = c.item >= 0 ? c.it.toggle : c.a.toggle;
        bool yes = false;
        switch (id) {
            case UIA_InvokePatternId:
                yes = c.item >= 0 ? c.a.invokeItem && (r == Role::MenuItem || r == Role::ListItem || r == Role::Button)
                                  : r == Role::Button || r == Role::MenuItem || r == Role::ComboBox;
                break;
            case UIA_TogglePatternId: yes = toggle >= 0; break;
            case UIA_ValuePatternId:
                yes = c.item < 0 && (r == Role::Edit || r == Role::ComboBox || (r == Role::Slider && !c.a.value.empty()));
                break;
            case UIA_RangeValuePatternId: yes = c.item < 0 && r == Role::Slider; break;
            case UIA_SelectionItemPatternId:
                yes = c.item >= 0 ? c.a.selectItem && (r == Role::ListItem || r == Role::TabItem)
                                  : c.a.selected >= 0 && (r == Role::ListItem || r == Role::TabItem);
                break;
            case UIA_ExpandCollapsePatternId: yes = c.item >= 0 && c.it.expanded >= 0; break;
            case UIA_TextPatternId: yes = c.item < 0 && r == Role::Edit && c.a.select; break;
            default: break;
        }
        if (yes) {
            *out = static_cast<IRawElementProviderSimple*>(this);
            AddRef();
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID id, VARIANT* out) override {
        if (!out) return E_POINTER;
        out->vt = VT_EMPTY;
        Ctx c;
        if (!Load(c)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (id == UIA_FrameworkIdPropertyId) return Str(out, L"Moonbow");
        if (id == UIA_CulturePropertyId && g_culture) {
            out->vt = VT_I4;
            out->lVal = static_cast<LONG>(g_culture);
            return S_OK;
        }
        if (!c.w) return S_OK;  // the window's own properties come from its HWND
        std::wstring keys;
        const std::wstring name = c.item >= 0 ? c.it.name : NameOf(c.w, c.a, &keys);
        if (c.item >= 0) keys = c.it.keys;
        switch (id) {
            case UIA_ControlTypePropertyId:
                out->vt = VT_I4;
                out->lVal = ControlType(c.Kind());
                return S_OK;
            case UIA_NamePropertyId:
                return Str(out, name);
            case UIA_HelpTextPropertyId: {
                // Not the tooltip the name was taken from ("Pause (Space)").
                const std::wstring& help = !c.a.help.empty() ? c.a.help : !c.w->helpText.empty() ? c.w->helpText : c.w->tooltip;
                return c.item < 0 && !help.empty() && help != name && help.rfind(name + L" (", 0) != 0 ? Str(out, help)
                                                                                                      : S_OK;
            }
            case UIA_AcceleratorKeyPropertyId: return keys.empty() ? S_OK : Str(out, keys);
            case UIA_HeadingLevelPropertyId:
                out->vt = VT_I4;
                out->lVal = c.item < 0 && c.a.heading > 0 ? HeadingLevel1 + std::min(c.a.heading, 9) - 1 : HeadingLevel_None;
                return S_OK;
            case UIA_AutomationIdPropertyId: {
                std::wstring id16 = Widen(c.w->id);
                if (c.item >= 0) id16 += L"#" + std::to_wstring(c.item);
                return id16.empty() ? S_OK : Str(out, id16);
            }
            case UIA_ClassNamePropertyId: {
                const char* n = typeid(*c.w).name();
                if (strncmp(n, "class ", 6) == 0) n += 6;
                return Str(out, Widen(n));
            }
            case UIA_IsEnabledPropertyId: return Bool(out, c.w->IsEnabled() && (c.item < 0 || c.it.enabled));
            case UIA_IsKeyboardFocusablePropertyId: return Bool(out, c.w->focusable);
            case UIA_HasKeyboardFocusPropertyId: return Bool(out, FocusRef(c.host) == Ref{c.w, c.item});
            case UIA_IsOffscreenPropertyId:
                return Bool(out, Offscreen(c.host, c.w, c.item >= 0 ? c.it.rect : c.w->rect));
            case UIA_IsPasswordPropertyId: return Bool(out, c.item < 0 && c.a.password);
            default: return S_OK;
        }
    }

    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return w_ ? S_OK : UiaHostProviderFromHwnd(hwnd_, out);
    }

    // IRawElementProviderFragment
    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection dir, IRawElementProviderFragment** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        Ctx c;
        if (!Load(c)) return UIA_E_ELEMENTNOTAVAILABLE;
        const Ref self{c.w, c.item};
        Ref to;
        bool found = false;
        if (dir == NavigateDirection_Parent) {
            if (!c.w) return S_OK;
            to = ParentOf(c.host, self);
            found = true;
        } else if (dir == NavigateDirection_FirstChild || dir == NavigateDirection_LastChild) {
            found = EndChild(c.host, self, dir == NavigateDirection_FirstChild, to);
        } else if (c.w) {
            found = Sibling(c.host, self, dir == NavigateDirection_NextSibling, to);
        }
        if (found) *out = Make(hwnd_, to);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        Ctx c;
        if (!Load(c)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (!c.w) return S_OK;  // the window's id comes from its HWND
        const int ids[] = {UiaAppendRuntimeId, serial_, item_ + 1};
        *out = SafeArrayCreateVector(VT_I4, 0, 3);
        if (!*out) return E_OUTOFMEMORY;
        for (LONG i = 0; i < 3; ++i) SafeArrayPutElement(*out, &i, const_cast<int*>(&ids[i]));
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* out) override {
        if (!out) return E_POINTER;
        *out = {};
        Ctx c;
        if (!Load(c)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (!c.w) return S_OK;  // the window's rect comes from its HWND
        const Rect r = c.item >= 0 ? c.it.rect : c.w->rect;
        if (Offscreen(c.host, c.w, r)) return S_OK;
        POINT o{0, 0};
        ClientToScreen(hwnd_, &o);
        const double s = c.host->Scale();
        *out = {o.x + r.x * s, o.y + r.y * s, r.w * s, r.h * s};
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetFocus() override {
        Ctx c;
        if (!Load(c)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (!c.w) return S_OK;
        if (c.host->IsBlockedByModal(c.w)) return UIA_E_ELEMENTNOTENABLED;
        if (c.item >= 0 && c.a.selectItem) c.a.selectItem(c.item);
        if (c.w->focusable) c.host->SetFocus(c.w, true);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (!HostOf(hwnd_)) return UIA_E_ELEMENTNOTAVAILABLE;
        *out = Make(hwnd_, {});
        return S_OK;
    }

    // IRawElementProviderFragmentRoot
    HRESULT STDMETHODCALLTYPE ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        Ctx c;
        if (!Load(c)) return UIA_E_ELEMENTNOTAVAILABLE;
        POINT pt{static_cast<LONG>(x), static_cast<LONG>(y)};
        ScreenToClient(hwnd_, &pt);
        const float s = c.host->Scale(), dx = static_cast<float>(pt.x) / s, dy = static_cast<float>(pt.y) / s;
        // The host's hit test: popups on top first (stopping at the top modal popup), then the tree.
        const size_t modalIdx = c.host->TopModalPopupIndex();
        const size_t stopAt = modalIdx < c.host->PopupCount() ? modalIdx : 0;
        Widget* hit = nullptr;
        for (size_t i = c.host->PopupCount(); i-- > stopAt && !hit;)
            if (Widget* p = c.host->PopupAt(i)) hit = p->HitTest(dx, dy);
        if (!hit && modalIdx >= c.host->PopupCount() && c.host->Root()) hit = c.host->Root()->HitTest(dx, dy);
        Ref r = hit ? Exposed(c.host, hit) : Ref{};
        if (r.w) {
            const A11y a = Describe(r.w);
            for (int i = 0; i < a.items && a.item; ++i) {
                A11y::Item it;
                a.item(i, it);
                if (it.role != Role::Skip && it.rect.Contains(dx, dy)) {
                    r.item = i;
                    break;
                }
            }
        }
        *out = Make(hwnd_, r);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        Ctx c;
        if (!Load(c)) return UIA_E_ELEMENTNOTAVAILABLE;
        const Ref r = FocusRef(c.host);
        if (r.w) *out = Make(hwnd_, r);
        return S_OK;
    }

    // IInvokeProvider: after this call returns, as UI Automation asks (the click may open a
    // dialog or destroy this very widget).
    HRESULT STDMETHODCALLTYPE Invoke() override { return Later(); }

    // IToggleProvider
    HRESULT STDMETHODCALLTYPE Toggle() override { return Later(); }
    HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* out) override {
        if (!out) return E_POINTER;
        Ctx c;
        if (!Load(c) || !c.w) return UIA_E_ELEMENTNOTAVAILABLE;
        *out = (c.item >= 0 ? c.it.toggle : c.a.toggle) > 0 ? ToggleState_On : ToggleState_Off;
        return S_OK;
    }

    // IValueProvider
    HRESULT STDMETHODCALLTYPE SetValue(LPCWSTR v) override {
        Ctx c;
        if (!Load(c) || !c.w) return UIA_E_ELEMENTNOTAVAILABLE;
        if (c.host->IsBlockedByModal(c.w)) return UIA_E_ELEMENTNOTENABLED;
        if (c.a.role == Role::Slider) return SetValue(v ? _wtof(v) : 0.0);  // a slider's text value is read-only
        if (!c.a.setValue || !c.w->IsEnabled()) return UIA_E_ELEMENTNOTENABLED;
        Acted();
        c.a.setValue(v ? v : L"");
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_Value(BSTR* out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        Ctx c;
        if (!Load(c) || !c.w) return UIA_E_ELEMENTNOTAVAILABLE;
        *out = SysAllocStringLen(c.a.value.data(), static_cast<UINT>(c.a.value.size()));
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL* out) override {
        if (!out) return E_POINTER;
        Ctx c;
        if (!Load(c) || !c.w) return UIA_E_ELEMENTNOTAVAILABLE;
        *out = c.a.role == Role::Slider ? !c.a.setRange : !c.a.setValue;
        return S_OK;
    }

    // IRangeValueProvider
    HRESULT STDMETHODCALLTYPE SetValue(double v) override {
        Ctx c;
        if (!Load(c) || !c.w) return UIA_E_ELEMENTNOTAVAILABLE;
        if (c.host->IsBlockedByModal(c.w)) return UIA_E_ELEMENTNOTENABLED;
        if (!c.a.setRange || !c.w->IsEnabled()) return UIA_E_ELEMENTNOTENABLED;
        if (v < c.a.min || v > c.a.max) return E_INVALIDARG;
        Acted();
        c.a.setRange(v);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_Value(double* out) override { return Num(out, [](const A11y& a) { return a.now; }); }
    HRESULT STDMETHODCALLTYPE get_Maximum(double* out) override { return Num(out, [](const A11y& a) { return a.max; }); }
    HRESULT STDMETHODCALLTYPE get_Minimum(double* out) override { return Num(out, [](const A11y& a) { return a.min; }); }
    HRESULT STDMETHODCALLTYPE get_SmallChange(double* out) override {
        return Num(out, [](const A11y& a) { return a.step > 0 ? a.step : (a.max - a.min) / 20; });
    }
    HRESULT STDMETHODCALLTYPE get_LargeChange(double* out) override {
        return Num(out, [](const A11y& a) { return a.step > 0 ? a.step * 10 : (a.max - a.min) / 10; });
    }

    // ISelectionItemProvider (single selection)
    HRESULT STDMETHODCALLTYPE Select() override {
        Ctx c;
        if (Load(c) && c.item < 0 && c.w && c.a.selected >= 0) return Later();  // as a click would
        if (!Load(c) || c.item < 0 || !c.a.selectItem) return UIA_E_ELEMENTNOTAVAILABLE;
        if (c.host->IsBlockedByModal(c.w)) return UIA_E_ELEMENTNOTENABLED;
        Acted();
        c.a.selectItem(c.item);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE AddToSelection() override { return Select(); }
    HRESULT STDMETHODCALLTYPE RemoveFromSelection() override { return UIA_E_INVALIDOPERATION; }
    HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL* out) override {
        if (!out) return E_POINTER;
        Ctx c;
        if (!Load(c)) return UIA_E_ELEMENTNOTAVAILABLE;
        *out = c.item >= 0 ? c.it.selected : c.a.selected > 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_SelectionContainer(IRawElementProviderSimple** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        Ctx c;
        if (!Load(c)) return UIA_E_ELEMENTNOTAVAILABLE;
        if (c.item < 0) return S_OK;  // a lone widget: no container to name
        *out = static_cast<IRawElementProviderSimple*>(Make(hwnd_, {c.w, -1}));
        return S_OK;
    }

    // IExpandCollapseProvider (menu rows with a submenu): the row opens it as Enter does.
    HRESULT STDMETHODCALLTYPE Expand() override { return Later(); }
    HRESULT STDMETHODCALLTYPE Collapse() override { return UIA_E_INVALIDOPERATION; }  // Left / Esc in the submenu
    HRESULT STDMETHODCALLTYPE get_ExpandCollapseState(ExpandCollapseState* out) override {
        if (!out) return E_POINTER;
        Ctx c;
        if (!Load(c) || c.item < 0) return UIA_E_ELEMENTNOTAVAILABLE;
        *out = c.it.expanded > 0 ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
        return S_OK;
    }

    // ITextProvider (fields): one line, one selection (the caret when empty).
    HRESULT STDMETHODCALLTYPE GetSelection(SAFEARRAY** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        Ctx c;
        if (!Load(c) || !c.w || !c.a.select) return UIA_E_ELEMENTNOTAVAILABLE;
        return OneRange(out, std::min(c.a.caret, c.a.anchor), std::max(c.a.caret, c.a.anchor));
    }
    HRESULT STDMETHODCALLTYPE GetVisibleRanges(SAFEARRAY** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        Ctx c;
        if (!Load(c) || !c.w || !c.a.select) return UIA_E_ELEMENTNOTAVAILABLE;
        return OneRange(out, 0, c.a.value.size());
    }
    HRESULT STDMETHODCALLTYPE RangeFromChild(IRawElementProviderSimple*, ITextRangeProvider** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return E_INVALIDARG;  // a field has no child elements
    }
    HRESULT STDMETHODCALLTYPE RangeFromPoint(UiaPoint pt, ITextRangeProvider** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        Ctx c;
        if (!Load(c) || !c.w || !c.a.select) return UIA_E_ELEMENTNOTAVAILABLE;
        size_t pos = c.a.caret;
        if (c.a.hitChar) {
            POINT p{static_cast<LONG>(pt.x), static_cast<LONG>(pt.y)};
            ScreenToClient(hwnd_, &p);
            const float s = c.host->Scale();
            pos = c.a.hitChar(static_cast<float>(p.x) / s, static_cast<float>(p.y) / s);
        }
        *out = new TextRange(hwnd_, w_, serial_, pos, pos);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_DocumentRange(ITextRangeProvider** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        Ctx c;
        if (!Load(c) || !c.w || !c.a.select) return UIA_E_ELEMENTNOTAVAILABLE;
        *out = new TextRange(hwnd_, w_, serial_, 0, c.a.value.size());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_SupportedTextSelection(SupportedTextSelection* out) override {
        if (!out) return E_POINTER;
        *out = SupportedTextSelection_Single;
        return S_OK;
    }

private:
    ~Node() = default;

    bool Load(Ctx& c) const { return a11y::Load(hwnd_, w_, serial_, item_, c, itemKey_); }
    void Acted() const { g_acted = {w_, serial_}; }

    // Runs the element's click on the window's thread after this call, if it still exists then.
    HRESULT Later() {
        Ctx c;
        if (!Load(c) || !c.w) return UIA_E_ELEMENTNOTAVAILABLE;
        if (c.host->IsBlockedByModal(c.w)) return UIA_E_ELEMENTNOTENABLED;
        if (!c.w->IsEnabled() || (c.item >= 0 && !c.it.enabled)) return UIA_E_ELEMENTNOTENABLED;
        Acted();
        c.host->Post([hwnd = hwnd_, w = w_, serial = serial_, item = item_, key = itemKey_] {
            Ctx now;
            if (!a11y::Load(hwnd, w, serial, item, now, key)) return;
            if (now.host->IsBlockedByModal(now.w)) return;
            if (item >= 0) {
                if (now.a.invokeItem) now.a.invokeItem(item);
            } else if (now.a.invoke) {
                now.a.invoke();
            } else {
                w->OnClick();
            }
        });
        return S_OK;
    }

    HRESULT OneRange(SAFEARRAY** out, size_t from, size_t to) const {
        *out = SafeArrayCreateVector(VT_UNKNOWN, 0, 1);
        if (!*out) return E_OUTOFMEMORY;
        auto* range = new TextRange(hwnd_, w_, serial_, from, to);
        LONG i = 0;
        const HRESULT hr = SafeArrayPutElement(*out, &i, static_cast<IUnknown*>(range));  // the array holds its own reference
        range->Release();
        return hr;
    }

    template <class F>
    HRESULT Num(double* out, F get) const {
        if (!out) return E_POINTER;
        Ctx c;
        if (!Load(c) || !c.w) return UIA_E_ELEMENTNOTAVAILABLE;
        *out = get(c.a);
        return S_OK;
    }

    static HRESULT Str(VARIANT* out, const std::wstring& s) {
        out->vt = VT_BSTR;
        out->bstrVal = SysAllocStringLen(s.data(), static_cast<UINT>(s.size()));
        return out->bstrVal ? S_OK : E_OUTOFMEMORY;
    }
    static HRESULT Bool(VARIANT* out, bool b) {
        out->vt = VT_BOOL;
        out->boolVal = b ? VARIANT_TRUE : VARIANT_FALSE;
        return S_OK;
    }

    LONG refs_ = 1;
    HWND hwnd_;
    Widget* w_;  // checked against Serials() before every use, never dereferenced unchecked
    int serial_ = 0;
    int item_;
    std::wstring itemKey_;
};

HRESULT TextRange::GetEnclosingElement(IRawElementProviderSimple** out) {
    if (!out) return E_POINTER;
    *out = nullptr;
    Ctx c;
    if (!Load(c)) return UIA_E_ELEMENTNOTAVAILABLE;
    *out = static_cast<IRawElementProviderSimple*>(Node::Make(hwnd_, {w_, -1}));
    return S_OK;
}

}  // namespace

bool WantsRoot(LPARAM objectId) {
    if (static_cast<LONG>(objectId) != UiaRootObjectId) return false;
    g_connected = true;
    g_recordOnce = true;
    return true;
}

LRESULT ReturnRoot(Host* host, WPARAM wp, LPARAM lp) {
    Node* root = Node::Make(host->Hwnd(), {});
    const LRESULT r = UiaReturnRawElementProvider(host->Hwnd(), wp, lp, root);
    root->Release();
    return r;
}

bool Recording() {
    return g_recordOnce || (g_connected && UiaClientsAreListening());
}

namespace {

// What a client last heard of an element whose changes are reported (see Report).
struct Snap {
    std::wstring name, value;
    int toggle = -1, selected = -1;
    double now = 0;
    size_t caret = 0, anchor = 0;
};
std::unordered_map<const Widget*, Snap>& Snaps() {
    static auto* m = new std::unordered_map<const Widget*, Snap>;
    return *m;
}

void RaiseProperty(Node* n, PROPERTYID id, VARIANT now) {
    VARIANT was;
    was.vt = VT_EMPTY;
    UiaRaiseAutomationPropertyChangedEvent(n, id, was, now);
}

// Raises the events of what changed in `w` since the last frame: a switch toggled with Space,
// a slider moved with the arrows, a tab or list entry selected, a field's text or caret.
void Report(Host* host, Widget* w) {
    const A11y a = Describe(w);
    Snap now;
    now.name = NameOf(w, a);
    now.value = a.value;
    now.toggle = a.toggle;
    now.now = a.now;
    if (a.selectItem && (a.role == Role::List || a.role == Role::Tab)) now.selected = a.focusedItem;
    now.caret = a.caret;
    now.anchor = a.anchor;
    auto [it, fresh] = Snaps().try_emplace(w, now);
    if (fresh) return;
    const Snap was = std::exchange(it->second, now);
    Node* n = Node::Make(host->Hwnd(), {w, -1});
    VARIANT v;
    if (now.name != was.name) {
        v.vt = VT_BSTR;
        v.bstrVal = SysAllocStringLen(now.name.data(), static_cast<UINT>(now.name.size()));
        RaiseProperty(n, UIA_NamePropertyId, v);
        SysFreeString(v.bstrVal);
    }
    if (now.toggle >= 0 && now.toggle != was.toggle) {
        v.vt = VT_I4;
        v.lVal = now.toggle ? ToggleState_On : ToggleState_Off;
        RaiseProperty(n, UIA_ToggleToggleStatePropertyId, v);
    }
    if (now.value != was.value && !a.password) {
        v.vt = VT_BSTR;
        v.bstrVal = SysAllocStringLen(now.value.data(), static_cast<UINT>(now.value.size()));
        RaiseProperty(n, UIA_ValueValuePropertyId, v);
        SysFreeString(v.bstrVal);
        if (a.select) UiaRaiseAutomationEvent(n, UIA_Text_TextChangedEventId);
    }
    // A slider with a text value moves once per change of that text: the seek bar of a playing
    // file says each second, not each frame.
    if (a.role == Role::Slider && (now.value.empty() ? now.now != was.now : now.value != was.value)) {
        v.vt = VT_R8;
        v.dblVal = now.now;
        RaiseProperty(n, UIA_RangeValueValuePropertyId, v);
    }
    if (a.select && (now.caret != was.caret || now.anchor != was.anchor))
        UiaRaiseAutomationEvent(n, UIA_Text_TextSelectionChangedEventId);
    n->Release();
    if (now.selected >= 0 && now.selected != was.selected && now.selected < a.items) {
        Node* item = Node::Make(host->Hwnd(), {w, now.selected});
        UiaRaiseAutomationEvent(item, UIA_SelectionItem_ElementSelectedEventId);
        item->Release();
    }
}

}  // namespace

void SetCulture(unsigned long lcid) {
    g_culture = lcid;
}

void TextsPainted(Host* host, const std::vector<TextRecord>& texts) {
    g_recordOnce = false;
    std::unordered_map<const Widget*, std::wstring> frame;
    const TextRecord* last = nullptr;
    for (const TextRecord& t : texts) {
        if (t.faded || !t.owner) continue;
        // Text drawn twice in one place (outlines, shadows) counts once.
        if (last && last->owner == t.owner && last->text == t.text && last->box.x == t.box.x && last->box.y == t.box.y)
            continue;
        last = &t;
        std::wstring& s = frame[t.owner];
        if (s.size() > 400) continue;
        if (!s.empty()) s += L' ';
        s += t.text;
    }
    // Widgets not painted this time (scrolled away) keep what they showed last.
    for (auto& [w, s] : frame) Painted()[w] = std::move(s);
    if (!g_connected || !host || !host->Hwnd() || !UiaClientsAreListening()) return;
    const Ref focus = FocusRef(host);
    Widget* acted = const_cast<Widget*>(g_acted.w);
    if (acted) {
        auto s = Serials().find(acted);
        if (s == Serials().end() || s->second != g_acted.serial || acted->GetHost() != host) acted = nullptr;
    }
    // An element that comes back into focus is new to the client again, not a change.
    std::erase_if(Snaps(), [&](const auto& kv) {
        return kv.first != focus.w && kv.first != acted && kv.first->GetHost() == host;
    });
    if (focus.w) Report(host, focus.w);
    if (acted && acted != focus.w) Report(host, acted);
}

void Forget(const Widget* w) {
    if (!Serials().empty()) Serials().erase(w);
    if (!Painted().empty()) Painted().erase(w);
    if (!Snaps().empty()) Snaps().erase(w);
    if (g_acted.w == w) g_acted = {};
}

void WindowDestroyed(HWND hwnd) {
    // Clients drop their references to this window's elements.
    if (g_connected) UiaReturnRawElementProvider(hwnd, 0, 0, nullptr);
}

void FocusChanged(Host* host) {
    if (!g_connected || !host || !host->Hwnd() || !UiaClientsAreListening()) return;
    const Ref r = FocusRef(host);
    if (!r.w) return;
    Node* n = Node::Make(host->Hwnd(), r);
    UiaRaiseAutomationEvent(n, UIA_AutomationFocusChangedEventId);
    n->Release();
}

void StructureChanged(Host* host) {
    if (!g_connected || !host || !host->Hwnd() || !UiaClientsAreListening()) return;
    Node* n = Node::Make(host->Hwnd(), {});
    UiaRaiseStructureChangedEvent(n, StructureChangeType_ChildrenInvalidated, nullptr, 0);
    n->Release();
}

void Announce(Host* host, const std::wstring& text) {
    if (!g_connected || !host || !host->Hwnd() || text.empty() || !UiaClientsAreListening()) return;
    Node* n = Node::Make(host->Hwnd(), {});
    BSTR t = SysAllocStringLen(text.data(), static_cast<UINT>(text.size()));
    BSTR id = SysAllocString(L"moonbow.status");
    UiaRaiseNotificationEvent(n, NotificationKind_ActionCompleted, NotificationProcessing_ImportantMostRecent, t, id);
    SysFreeString(t);
    SysFreeString(id);
    n->Release();
}

}  // namespace ui::a11y
