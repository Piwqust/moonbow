// First-run window (design/explorations/2026-12-19-onboarding.html, 1090x760 DIP): how much of Moonbow one needs.
//   Ask      one question, three answers: only the player, with a library, everything. The moonbow above them
//            lights a band for each step, as many as its logo has.
//   Parts    "choose part by part": the switches of core/Parts.h beside a window that follows them
//   Folders  where the films and the music are; only for those who chose one of the two
// The theme is Windows' own, the accent stays in Settings, and the basic keys come as a hint at the first playback
// (PlayerView). Closing the window at any point keeps what is chosen by then, without folders.
#include "app/Dialogs.h"

#include "app/App.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/dialogs/DialogKit.h"
#include "app/dialogs/MiniWindow.h"
#include "app/library/LibraryCommon.h"
#include "core/Parts.h"
#include "core/Paths.h"
#include "core/SettingsSchema.h"
#include "gfx/Bow.h"
#include "gfx/Text.h"
#include "library/MediaTypes.h"

#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace app {

using namespace ui;
using namespace dlg;

namespace {

constexpr float kW = 1090, kH = 760;
constexpr float kEdge = 44, kFootY = 686, kFootH = 40;
constexpr UINT kBowMs = 33;

Config& Cfg() {
    return TheApp().config();
}

settings::Lang Lang() {
    return CurrentLanguage() == Language::Russian ? settings::Lang::Ru : settings::Lang::En;
}

bool IsDir(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return !p.empty() && a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// The user's Videos or Music folder; empty when there is none.
std::wstring KnownFolder(REFKNOWNFOLDERID id, const wchar_t* testName) {
    // A test instance must never offer the owner's real folders: one click would scan them.
    if (ui::Host::Automation()) return IsDir(DataFilePath(testName)) ? DataFilePath(testName) : std::wstring();
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) out = p;
    CoTaskMemFree(p);
    return IsDir(out) ? out : std::wstring();
}

// A whole drive, the user profile or Windows: thousands of folders that hold no media, and a
// slow first scan. 1 = a drive, 2 = one of those folders, 0 = neither.
int TooBroad(const std::wstring& p) {
    const std::wstring key = library::PathKey(p);
    if (key.size() <= 3 && key.size() >= 2 && key[1] == L':') return 1;
    for (REFKNOWNFOLDERID id : {FOLDERID_Profile, FOLDERID_Windows}) {
        PWSTR known = nullptr;
        const bool same =
            SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &known)) && known && library::PathKey(known) == key;
        CoTaskMemFree(known);
        if (same) return 2;
    }
    return 0;
}

// How many files of these kinds a folder holds. Any thread; gives up after two seconds with what it has.
long long CountMedia(const std::wstring& folder, bool videos, bool music) {
    namespace fs = std::filesystem;
    const ULONGLONG until = GetTickCount64() + 2000;
    long long n = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(library::LongPath(folder), fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end && GetTickCount64() < until; it.increment(ec)) {
        const library::MediaKind kind = library::KindOf(it->path().filename().wstring());
        n += (kind == library::MediaKind::Video && videos) || (kind == library::MediaKind::Audio && music);
    }
    return n;
}

// Page whose children sit at fixed design coordinates (relative to the page); a height of 0
// takes the child's measured height. Fades and slides in when the step changes.
class Page : public Widget {
public:
    Page() {
        width = Length::Grow();
        height = Length::Grow();
    }
    AnimFloat appear{1.0f, AnimFloat::Impact::Paint};
    float direction = 1;
    std::function<void(Painter&)> backdrop;

    template <class T, class... A>
    T* At(Rect r, A&&... args) {
        T* w = Add<T>(std::forward<A>(args)...);
        spots_.push_back({w, r});
        return w;
    }
    void Place(Widget* w, Rect r) {
        for (auto& spot : spots_)
            if (spot.first == w) spot.second = r;
    }
    // In the row of buttons along the bottom, from its right end to the left.
    template <class T>
    T* Foot(std::unique_ptr<T> w, float gap) {
        T* raw = w.get();
        AddChild(std::move(w));
        const Size s = raw->Measure(500, kFootH);
        footX_ -= s.w;
        spots_.push_back({raw, {footX_, kFootY + (kFootH - s.h) / 2, s.w, s.h}});
        footX_ -= gap;
        return raw;
    }
    void OnLayout() override {
        for (auto& [w, r] : spots_) {
            Rect a = r.Offset(rect.x, rect.y);
            if (a.h <= 0) a.h = w->Measure(a.w, kH).h;
            w->Arrange(a);
        }
    }
    void Paint(Painter& p) override {
        p.PushOpacity(appear);
        if (backdrop) backdrop(p);
        p.PopOpacity();
    }
    void PaintChildren(Painter& p) override {
        const float k = appear;
        D2D1_MATRIX_3X2_F old;
        p.Ctx()->GetTransform(&old);
        if (k < 1) p.Ctx()->SetTransform(D2D1::Matrix3x2F::Translation((1 - k) * 16 * direction, 0) * old);
        p.PushOpacity(k);
        Widget::PaintChildren(p);
        p.PopOpacity();
        p.Ctx()->SetTransform(old);
    }

private:
    std::vector<std::pair<Widget*, Rect>> spots_;
    float footX_ = kW - kEdge;
};

// One of the three answers: the window it makes, its name and what it holds.
class AnswerCard : public Widget {
public:
    static constexpr float kMiniW = 316, kMiniH = 193;
    AnswerCard(int level, const wchar_t* title, const wchar_t* text) : title_(Tr(title)), text_(Tr(text)) {
        interactive = focusable = true;
        mini_ = Add<MiniWindow>(kMiniW / 1280);
        mini_->Show(parts::Preset(level), false);
    }
    void Select(bool on, bool animate) {
        selected_ = on;
        if (animate) lift_.To(on ? 1.0f : 0.0f, 260);
        else lift_.Set(on ? 1.0f : 0.0f);
        Invalidate();
    }
    void Describe(A11y& a) override {
        a.role = Role::ListItem;
        a.name = title_ + L". " + text_;
        a.selected = selected_ ? 1 : 0;
    }
    void OnLayout() override { mini_->Arrange({rect.x, rect.y + 6, kMiniW, kMiniH}); }
    void PaintChildren(Painter& p) override {
        const Palette& c = P();
        const float k = lift_;
        D2D1_MATRIX_3X2_F old;
        p.Ctx()->GetTransform(&old);
        p.Ctx()->SetTransform(D2D1::Matrix3x2F::Translation(0, -6 * k) * old);
        const Rect mini = mini_->rect;
        p.Fill(mini, c.bgBase, kRadiusCard);  // no band of the moonbow through a faded window
        p.Shadow(mini, 8, 22, 10, 0.25f + 0.25f * k);
        p.PushOpacity(std::max(hover_.Get() * 0.8f, 0.5f + 0.5f * k));
        Widget::PaintChildren(p);
        p.PopOpacity();
        if (k > 0) p.Stroke(mini.Inset(-2), c.accent.Fade(k), 10, 2);
        p.Ctx()->SetTransform(old);
        PaintFocusRing(p, mini.Inset(-5), 13);
        p.Text(title_, {rect.x, mini.Bottom() + 14, rect.w, 26}, TextStyle::Section,
               Color::Mix(c.textSecondary, c.textPrimary, std::max(k, hover_.Get())));
        p.Text(text_, {rect.x, mini.Bottom() + 46, rect.w - 8, 64}, TextStyle::Body,
               Color::Mix(c.textTertiary, c.textSecondary, k), HAlign::Leading, VAlign::Top, gfx::kTextWrap);
    }
    void OnMouseEnter() override { hover_.To(1, 150); }
    void OnMouseLeave() override { hover_.To(0, 200); }

private:
    std::wstring title_, text_;
    MiniWindow* mini_ = nullptr;
    bool selected_ = false;
    AnimFloat lift_{0, AnimFloat::Impact::Paint}, hover_{0, AnimFloat::Impact::Paint};
};

// A row with a switch at its end; a click anywhere on it switches.
class SwitchRow : public Widget {
public:
    SwitchRow(std::string icon, std::wstring name, std::wstring text, bool on, std::function<void(bool)> changed)
        : icon_(std::move(icon)), name_(std::move(name)), text_(std::move(text)), changed_(std::move(changed)) {
        interactive = focusable = true;
        toggle_ = Add<Toggle>(on);
        toggle_->interactive = toggle_->focusable = false;
    }
    bool boxed = false;  // on a panel of its own (the folders) instead of under a line
    bool first = false;  // no line above
    void Set(bool on) { toggle_->SetValue(on); }
    void SetText(std::wstring text) {
        text_ = std::move(text);
        Invalidate();
    }
    void OnClick() override {
        toggle_->SetValue(!toggle_->Value());
        Invalidate();
        changed_(toggle_->Value());
    }
    void Describe(A11y& a) override {
        a.role = Role::CheckBox;
        a.name = name_;
        a.help = text_;
        a.toggle = toggle_->Value() ? 1 : 0;
    }
    void OnLayout() override {
        const Size s = toggle_->Measure(rect.w, rect.h);
        toggle_->Arrange({rect.Right() - Pad() - s.w, rect.Cy() - s.h / 2, s.w, s.h});
    }
    void Paint(Painter& p) override {
        const Palette& c = P();
        if (boxed) p.Fill(rect, c.bgPanel, kRadiusCard);
        else if (!first) p.Fill({rect.x, rect.y, rect.w, 1}, c.lineSubtle);
        if (IsHot()) p.Fill(boxed ? rect : Rect{rect.x - 8, rect.y + 3, rect.w + 16, rect.h - 5}, c.hover, kRadiusCard);
        PaintFocusRing(p, boxed ? rect : Rect{rect.x - 8, rect.y + 3, rect.w + 16, rect.h - 5}, 8);
        const bool on = toggle_->Value();
        const float x = rect.x + Pad(), textX = x + 38;
        const float textW = toggle_->rect.x - 12 - textX;
        p.Icon(icon_, {x, rect.Cy() - 11, 22, 22}, on ? c.textPrimary : c.textTertiary, on ? c.accentMid : c.textDisabled);
        p.Text(name_, {textX, rect.Cy() - 20, textW, 22}, TextStyle::Body, on ? c.textPrimary : c.textSecondary);
        p.Text(text_, {textX, rect.Cy() + 2, textW, 17}, TextStyle::Small, c.textTertiary);
    }

private:
    float Pad() const { return boxed ? 18.0f : 0.0f; }
    std::string icon_;
    std::wstring name_, text_;
    std::function<void(bool)> changed_;
    Toggle* toggle_;
};

// A language by its own name; the current one is lit.
class LanguageLink : public LinkButton {
public:
    LanguageLink(std::wstring name, bool current) : LinkButton(std::move(name)), current_(current) {}
    void Describe(A11y& a) override { a.selected = current_ ? 1 : 0; }
    void Paint(Painter& p) override {
        const Palette& c = P();
        PaintFocusRing(p, rect.Inset(-4), kRadiusControl);
        p.Text(text, rect, style, current_ || IsHot() ? c.textPrimary : c.textTertiary);
    }

private:
    bool current_;
};

// The window the switches make, and beside it what has no place in it: the meters, the scopes and the TV.
class Preview : public Widget {
public:
    static constexpr float kMiniW = 820, kMiniH = 500;
    Preview() {
        clipChildren = true;
        mini_ = Add<MiniWindow>(kMiniW / 1280);
    }
    void Show(const parts::Set& s, bool animate) {
        mini_->Show(s, animate);
        for (size_t i = 0; i < std::size(kBeside); ++i) {
            const float to = s[kBeside[i]] ? 1.0f : 0.0f;
            if (animate) beside_[i].To(to, 360);
            else beside_[i].Set(to);
        }
        Invalidate();
    }
    void OnLayout() override { mini_->Arrange({rect.x + kEdge, rect.y + 104, kMiniW, kMiniH}); }
    void Paint(Painter& p) override {
        const Palette& c = P();
        p.Fill(rect, c.bgDeep);
        gfx::ComPtr<ID2D1GradientStopCollection> stops;
        gfx::ComPtr<ID2D1RadialGradientBrush> glow;
        const Color light = Color::Mix(c.bgDeep, c.textPrimary, Theme::Get().Mode() == ThemeMode::Dark ? 0.09f : 0.0f);
        const D2D1_GRADIENT_STOP stop[] = {{0, light.Fade(p.Opacity()).D2D()}, {1, light.Fade(0).D2D()}};
        if (SUCCEEDED(p.Ctx()->CreateGradientStopCollection(stop, 2, &stops)) &&
            SUCCEEDED(p.Ctx()->CreateRadialGradientBrush(
                D2D1::RadialGradientBrushProperties({rect.x + rect.w * 0.6f, rect.y + rect.h * 0.35f}, {0, 0}, rect.w * 0.9f, rect.h * 0.7f),
                stops.Get(), &glow)))
            p.Ctx()->FillRectangle(rect.D2D(), glow.Get());
        p.Text(Tr(L"This is how your Moonbow will look"), {rect.x + kEdge, rect.y + 58, rect.w - kEdge, 24}, TextStyle::Body, c.textSecondary);
        p.Shadow(mini_->rect, 8, 30, 16, 0.4f);
    }
    void PaintOver(Painter& p) override {
        const Palette& c = P();
        const wchar_t* names[] = {L"Audio meters", L"Video scopes", L"On the TV"};
        // The window fades out under them: its texts would show through the gaps.
        float any = 0;
        for (const Fade& f : beside_) any = std::max(any, f.Get());
        const Rect foot{rect.x, rect.y + 490, rect.w, 118};
        gfx::ComPtr<ID2D1GradientStopCollection> stops;
        gfx::ComPtr<ID2D1LinearGradientBrush> fade;
        const Color ground = c.bgDeep.Fade(any * p.Opacity());
        const D2D1_GRADIENT_STOP stop[] = {{0, ground.Fade(0).D2D()}, {0.6f, ground.D2D()}, {1, ground.D2D()}};
        if (any > 0 && SUCCEEDED(p.Ctx()->CreateGradientStopCollection(stop, 3, &stops)) &&
            SUCCEEDED(p.Ctx()->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0, foot.y}, {0, foot.Bottom()}), stops.Get(), &fade)))
            p.Ctx()->FillRectangle(foot.D2D(), fade.Get());
        for (size_t i = 0; i < std::size(kBeside); ++i) {
            const float k = beside_[i];
            if (k <= 0) continue;
            p.PushOpacity(k);
            const Rect r{rect.x + 24 + static_cast<float>(i) * 200, rect.y + 520 + (1 - k) * 26, 188, 150};
            p.Shadow(r, 8, 20, 10, 0.45f);
            p.Fill(r, c.bgChrome, kRadiusCard);
            p.Stroke(r, c.lineStrong, kRadiusCard);
            p.Text(Tr(names[i]), {r.x + 10, r.y, r.w - 20, 24}, TextStyle::Small, c.textSecondary);
            const Rect body{r.x + 6, r.y + 24, r.w - 12, r.h - 30};
            if (i == 2) {
                const Rect screen{body.x + 10, body.y + 2, body.w - 20, 98};
                p.Fill(screen.Inset(-3), Color::Hex(0x050608), 5);
                PaintStill(p, {0, 0, 420, 227}, screen, 3);
                p.Fill({screen.Cx() - 22, screen.Bottom() + 10, 44, 3}, c.lineControl, 1.5f);
            } else {
                PaintStill(p, i == 0 ? kMetersStill : kScopesStill, body, 4);
            }
            p.PopOpacity();
        }
    }

private:
    static constexpr parts::Part kBeside[] = {parts::Meters, parts::Colorist, parts::Tv};
    struct Fade : AnimFloat {
        Fade() : AnimFloat(0, Impact::Paint) {}
    };
    MiniWindow* mini_;
    Fade beside_[std::size(kBeside)];
};

// "Another folder": the same size as the folders above it, outlined.
class AddRow : public Widget {
public:
    AddRow() { interactive = focusable = true; }
    void Paint(Painter& p) override {
        const Palette& c = P();
        if (IsHot()) p.Fill(rect, c.hover, kRadiusCard);
        p.Stroke(rect, c.line, kRadiusCard);
        PaintFocusRing(p, rect, 8);
        p.Icon("add", {rect.x + 18, rect.Cy() - 11, 22, 22}, c.textSecondary);
        p.Text(Tr(L"Another folder"), {rect.x + 56, rect.y, rect.w - 74, rect.h}, TextStyle::Body, c.textPrimary);
    }
};

}  // namespace

// --- the window ----------------------------------------------------------------------------------

class OnboardingWindow {
public:
    explicit OnboardingWindow(std::function<void()> done) : done_(std::move(done)) {}

    bool Open() {
        MainWindow* main = TheApp().main();
        HostOptions o;
        o.title = Tr(L"Moonbow Setup");
        o.width = kW;
        o.height = kH;
        o.minWidth = kW;
        o.minHeight = kH;
        o.resizable = false;
        o.owner = main ? main->Hwnd() : nullptr;
        o.showInTaskbar = false;
        if (!host_.Create(o)) return false;
        for (const auto& [path, part] : {std::pair{KnownFolder(FOLDERID_Videos, L"Videos"), parts::Videos},
                                         std::pair{KnownFolder(FOLDERID_Music, L"Music"), parts::Music}})
            if (!path.empty()) folders_.push_back({path, part, TooBroad(path) == 0});

        auto root = std::make_unique<Panel>();
        root->fill = [] { return P().bgBase; };
        root->dir = Dir::Stack;
        root->align = Align::Stretch;
        root->ncRole = NcRole::Caption;  // empty space drags the window
        root_ = root.get();
        host_.SetRoot(std::move(root));
        Go(Step::Ask, false);

        host_.onKey = [this](const KeyEvent& e) { return OnKey(e); };
        host_.onCloseRequest = [this] {
            Finish(false);
            return false;
        };
        langConn_ = Connect(TheApp().languageChanged, [this] {
            SetWindowTextW(host_.Hwnd(), Tr(L"Moonbow Setup"));
            GoLater(step_, false);
        });
        if (main) EnableWindow(main->Hwnd(), FALSE);
        if (!AnimFloat::ReducedMotion()) host_.StartTimer(kBowMs, [this] { DrawBow(); }, true);
        DrawBow();
        host_.Show();
        return true;
    }

    // `folders`: the last page was answered. Closing the window earlier adds none: what is scanned is only what
    // the user said yes to.
    void Finish(bool folders) {
        if (finished_) return;
        finished_ = true;
        MainWindow* main = TheApp().main();
        parts::Apply(Cfg(), set_);
        if (folders) AddFolders();
        // Re-enable the owner before this window goes away so activation returns to it.
        if (main) EnableWindow(main->Hwnd(), TRUE);
        ShowWindow(host_.Hwnd(), SW_HIDE);
        auto done = std::move(done_);
        if (done) done();
        if (main) main->Post([] { Instance().reset(); });
    }

    static std::unique_ptr<OnboardingWindow>& Instance() {
        static std::unique_ptr<OnboardingWindow> instance;
        return instance;
    }

private:
    enum class Step { Ask, Parts, Folders };

    struct Folder {
        std::wstring path;
        parts::Part part = parts::kCount;  // the known folder of that part; kCount: added by hand
        bool on = true;
        long long files = -1;  // -1: not counted yet
        SwitchRow* row = nullptr;
    };

    bool Wants(parts::Part p) const { return set_[p]; }

    // --- steps -----------------------------------------------------------------------------------

    // Rebuilding the page destroys the widget whose click is being handled: defer it.
    void GoLater(Step step, bool animate) {
        host_.Post([this, step, animate] {
            if (!finished_) Go(step, animate);
        });
    }

    void Go(Step step, bool animate) {
        for (Folder& f : folders_) f.row = nullptr;
        cards_ = {};
        rows_.clear();
        root_->ClearChildren();
        page_ = root_->Add<Page>();
        page_->direction = step >= step_ ? 1.0f : -1.0f;
        step_ = step;
        Widget* primary = step == Step::Ask ? BuildAsk() : step == Step::Parts ? BuildParts() : BuildFolders();
        page_->appear.Set(animate ? 0.0f : 1.0f);
        if (animate) page_->appear.To(1.0f, 220, Ease::Out);
        host_.RequestLayout();
        host_.SetFocus(primary, false);
    }

    // The answer is given: folders first when there is a library to fill.
    void Next() {
        if (step_ != Step::Folders && (Wants(parts::Videos) || Wants(parts::Music))) {
            before_ = step_;
            GoLater(Step::Folders, true);
        } else {
            host_.Post([this] { Finish(step_ == Step::Folders); });
        }
    }

    void Back() {
        if (step_ == Step::Folders) GoLater(before_, true);
        else if (step_ == Step::Parts) GoLater(Step::Ask, true);
    }

    bool OnKey(const KeyEvent& e) {
        if (e.key == VK_ESCAPE) {
            Finish(false);
            return true;
        }
        if (e.key == VK_RETURN) {
            Next();
            return true;
        }
        if ((e.key == VK_LEFT && e.mods.alt) || e.key == VK_BACK) {
            Back();
            return true;
        }
        if (step_ == Step::Ask && (e.key == VK_LEFT || e.key == VK_RIGHT)) {
            const int level = parts::Level(set_);
            Pick(std::clamp(level ? level + (e.key == VK_RIGHT ? 1 : -1) : 2, 1, 3));
            return true;
        }
        return false;
    }

    DButton* Primary(const wchar_t* text) {
        auto button = std::make_unique<DButton>(Tr(text), BtnStyle::Solid, TextStyle::Heading);
        button->height = Length::Px(kFootH);
        button->onClick = [this] { Next(); };
        return page_->Foot(std::move(button), 22);
    }
    LinkButton* Link(const wchar_t* text, std::function<void()> action) {
        auto link = std::make_unique<LinkButton>(Tr(text), TextStyle::Body);
        link->onClick = std::move(action);
        return page_->Foot(std::move(link), 22);
    }
    Label* Heading(Rect r, const wchar_t* text) {
        auto* l = page_->At<Label>(r, Tr(text), TextStyle::Display, Tone::Primary);
        l->wrap = true;
        return l;
    }

    // --- one question ------------------------------------------------------------------------------

    Widget* BuildAsk() {
        page_->backdrop = [this](Painter& p) {
            if (ID2D1Bitmap* bow = bow_.Bitmap())
                p.Ctx()->DrawBitmap(bow, D2D1::RectF(0, 0, kW, kH / 2), p.Opacity(), D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        };
        Heading({0, 216, kW, 0}, L"How much Moonbow do you need?")->halign = HAlign::Center;
        page_->At<Label>(Rect{0, 264, kW, 24}, Tr(L"The rest stays out of your way. You can turn it on at any time."),
                         TextStyle::Large, Tone::Secondary)
            ->halign = HAlign::Center;
        const std::pair<const wchar_t*, const wchar_t*> answers[] = {
            {L"Only the player", L"Open a file and watch. No sections, no\u00A0folders."},
            {L"Player and library", L"Films, series and music from your folders, playlists, your TV."},
            {L"All of it", L"Radio, podcasts, torrents, and tools for sound and color too."}};
        for (int i = 0; i < 3; ++i) {
            cards_[static_cast<size_t>(i)] =
                page_->At<AnswerCard>(Rect{kEdge + static_cast<float>(i) * 343, 338, AnswerCard::kMiniW, 318}, i + 1, answers[i].first,
                                      answers[i].second);
            cards_[static_cast<size_t>(i)]->onClick = [this, i] { Pick(i + 1); };
        }
        ShowPick(false);
        // The language at the left: whoever reads the other one should not go through the setup in it.
        const bool en = CurrentLanguage() == Language::English;
        float x = kEdge;
        for (const auto& [name, code] : {std::pair<const wchar_t*, const char*>{L"Русский", "ru"}, {L"English", "en"}}) {
            auto* l = page_->At<LanguageLink>(Rect{}, name, (std::string(code) == "en") == en);
            l->onClick = [code = std::string(code)] { Cfg().SetString("general.language", code); };
            const Size s = l->Measure(200, kFootH);
            page_->Place(l, {x, kFootY + (kFootH - s.h) / 2, s.w, s.h});
            x += s.w + 14;
        }
        Widget* start = Primary(L"Start");
        Link(L"Choose part by part", [this] { GoLater(Step::Parts, true); });
        return start;
    }

    void Pick(int level) {
        set_ = parts::Preset(level);
        ShowPick(true);
    }
    void ShowPick(bool animate) {
        const int level = parts::Level(set_);
        for (int i = 0; i < 3; ++i)
            if (AnswerCard* c = cards_[static_cast<size_t>(i)]) c->Select(level == i + 1, animate);
        if (AnimFloat::ReducedMotion()) DrawBow();
    }

    void DrawBow() {
        if (finished_ || step_ != Step::Ask) return;
        // A set of one's own lights as many bands as it has of the parts.
        const int level = parts::Level(set_);
        const int bands = level ? level : parts::Library(set_) ? 2 : 1;
        const double now = AnimFloat::Now();
        if (bowSince_ < 0) bowSince_ = now;
        const bool still = AnimFloat::ReducedMotion();
        for (int i = 0; i < 3; ++i) {
            // One after another when the window opens.
            const float to = i < bands && (still || now - bowSince_ > 200 + i * 350) ? 1.0f : 0.0f;
            float& l = light_[static_cast<size_t>(i)];
            l = still ? to : l + (to - l) * 0.14f;
        }
        const float scale = std::min(host_.Scale(), 1.5f);  // soft light: more pixels would not show
        bow_.Render(static_cast<UINT>(kW * scale), static_cast<UINT>(kH * scale), 8 + static_cast<float>((now - bowSince_) / 1000), light_,
                    P().bgBase.D2D(), Theme::Get().Mode() == ThemeMode::Light);
        if (page_) page_->Invalidate();
    }

    // --- part by part --------------------------------------------------------------------------------

    Widget* BuildParts() {
        constexpr float kLeftW = 366;
        preview_ = page_->At<Preview>(Rect{kEdge + kLeftW + kEdge - 2, 0, kW - 2 * kEdge - kLeftW + 2, kH});
        preview_->Show(set_, false);
        Heading({kEdge, 36, kLeftW, 0}, L"Put your Moonbow together");
        presets_ = page_->At<Segmented>(Rect{kEdge, 148, kLeftW, 38},
                                        std::vector<Choice>{{Tr(L"Player"), "1", {}}, {Tr(L"Library"), "2", {}}, {Tr(L"Everything"), "3", {}}},
                                        parts::Level(set_) - 1);
        presets_->segmentWidth = kLeftW / 3;
        presets_->onChange = [this](int i) {
            set_ = parts::Preset(i + 1);
            for (auto& [part, row] : rows_) row->Set(set_[part]);
            preview_->Show(set_, true);
        };
        float y = 200;
        for (int i = 0; i < parts::kCount; ++i) {
            const settings::Item* item = settings::FindItem(parts::kKeys[i]);
            if (!item || item->hidden) continue;
            std::wstring text = item->Summary(Lang());
            if (!text.empty() && text.back() == L'.') text.pop_back();  // a caption here, not a sentence under a row
            const parts::Part part = static_cast<parts::Part>(i);
            auto* row = page_->At<SwitchRow>(Rect{kEdge, y, kLeftW, 54}, item->icon, item->Label(Lang()), std::move(text), set_[i],
                                             [this, part](bool on) {
                                                 set_[part] = on;
                                                 presets_->SetSelected(parts::Level(set_) - 1);
                                                 preview_->Show(set_, true);
                                             });
            row->first = rows_.empty();
            rows_.push_back({part, row});
            y += 54;
        }
        Widget* start = Primary(L"Start");
        Link(L"Back", [this] { Back(); });
        return start;
    }

    // --- folders ---------------------------------------------------------------------------------------

    Widget* BuildFolders() {
        constexpr float kBoxW = 620, kRowH = 64, kGap = 8;
        const float x = (kW - kBoxW) / 2;
        std::vector<Folder*> shown;
        for (Folder& f : folders_)
            if (f.part == parts::kCount || Wants(f.part)) shown.push_back(&f);
        const bool more = shown.size() < 5;  // the rest in Settings: there is no scrolling here
        const float rows = static_cast<float>(shown.size() + (more ? 1 : 0)) * (kRowH + kGap) - kGap;
        float y = std::max(90.0f, std::round((kFootY - rows - 100) / 2));
        const bool films = Wants(parts::Videos), music = Wants(parts::Music);
        Heading({x, y, kBoxW, 0}, films && music ? L"Where are your films and music?"
                                  : films        ? L"Where are your films?"
                                                 : L"Where is your music?");
        page_->At<Label>(Rect{x, y + 48, kBoxW, 24}, Tr(L"Moonbow only reads the folders. Nothing is moved or copied."), TextStyle::Large,
                         Tone::Secondary);
        y += 100;
        for (Folder* f : shown) {
            const std::wstring name = f->part == parts::Videos  ? std::wstring(Tr(L"Videos"))
                                      : f->part == parts::Music ? std::wstring(Tr(L"Music"))
                                                                : library::FileNameOf(f->path);
            f->row = page_->At<SwitchRow>(Rect{x, y, kBoxW, kRowH}, "folder", name.empty() ? f->path : name, Caption(*f), f->on,
                                          [path = f->path, this](bool on) {
                                              for (Folder& one : folders_)
                                                  if (one.path == path) one.on = on;
                                          });
            f->row->boxed = true;
            y += kRowH + kGap;
            if (f->files < 0) Count(f->path);
        }
        if (more) page_->At<AddRow>(Rect{x, y, kBoxW, kRowH})->onClick = [this] { host_.Post([this] { AddFolder(); }); };
        Widget* done = Primary(L"Finish");
        Link(L"Later", [this] { host_.Post([this] { Finish(false); }); });
        auto* back = page_->At<LinkButton>(Rect{}, std::wstring(Tr(L"Back")), TextStyle::Body);
        back->onClick = [this] { Back(); };
        const Size s = back->Measure(200, kFootH);
        page_->Place(back, {kEdge, kFootY + (kFootH - s.h) / 2, s.w, s.h});
        return done;
    }

    static std::wstring Caption(const Folder& f) {
        if (const int broad = TooBroad(f.path))
            return Tr(broad == 1 ? L"A whole drive: Moonbow would look through all of it. Better pick a folder."
                                 : L"A system folder: Moonbow would look through all of it. Better pick another.");
        return f.files < 0 ? f.path : f.path + L" · " + (f.files ? lib::CountFiles(f.files) : std::wstring(Tr(L"empty for now")));
    }

    void Count(const std::wstring& path) {
        if (TooBroad(path)) return;
        TheApp().RunInBackground([path, videos = Wants(parts::Videos), music = Wants(parts::Music)]() -> std::function<void()> {
            const long long n = CountMedia(path, videos, music);
            return [path, n] {
                OnboardingWindow* w = Instance().get();
                if (!w || w->finished_) return;
                for (Folder& f : w->folders_)
                    if (f.path == path) {
                        f.files = n;
                        if (f.row) f.row->SetText(Caption(f));
                    }
            };
        });
    }

    void AddFolder() {
        const std::wstring picked = PickFolder(host_.Hwnd());
        if (picked.empty() || finished_) return;
        for (Folder& f : folders_)
            if (library::PathKey(f.path) == library::PathKey(picked)) {
                f.on = true;
                return Go(Step::Folders, false);
            }
        folders_.push_back({picked, parts::kCount, TooBroad(picked) == 0});
        Go(Step::Folders, false);
    }

    void AddFolders() {
        library::MediaLibrary& library = TheApp().library();
        bool changed = false;
        for (const Folder& f : folders_)
            if (f.on && (f.part == parts::kCount || Wants(f.part))) changed |= library.AddRoot(f.path);
        if (!changed) return;
        library.Save();
        // After App::SyncParts, posted when the parts were set: it says what to look for.
        if (MainWindow* main = TheApp().main()) main->Post([] { TheApp().library().Rescan(); });
    }

    Host host_;
    std::function<void()> done_;
    Panel* root_ = nullptr;
    Page* page_ = nullptr;
    Step step_ = Step::Ask, before_ = Step::Ask;
    parts::Set set_ = parts::Preset(2);
    std::array<AnswerCard*, 3> cards_{};
    std::vector<std::pair<parts::Part, SwitchRow*>> rows_;
    Segmented* presets_ = nullptr;
    Preview* preview_ = nullptr;
    std::vector<Folder> folders_;
    gfx::Bow bow_;
    std::array<float, 3> light_{};
    double bowSince_ = -1;
    bool finished_ = false;
    ScopedConnection langConn_;
};

void ShowOnboarding(std::function<void()> done) {
    auto& inst = OnboardingWindow::Instance();
    if (inst) return;  // already open
    inst = std::make_unique<OnboardingWindow>(std::move(done));
    if (!inst->Open()) {
        auto failed = std::move(inst);
        failed->Finish(false);
    }
}

}  // namespace app
