#include "ui/Host.h"

#include "Trace.h"
#include "gfx/Text.h"
#include "ui/Accessibility.h"
#include "ui/Controls.h"
#include "ui/Theme.h"

#include <dwmapi.h>
#include <imm.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

#include <oleidl.h>

#include <algorithm>
#include <cstdio>
#include <typeinfo>
#include <cmath>
#include <unordered_map>

namespace ui {

namespace {

constexpr wchar_t kHostClass[] = L"MoonbowHost";
constexpr UINT WM_APP_POST = WM_APP + 41;
// The resize band along the top, inside the title bar (the frame Windows keeps is on the other
// sides, outside the visible edge); over a button only its top pixel.
constexpr float kResizeTop = 4.0f;
constexpr float kResizeCorner = 16.0f;  // the corner zones' length along each edge
constexpr UINT kTooltipDelayMs = 550;
// Moving on from a shown tooltip within this time shows the next one at once, without the fade.
constexpr double kTooltipWarmMs = 400;

bool g_automation = false;
bool g_inKey = false;  // a key message is being handled: popups it opens don't animate
bool g_highContrast = false;
float g_textScale = 1.0f;
bool g_systemRead = false;

// Windows "Animation effects", high contrast and "Text size". --automation runs can't switch them
// (system settings): the variables MOONBOW_TEST_NO_ANIMATION / MOONBOW_TEST_HIGH_CONTRAST /
// MOONBOW_TEST_TEXT_SCALE (1.5, or 150) stand in there.
void ReadSystemSettings() {
    g_systemRead = true;
    BOOL animations = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0)) animations = TRUE;
    HIGHCONTRASTW hc{sizeof(hc)};
    g_highContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);
    // UISettings.TextScaleFactor keeps its value here, as a percentage (100 to 225).
    DWORD percent = 100, size = sizeof(percent);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Accessibility", L"TextScaleFactor", RRF_RT_REG_DWORD,
                     nullptr, &percent, &size) != ERROR_SUCCESS)
        percent = 100;
    float textScale = static_cast<float>(percent) / 100.0f;
    if (g_automation) {
        if (GetEnvironmentVariableW(L"MOONBOW_TEST_NO_ANIMATION", nullptr, 0)) animations = FALSE;
        if (GetEnvironmentVariableW(L"MOONBOW_TEST_HIGH_CONTRAST", nullptr, 0)) g_highContrast = true;
        wchar_t v[16] = {};
        if (GetEnvironmentVariableW(L"MOONBOW_TEST_TEXT_SCALE", v, 16)) {
            textScale = wcstof(v, nullptr);
            if (textScale > 4.0f) textScale /= 100.0f;
        }
    }
    g_textScale = std::clamp(textScale, 1.0f, 2.25f);
    AnimFloat::SetReducedMotion(!animations);
}

std::vector<Host*>& Registry() {
    static std::vector<Host*> hosts;
    return hosts;
}

// Small bubble shown for Widget::tooltip.
class TooltipBubble : public Widget {
public:
    explicit TooltipBubble(std::wstring text) : text_(std::move(text)) {}
    Size MeasureContent(float availW, float) override {
        auto m = gfx::Text::Get().Measure(text_, TextStyle::Small, std::min(availW, 320.0f) - 20, gfx::kTextWrap);
        return {m.width + 20, m.height + 12};
    }
    void Paint(Painter& p) override {
        p.Shadow(rect, 4, 10, 4, 0.35f);
        p.Fill(rect, P().bgPanel, 4);
        p.Stroke(rect, P().line, 4);
        p.Text(text_, rect.Inset(Insets::Sym(10, 6)), TextStyle::Small, P().textPrimary, HAlign::Leading,
               VAlign::Center, gfx::kTextWrap);
    }

private:
    std::wstring text_;
};

// A link dragged from a browser (the address bar, a link on a page): http(s) only.
std::wstring UrlFrom(IDataObject* data) {
    for (const UINT cf : {RegisterClipboardFormatW(CFSTR_INETURLW), static_cast<UINT>(CF_UNICODETEXT)}) {
        FORMATETC fmt{static_cast<CLIPFORMAT>(cf), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM medium{};
        if (FAILED(data->GetData(&fmt, &medium))) continue;
        std::wstring text;
        if (auto* p = static_cast<const wchar_t*>(GlobalLock(medium.hGlobal))) {
            text.assign(p, wcsnlen(p, GlobalSize(medium.hGlobal) / sizeof(wchar_t)));
            GlobalUnlock(medium.hGlobal);
        }
        ReleaseStgMedium(&medium);
        text.erase(0, text.find_first_not_of(L" \t\r\n"));
        text.resize(std::min(text.size(), text.find_first_of(L" \t\r\n")));
        if (_wcsnicmp(text.c_str(), L"http://", 7) == 0 || _wcsnicmp(text.c_str(), L"https://", 8) == 0) return text;
    }
    return {};
}

std::vector<std::wstring> FilesFrom(IDataObject* data) {
    std::vector<std::wstring> files;
    FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium{};
    if (FAILED(data->GetData(&fmt, &medium))) {
        if (std::wstring url = UrlFrom(data); !url.empty()) files.push_back(std::move(url));
        return files;
    }
    if (auto drop = static_cast<HDROP>(GlobalLock(medium.hGlobal))) {
        const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; ++i) {
            const UINT len = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring path(len, L'\0');
            DragQueryFileW(drop, i, path.data(), len + 1);
            files.push_back(std::move(path));
        }
        GlobalUnlock(medium.hGlobal);
    }
    ReleaseStgMedium(&medium);
    return files;
}

void ForEachInTree(Widget* w, const std::function<void(Widget*)>& fn) {
    fn(w);
    for (auto& c : w->Children()) ForEachInTree(c.get(), fn);
}

}  // namespace

namespace {
unsigned g_automationMods = 0;
float g_scaleOverride = 1.0f;

constexpr wchar_t kFittedProp[] = L"MoonbowFitted";
// Set when the window is revealed: tools/dev/frames.ps1 reads it from outside.
constexpr wchar_t kRevealedProp[] = L"MoonbowRevealed";

// Keeps a window's normal rect inside its monitor's work area (minus `margin` px), centred when
// it had to shrink or stood off the screen; never below the minimum size. A first run at 200 %
// on a 1440p screen asks for 2560x1560 px, a saved rect may come from a larger screen.
void FitToWorkArea(HWND hwnd, int minW, int minH, int margin, SIZE band) {
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(hwnd, &wp)) return;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromRect(&wp.rcNormalPosition, MONITOR_DEFAULTTONEAREST), &mi)) return;
    // rcNormalPosition is in workspace coordinates unless the window is a tool window.
    const bool tool = (GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0;
    const LONG dx = tool ? 0 : mi.rcWork.left - mi.rcMonitor.left, dy = tool ? 0 : mi.rcWork.top - mi.rcMonitor.top;
    RECT r = wp.rcNormalPosition;
    OffsetRect(&r, dx, dy);
    // The invisible resize band may stand off the work area, as on any window snapped to its edge.
    const RECT work{mi.rcWork.left - band.cx, mi.rcWork.top, mi.rcWork.right + band.cx, mi.rcWork.bottom + band.cy};
    const int workW = work.right - work.left, workH = work.bottom - work.top;
    const int w = std::max(minW, std::min<int>(r.right - r.left, workW - margin));
    const int h = std::max(minH, std::min<int>(r.bottom - r.top, workH - margin));
    const bool shrunk = w != r.right - r.left || h != r.bottom - r.top;
    const bool off = r.left < work.left || r.top < work.top || r.left + w > work.right || r.top + h > work.bottom;
    if (!shrunk && !off) return;
    RECT fit{work.left + (workW - w) / 2, work.top + (workH - h) / 2, 0, 0};
    fit.right = fit.left + w;
    fit.bottom = fit.top + h;
    if (!IsZoomed(hwnd) && !IsIconic(hwnd)) {
        SetWindowPos(hwnd, nullptr, fit.left, fit.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        return;
    }
    OffsetRect(&fit, -dx, -dy);
    wp.rcNormalPosition = fit;
    wp.flags = 0;
    SetWindowPlacement(hwnd, &wp);
}
}  // namespace

void Host::SetAutomation(bool on) {
    g_automation = on;
}

std::function<void()> Host::onHighContrastChanged;

bool Host::HighContrast() {
    if (!g_systemRead) ReadSystemSettings();
    return g_highContrast;
}

float Host::TextScale() {
    if (!g_systemRead) ReadSystemSettings();
    return g_textScale;
}

void Host::SetScaleOverride(float factor) {
    g_scaleOverride = std::clamp(factor, 0.5f, 4.0f);
}

float Host::ScaleOverride() {
    return g_scaleOverride;
}

bool Host::Automation() {
    return g_automation;
}

HRESULT Host::CoCreateDialog(REFCLSID clsid, LPUNKNOWN outer, DWORD context, REFIID iid, LPVOID* out) {
    if (g_automation) {
        if (out) *out = nullptr;
        return E_ACCESSDENIED;
    }
    return CoCreateInstance(clsid, outer, context, iid, out);
}

HINSTANCE Host::ShellOpen(HWND hwnd, LPCWSTR verb, LPCWSTR file, LPCWSTR params, LPCWSTR dir, INT show) {
    if (g_automation) return nullptr;
    return ShellExecuteW(hwnd, verb, file, params, dir, show);
}

void Host::Activate(HWND hwnd) {
    if (g_automation || !hwnd) return;
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
}

// OLE drop target: shows the overlay while files or a link hover and hands them over on drop.
// The shell's drag image (IDropTargetHelper) stays under the cursor over the window.
class DropTarget : public IDropTarget {
public:
    explicit DropTarget(Host* host) : host_(host) {
        if (FAILED(CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&helper_))))
            helper_ = nullptr;
    }
    ~DropTarget() {
        if (helper_) helper_->Release();
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (riid == IID_IUnknown || riid == IID_IDropTarget) {
            *out = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG r = --refs_;
        if (!r) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL pt, DWORD* effect) override {
        FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        accepts_ = host_->onDropFiles && (data->QueryGetData(&fmt) == S_OK || !UrlFrom(data).empty());
        *effect = Effect(*effect);
        if (accepts_) host_->SetDragOver(true);
        POINT p{pt.x, pt.y};
        if (helper_) helper_->DragEnter(host_->Hwnd(), data, &p, *effect);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL pt, DWORD* effect) override {
        *effect = Effect(*effect);
        POINT p{pt.x, pt.y};
        if (helper_) helper_->DragOver(&p, *effect);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        host_->SetDragOver(false);
        if (helper_) helper_->DragLeave();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL pt, DWORD* effect) override {
        host_->SetDragOver(false);
        const DWORD allowed = *effect;
        *effect = DROPEFFECT_NONE;
        POINT p{pt.x, pt.y};
        if (helper_) helper_->Drop(data, &p, accepts_ ? Effect(allowed) : DROPEFFECT_NONE);
        if (!accepts_) return S_OK;
        auto files = FilesFrom(data);
        if (!files.empty() && host_->onDropFiles) {
            *effect = Effect(allowed);
            Host::Activate(host_->Hwnd());
            // Run after the drag source returns (opening files may show dialogs).
            Host* host = host_;
            host->Post([host, files = std::move(files)]() mutable {
                // A copy: a dialog the drop closes puts the window's own handler back while this runs.
                if (const auto fn = host->onDropFiles) fn(std::move(files));
            });
        }
        return S_OK;
    }

private:
    // Copy where the source allows it (Explorer); a browser's link may offer only Link.
    DWORD Effect(DWORD allowed) const {
        if (!accepts_) return DROPEFFECT_NONE;
        return (allowed & DROPEFFECT_COPY) ? DROPEFFECT_COPY : (allowed & DROPEFFECT_LINK) ? DROPEFFECT_LINK : DROPEFFECT_NONE;
    }
    Host* host_;
    IDropTargetHelper* helper_ = nullptr;
    ULONG refs_ = 1;
    bool accepts_ = false;
};

void Host::SetDragOver(bool over) {
    if (over == dragOver_) return;
    dragOver_ = over;
    dragAnim_.To(over ? 1.0f : 0.0f, 140);
    RequestRender();
}

void Host::PaintDropOverlay(Painter& p) {
    const float k = dragAnim_.Get();
    if (k <= 0.01f) return;
    const Size c = ClientSize();
    const Rect all{0, 0, c.w, c.h};
    p.PushOpacity(k);
    p.Fill(all, P().scrim);
    const Rect frame = all.Inset(16);
    gfx::ComPtr<ID2D1StrokeStyle> dash;
    const float dashes[] = {4, 3};
    gfx::Gpu::Get().D2DFactory()->CreateStrokeStyle(
        D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                    D2D1_LINE_JOIN_ROUND, 10, D2D1_DASH_STYLE_CUSTOM, 0),
        dashes, 2, &dash);
    gfx::ComPtr<ID2D1SolidColorBrush> brush;
    Color line = P().accentMid;
    line.a *= k;
    p.Ctx()->CreateSolidColorBrush(line.D2D(), &brush);
    p.Ctx()->DrawRoundedRectangle(D2D1::RoundedRect(frame.Inset(1).D2D(), 12, 12), brush.Get(), 2, dash.Get());
    const Rect icon = all.Center(48, 48).Offset(0, -24);
    p.Icon("add", icon, P().textPrimary);
    p.Text(dropHint.empty() ? L"Drop to open" : dropHint, {0, icon.Bottom() + 12, c.w, 28}, TextStyle::Heading,
           P().textPrimary, HAlign::Center);
    p.PopOpacity();
}

const std::vector<Host*>& Host::All() {
    return Registry();
}

Host::Host() {
    Registry().push_back(this);
}

Host::~Host() {
    auto& r = Registry();
    r.erase(std::remove(r.begin(), r.end(), this), r.end());
    for (auto& t : timers_)
        if (hwnd_) ::KillTimer(hwnd_, t.first);
    // Popups and root reference this host while they unwind.
    while (!popups_.empty()) popups_.pop_back();
    root_.reset();
    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
    }
}

void Host::ForgetWidget(Widget* w) {
    for (Host* h : Registry()) h->Forget(w);
    a11y::Forget(w);
}

void Host::ForgetSubtree(Widget* w) {
    ForEachInTree(w, [](Widget* x) { ForgetWidget(x); });
}

void Host::Forget(Widget* w) {
    if (hot_ == w) hot_ = nullptr;
    if (pressed_ == w) pressed_ = nullptr;
    if (capture_ == w) capture_ = nullptr;
    if (released_ == w) released_ = nullptr;
    if (focus_ == w) focus_ = nullptr;
    if (tooltipFor_ == w) tooltipFor_ = nullptr;
    if (tooltipWidget_ == w) tooltipWidget_ = nullptr;
    if (wheeled_ == w) wheeled_ = nullptr;
    for (Popup& p : popups_)
        if (p.previousFocus == w) p.previousFocus = nullptr;
}

bool Host::Create(const HostOptions& options) {
    options_ = options;
    if (!g_systemRead) ReadSystemSettings();
    HINSTANCE inst = GetModuleHandleW(nullptr);
    static bool registered = [inst] {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = &Host::StaticWndProc;
        wc.hInstance = inst;
        wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
        wc.hIconSm = wc.hIcon;
        wc.hCursor = nullptr;
        wc.lpszClassName = kHostClass;
        return RegisterClassExW(&wc) != 0;
    }();
    if (!registered) return false;

    dpi_ = GetDpiForSystem();
    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    if (!options.resizable) style &= ~WS_MAXIMIZEBOX;
    DWORD exStyle = options.owner || !options.showInTaskbar ? 0 : WS_EX_APPWINDOW;
    if (options.toolWindow) exStyle = WS_EX_TOOLWINDOW;
    if (g_automation) exStyle = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;

    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    if (options.owner) {
        MONITORINFO mi{sizeof(mi)};
        if (GetMonitorInfoW(MonitorFromWindow(options.owner, MONITOR_DEFAULTTONEAREST), &mi)) work = mi.rcWork;
    }
    // Never larger than the work area (minus a margin), as the Settings window already did by hand.
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT, w = 0, h = 0;
    auto place = [&] {
        fit_ = 1;
        if (!options.resizable)  // 1920x1080 at 150 % leaves 680 DIP of the 760 that the first run takes
            fit_ = std::min({1.0f, static_cast<float>(work.right - work.left) / ((options.width + 24) * Scale()),
                             static_cast<float>(work.bottom - work.top) / ((options.height + 24) * Scale())});
        const int margin = static_cast<int>(std::lround(24 * Scale()));
        w = std::max(static_cast<int>(std::lround(options.minWidth * Scale())),
                     std::min(static_cast<int>(std::lround(options.width * Scale())),
                              static_cast<int>(work.right - work.left) - margin));
        h = std::max(static_cast<int>(std::lround(options.minHeight * Scale())),
                     std::min(static_cast<int>(std::lround(options.height * Scale())),
                              static_cast<int>(work.bottom - work.top) - margin));
        const SIZE band = FrameBand();  // the size asked for is the client area's
        w += 2 * band.cx;
        h += band.cy;
        if (!options.center) return;
        RECT ref = work;
        if (options.owner) GetWindowRect(options.owner, &ref);
        x = ref.left + (ref.right - ref.left - w) / 2;
        y = ref.top + (ref.bottom - ref.top - h) / 2;
        x = std::clamp(x, static_cast<int>(work.left), std::max<int>(work.left, work.right - w));
        y = std::clamp(y, static_cast<int>(work.top), std::max<int>(work.top, work.bottom - h));
    };
    place();

    hwnd_ = CreateWindowExW(exStyle, kHostClass, options.title.c_str(), style, x, y, w, h, options.owner, nullptr,
                            inst, this);
    if (!hwnd_) return false;
    // Cloaked until its first GPU frame (Reveal), a frame or two after the show: DWM would show
    // it blank or with the GDI skeleton first. --automation windows stay cloaked for good.
    const BOOL cloak = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_CLOAK, &cloak, sizeof(cloak));
    // A window opens at its monitor's DPI without a WM_DPICHANGED (Settings over a main window on
    // a monitor scaled unlike the primary one): its size is worked out again at that DPI. With
    // --scale it may be bigger than the monitor; CreateWindowEx clamped it to the default max
    // track size (WM_GETMINMAXINFO comes before this host is attached).
    const UINT actual = GetDpiForWindow(hwnd_);
    if (actual != dpi_ || g_scaleOverride != 1.0f) {
        dpi_ = actual;
        place();
        SetWindowPos(hwnd_, nullptr, x, y, w, h, SWP_NOZORDER | (options.center ? 0u : SWP_NOMOVE));
    }
    ApplyDwmAttributes();
    // No SWP_FRAMECHANGED here: WM_NCCALCSIZE already ran during CreateWindowExW with
    // options_ set, and the extra frame change costs ~10 ms before the first paint.
    if (gfx::Gpu::Get().Ready()) surface_.Attach(hwnd_, RenderDpi());
    return true;
}

void Host::ApplyDwmAttributes() {
    BOOL dark = Theme::Get().Mode() == ThemeMode::Dark;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    // Fullscreen keeps the window's frame style (SetFullscreen): no corners, border or shadow then
    // (the shadow would fall on a neighbouring monitor).
    DWM_WINDOW_CORNER_PREFERENCE corners = options_.roundCorners && !fullscreen_ ? DWMWCP_ROUND : DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    COLORREF border = P().line.Rgb();
    border = fullscreen_ ? DWMWA_COLOR_NONE : RGB((border >> 16) & 0xFF, (border >> 8) & 0xFF, border & 0xFF);
    DwmSetWindowAttribute(hwnd_, DWMWA_BORDER_COLOR, &border, sizeof(border));
    if (options_.customFrame) {
        MARGINS margins{0, 0, fullscreen_ ? 0 : 1, 0};  // the 1 DIP of frame is what casts the shadow
        DwmExtendFrameIntoClientArea(hwnd_, &margins);
    }
}

void Host::OnThemeChanged() {
    ApplyDwmAttributes();
    InvalidateRect(hwnd_, nullptr, FALSE);
    RequestLayout();
}

void Host::OnDeviceReady() {
    if (!hwnd_) return;
    surface_.Attach(hwnd_, RenderDpi());
    // Let pending work (notably mpv ready) run before the first WM_PAINT. Keep
    // synchronous draws for secondary windows and device recovery.
    RequestLayout();
    if (!options_.mainWindow || gpuPainted_) Render();
}

void Host::Show(int cmd) {
    if (g_automation) {
        ShowWindow(hwnd_, cmd == SW_SHOWMAXIMIZED ? SW_MAXIMIZE : SW_SHOWNOACTIVATE);
        SetWindowPos(hwnd_, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else {
        ShowWindow(hwnd_, cmd);
    }
    UpdateWindow(hwnd_);
}

void Host::Reveal() {
    if (revealed_ || !hwnd_) return;
    revealed_ = true;
    if (!g_automation) {
        // Uncloaked only once DWM has the presented frame, so it is the first thing composed.
        if (gpuPainted_) DwmFlush();
        const BOOL cloak = FALSE;
        DwmSetWindowAttribute(hwnd_, DWMWA_CLOAK, &cloak, sizeof(cloak));
    }
    SetPropW(hwnd_, kRevealedProp, reinterpret_cast<HANDLE>(1));
    if (options_.mainWindow) Trace(gpuPainted_ ? "revealed" : "revealed (no frame yet)");
    // A Post from Create runs before WM_PAINT and ahead of the launch file. Register
    // only once the window is visible, outside the paint (OLE can pump messages).
    Post([this] {
        if (!hwnd_ || dropTarget_) return;
        dropTarget_ = new DropTarget(this);
        if (FAILED(RegisterDragDrop(hwnd_, dropTarget_))) DragAcceptFiles(hwnd_, TRUE);
    });
}

void Host::ShowContent() {
    if (contentShown_) return;
    contentShown_ = true;
    if (contentTimer_) CancelTimer(contentTimer_);
    contentTimer_ = 0;
    // One calm appearance from the background instead of the UI popping in (instant with
    // reduced motion: To jumps).
    contentAppear_.To(1.0f, 140, Ease::Out);
    RequestRender();
    if (options_.mainWindow) Trace(contentDue_ ? "content shown (cap reached)" : "content shown");
}

void Host::ChangeSizeAhead(SIZE clientPx, const std::function<void()>& change) {
    SwitchSizeAhead(clientPx);
    // No minimize/maximize animation either: it would scale the old picture to the new size.
    BOOL off = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof(off));
    change();
    off = FALSE;
    DwmSetWindowAttribute(hwnd_, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof(off));
    surface_.DropAhead();
}

SIZE Host::ClientSizeFor(const RECT& window) const {
    const SIZE band = FrameBand();
    return {window.right - window.left - 2 * band.cx, window.bottom - window.top - band.cy};
}

void Host::LeaveFullscreenInPlace() {
    if (!fullscreen_) return;
    fullscreen_ = false;
    ApplyDwmAttributes();
    MarkFullscreen(false);
}

// The frame for the size the window is about to get is drawn first (3-5 ms); the size change then
// starts right after a composition, so the new size and that frame (one commit in WM_SIZE) reach
// DWM in the same frame. Rendered in WM_SIZE instead, the frame missed the size's composition
// about one switch in two: 1-2 frames of the old picture cut to the new size.
void Host::SwitchSizeAhead(SIZE px) {
    if (gfx::Gpu::Get().Ready() && !IsIconic(hwnd_) && px.cx > 0 && px.cy > 0) {
        aheadPx_ = px;
        layoutDirty_ = true;
        Render();
        aheadPx_ = {0, 0};
        layoutDirty_ = true;
    }
    DwmFlush();
}

// The taskbar steps back for the fullscreen window even though it has a frame style.
void Host::MarkFullscreen(bool on) {
    if (g_automation) return;
    gfx::ComPtr<ITaskbarList2> taskbar;
    if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&taskbar))) &&
        SUCCEEDED(taskbar->HrInit()))
        taskbar->MarkFullscreenWindow(hwnd_, on);
}

void Host::Close() {
    PostMessageW(hwnd_, WM_CLOSE, 0, 0);
}

void Host::Destroy() {
    if (hwnd_) DestroyWindow(hwnd_);
}

void Host::SetRoot(std::unique_ptr<Widget> root) {
    if (root_) ForgetSubtree(root_.get());
    root_ = std::move(root);
    if (root_) root_->SetHost(this);
    RequestLayout();
}

SIZE Host::FrameBand() const {
    if (!options_.customFrame || !options_.resizable || fullscreen_) return {0, 0};
    const int pad = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi_);
    return {GetSystemMetricsForDpi(SM_CXFRAME, dpi_) + pad, GetSystemMetricsForDpi(SM_CYFRAME, dpi_) + pad};
}

Size Host::ClientSize() const {
    if (aheadPx_.cx > 0) return {aheadPx_.cx / Scale(), aheadPx_.cy / Scale()};  // SwitchSizeAhead
    RECT rc;
    GetClientRect(hwnd_, &rc);
    return {(rc.right - rc.left) / Scale(), (rc.bottom - rc.top) / Scale()};
}

bool Host::IsWindowMaximized() const {
    return IsZoomed(hwnd_) != FALSE;
}

void Host::ToggleMaximize() {
    ShowWindow(hwnd_, IsWindowMaximized() ? SW_RESTORE : SW_MAXIMIZE);
}

void Host::Minimize() {
    ShowWindow(hwnd_, SW_MINIMIZE);
}

void Host::SetTitle(const std::wstring& title) {
    SetWindowTextW(hwnd_, title.c_str());
}

void Host::SetFullscreen(bool on, bool primaryScreen) {
    if (on == fullscreen_) return;
    // The frame style stays: taking WS_OVERLAPPEDWINDOW off and putting it back made DWM rebuild
    // the window's frame, and leaving fullscreen showed the old picture, cut to the new size, for
    // 4-7 frames. WM_NCCALCSIZE makes it all client area; DWM attributes drop corners and border.
    if (on) {
        MONITORINFO mi{sizeof(mi)};
        if (!GetWindowPlacement(hwnd_, &placement_) || !GetWindowRect(hwnd_, &windowedRect_) ||
            !GetMonitorInfoW(primaryScreen ? MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY)
                                           : MonitorFromWindow(hwnd_, MONITOR_DEFAULTTOPRIMARY),
                             &mi))
            return;
        GetClientRect(hwnd_, &windowedClient_);
        fullscreen_ = true;
        fullscreenRect_ = mi.rcMonitor;
        SwitchSizeAhead({mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top});
        ApplyDwmAttributes();
        SetWindowPos(hwnd_, g_automation ? HWND_BOTTOM : HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_NOOWNERZORDER | SWP_FRAMECHANGED | (g_automation ? SWP_NOACTIVATE : 0u));
        surface_.DropAhead();
        MarkFullscreen(true);
    } else {
        fullscreen_ = false;
        // Back to the rect it had, in one move: a maximized window stays maximized (WS_MAXIMIZE was
        // kept), so neither a restore-then-maximize animation nor three resizes, each a frame late.
        if (MonitorFromRect(&windowedRect_, MONITOR_DEFAULTTONULL) == MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONULL)) {
            SwitchSizeAhead({windowedClient_.right, windowedClient_.bottom});
            ApplyDwmAttributes();
            SetWindowPos(hwnd_, nullptr, windowedRect_.left, windowedRect_.top, windowedRect_.right - windowedRect_.left,
                         windowedRect_.bottom - windowedRect_.top,
                         SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
            surface_.DropAhead();
        } else {
            ApplyDwmAttributes();
            // Moved to another monitor meanwhile: the placement, maximized again for that monitor.
            const bool maximized = placement_.showCmd == SW_SHOWMAXIMIZED;
            WINDOWPLACEMENT normal = placement_;
            if (maximized) normal.showCmd = g_automation ? SW_SHOWNOACTIVATE : SW_SHOWNORMAL;
            SetWindowPlacement(hwnd_, &normal);
            SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            if (maximized) ShowWindow(hwnd_, SW_MAXIMIZE);
        }
        MarkFullscreen(false);
    }
    RequestLayout();
}

// --- popups ---------------------------------------------------------------------

Widget* Host::ShowPopup(std::unique_ptr<Widget> content, const PopupOptions& options) {
    HideTooltip();
    Popup popup;
    popup.content = std::move(content);
    popup.content->SetHost(this);
    popup.options = options;
    popup.previousFocus = focus_;
    // Opened with a key (Shift+F10, a shortcut, Enter on a menu button): there at once.
    const bool animate = options.animate && !(g_inKey && !options.passthrough);
    popup.appear = std::make_unique<AnimFloat>(animate ? 0.0f : 1.0f, AnimFloat::Impact::Paint);
    if (animate) popup.appear->To(1.0f, 140, Ease::Out);
    Widget* raw = popup.content.get();
    popups_.push_back(std::move(popup));
    PlacePopup(popups_.back());
    if (options.focusContent && !options.passthrough) {
        std::vector<Widget*> focusables;
        CollectFocusable(raw, focusables);
        SetFocus(focusables.empty() ? nullptr : focusables.front(), false);
    }
    if (pressed_ && !options.passthrough && !raw->IsAncestorOf(pressed_)) {
        // The click that opened the popup must not "click" something under it on release. A
        // toast or tooltip that comes up meanwhile takes no input: the click still lands.
        pressed_ = nullptr;
    }
    UpdateHot(mouse_.x, mouse_.y);
    RequestRender();
    a11y::StructureChanged(this);
    return raw;
}

bool Host::IsPopupOpen(const Widget* content) const {
    for (const Popup& p : popups_)
        if (p.content.get() == content) return true;
    return false;
}

void Host::ClosePopup(Widget* content) {
    for (size_t i = 0; i < popups_.size(); ++i)
        if (popups_[i].content.get() == content) {
            ClosePopupAt(i);
            return;
        }
}

void Host::ClosePopupAt(size_t index) {
    if (index >= popups_.size()) return;
    // Close anything stacked above it first (submenus).
    if (popups_[index].options.ownsAbove)
        while (popups_.size() > index + 1) ClosePopupAt(popups_.size() - 1);
    Popup popup = std::move(popups_[index]);
    popups_.erase(popups_.begin() + static_cast<std::ptrdiff_t>(index));
    Widget* restore = popup.previousFocus;
    ForgetSubtree(popup.content.get());
    auto onDismiss = std::move(popup.options.onDismiss);
    popup.content.reset();
    if (restore) SetFocus(restore, focusVisible_);
    if (onDismiss) onDismiss();
    UpdateHot(mouse_.x, mouse_.y);
    RequestRender();
    a11y::StructureChanged(this);
}

void Host::CloseAllPopups() {
    while (!popups_.empty()) ClosePopupAt(popups_.size() - 1);
}

void Host::PlacePopup(Popup& popup) {
    const Size client = ClientSize();
    const PopupOptions& o = popup.options;
    const Rect& a = o.anchor;
    Size s = popup.content->Measure(client.w - 16, client.h - 16);
    s.w = std::min(s.w, client.w - 16);
    s.h = std::min(s.h, client.h - 16);
    float x = a.x, y = a.y;
    popup.above = false;
    switch (o.place) {
        case Place::Below:
        case Place::BelowRight:
            x = o.place == Place::Below ? a.x : a.Right() - s.w;
            y = a.Bottom() + o.offset;
            if (y + s.h > client.h - 8 && a.y - o.offset - s.h >= 8) {
                y = a.y - o.offset - s.h;
                popup.above = true;
            }
            break;
        case Place::Above:
        case Place::AboveRight:
            x = o.place == Place::Above ? a.x : a.Right() - s.w;
            y = a.y - o.offset - s.h;
            popup.above = true;
            if (y < 8 && a.Bottom() + o.offset + s.h <= client.h - 8) {
                y = a.Bottom() + o.offset;
                popup.above = false;
            }
            break;
        case Place::Right:
            x = a.Right() + o.offset;
            y = a.y;
            if (x + s.w > client.w - 8) x = a.x - o.offset - s.w;
            break;
        case Place::Left:
            x = a.x - o.offset - s.w;
            y = a.y;
            if (x < 8) x = a.Right() + o.offset;
            break;
        case Place::Center:
            x = (client.w - s.w) / 2;
            y = (client.h - s.h) / 2;
            break;
        case Place::At:
            if (o.at) {
                const Point at = o.at(s);
                x = at.x;
                y = at.y;
            }
            break;
    }
    x = std::clamp(x, 8.0f, std::max(8.0f, client.w - 8 - s.w));
    y = std::clamp(y, 8.0f, std::max(8.0f, client.h - 8 - s.h));
    popup.content->Arrange({std::round(x), std::round(y), s.w, s.h});
}

// --- focus / capture -------------------------------------------------------------------

void Host::SetFocus(Widget* w, bool fromKeyboard) {
    focusVisible_ = fromKeyboard;
    if (w == focus_) {
        RequestRender();
        return;
    }
    Widget* old = focus_;
    focus_ = w;
    if (old) old->OnFocusChanged(false);
    if (focus_) focus_->OnFocusChanged(true);
    if (fromKeyboard && w) {
        // Tab onto a control below the fold scrolls to it, or the ring is nowhere on screen. A
        // list taller than the view that is partly on screen keeps its place (it scrolls its rows).
        for (Widget* a = w->Parent(); a; a = a->Parent())
            if (auto* sv = dynamic_cast<ScrollView*>(a)) {
                if (w->rect.h <= sv->rect.h || !w->rect.Intersects(sv->rect)) sv->ScrollIntoView(w->rect);
                break;
            }
        // Icon buttons name themselves only in a tooltip: the keyboard gets it too. Not lists and
        // grids, whose tooltip belongs to the item under the pointer.
        if (!w->tooltip.empty() && w->rect.w < 80) {
            HideTooltip();
            ArmTooltip(w, true, false);
        }
    }
    RequestRender();
    a11y::FocusChanged(this);
}

void Host::SetCapture(Widget* w) {
    capture_ = w;
    ::SetCapture(hwnd_);
}

void Host::ReleaseCapture() {
    capture_ = nullptr;
    if (GetCapture() == hwnd_) ::ReleaseCapture();
}

void Host::SetCursorHidden(bool hidden) {
    if (hidden == cursorHidden_) return;
    cursorHidden_ = hidden;
    if (mouseInside_) SetCursor(hidden ? nullptr : LoadCursorW(nullptr, IDC_ARROW));
}

// --- scheduling -----------------------------------------------------------------------

// Frames are drawn from WM_PAINT, which Windows delivers only when no input or posted
// messages are waiting: clicks, keys and wheel ticks are handled before the next frame even
// while an animation runs (a posted render message would be served ahead of input).
void Host::RequestRender() {
    if (renderPending_ || !hwnd_) return;
    renderPending_ = true;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Host::RequestLayout() {
    layoutDirty_ = true;
    RequestRender();
}

void Host::Post(std::function<void()> fn) {
    posted_.push_back(std::move(fn));
    // WM_APP_POST takes the entire batch before invoking it, including on re-entry.
    if (posted_.size() == 1) PostMessageW(hwnd_, WM_APP_POST, 0, 0);
}

UINT_PTR Host::StartTimer(UINT ms, std::function<void()> fn, bool repeat) {
    const UINT_PTR id = nextTimer_++;
    timers_[id] = {std::move(fn), repeat};
    ::SetTimer(hwnd_, id, ms, nullptr);
    return id;
}

UINT_PTR Host::StartWorkTimer(UINT ms, std::function<void()> fn) {
    const UINT_PTR id = StartTimer(ms, std::move(fn));
    workIds_.push_back(id);
    return id;
}

void Host::CancelTimer(UINT_PTR id) {
    if (!id) return;
    ::KillTimer(hwnd_, id);
    timers_.erase(id);
    workIds_.erase(std::remove(workIds_.begin(), workIds_.end(), id), workIds_.end());
}

void Host::DoLayout() {
    layoutDirty_ = false;
    const Size client = ClientSize();
    if (root_) root_->Arrange({0, 0, client.w, client.h});
    for (Popup& p : popups_) PlacePopup(p);
    OnLayoutDone();
}

namespace {

// MOONBOW_TRACE frame statistics: once a second, frame count and the worst layout,
// paint and present times (ms) go to the trace file.
struct FrameStats {
    int frames = 0;
    double layout = 0, paint = 0, present = 0, maxLayout = 0, maxPaint = 0, maxPresent = 0, since = 0;
    void Add(double l, double p, double pr) {
        static const bool enabled = GetEnvironmentVariableW(L"MOONBOW_TRACE", nullptr, 0) > 0;
        if (!enabled) return;
        ++frames;
        layout += l, paint += p, present += pr;
        maxLayout = std::max(maxLayout, l), maxPaint = std::max(maxPaint, p), maxPresent = std::max(maxPresent, pr);
        const double now = AnimFloat::Now();
        if (since == 0) since = now;
        if (now - since < 1000) return;
        char line[200];
        snprintf(line, sizeof line, "frames %d  layout avg %.2f max %.2f  paint avg %.2f max %.2f  present avg %.2f max %.2f",
                 frames, layout / frames, maxLayout, paint / frames, maxPaint, present / frames, maxPresent);
        Trace(line);
        *this = {};
    }
};
FrameStats g_frameStats;

// A device lost and recreated (in Surface::Begin or End) leaves every window's surface on the old
// one: all of them redraw, not only the one that met the loss.
void RedrawAllIfDeviceChanged(uint32_t generation) {
    if (gfx::Gpu::Get().Generation() == generation) return;
    for (Host* h : Host::All()) h->RequestLayout();
}

}  // namespace

void Host::ScheduleGpuRecovery() {
    if (gpuRetryTimer_ || !hwnd_) return;
    gpuRetryTimer_ = StartTimer(gpuRetryMs_, [this] {
        gpuRetryTimer_ = 0;
        if (gfx::Gpu::Get().RecreateDevice()) {
            gpuRetryMs_ = 300;
            for (Host* h : All()) h->OnDeviceReady();
        } else {
            gpuRetryMs_ = std::min<UINT>(gpuRetryMs_ * 2, 2000);
            ScheduleGpuRecovery();
        }
    });
}

void Host::Render() {
    renderPending_ = false;
    if (!hwnd_ || IsIconic(hwnd_)) return;
    // Nothing to draw with until the device is up (the GDI skeleton covers the window): the first
    // layout then runs with the first frame, not inside ShowWindow, where it waited for the fonts.
    if (!gfx::Gpu::Get().Ready()) {
        if (gpuPainted_) ScheduleGpuRecovery();
        return;
    }
    const double t0 = AnimFloat::Now();
    const uint64_t steps = AnimFloat::TickAll(t0);
    const bool animating = AnimFloat::AnyActive();
    if (layoutDirty_ || steps != laidOutSteps_) DoLayout();
    laidOutSteps_ = steps;
    if (wheeled_) {
        // Rows scrolled by the wheel move under a pointer that stays put: hover and the tooltip
        // follow the row now under it (no WM_MOUSEMOVE comes), until the smooth scroll ends.
        Widget* scroller = wheeled_;
        if (!animating) wheeled_ = nullptr;
        if (mouseInside_ && !capture_) {
            UpdateHot(mouse_.x, mouse_.y);
            if (hot_ && hot_ != scroller && scroller->IsAncestorOf(hot_))
                hot_->OnMouseMove({mouse_.x, mouse_.y, MouseButton::Left, CurrentMods()});
        }
    }
    const double t1 = AnimFloat::Now();

    const uint32_t generation = gfx::Gpu::Get().Generation();
    ID2D1DeviceContext5* ctx = aheadPx_.cx > 0 ? surface_.BeginAhead(aheadPx_.cx, aheadPx_.cy) : surface_.Begin();
    if (!ctx) {
        RedrawAllIfDeviceChanged(generation);
        return;
    }
    // UI Automation names custom widgets by the texts they paint: recorded while a client listens.
    std::vector<TextRecord> a11yTexts;
    std::vector<TextRecord>* texts = textSink_ ? textSink_ : a11y::Recording() ? &a11yTexts : nullptr;
    {
        Painter p(ctx);
        if (texts) p.RecordText(texts);
        if (!contentShown_ && ShowInFirstFrame()) contentAppear_.Set(1.0f);
        PaintBackground(p);
        // Drawn unseen until ContentShown: its layout runs and its images are asked for. A layer,
        // not the painter's opacity: the whole frame fades as one, overlapping parts don't show through.
        const float appear = contentAppear_.Get();
        const Size client = ClientSize();
        // What lies around FadeRect (the main window's title bar and sidebar) is there from the
        // first frame, its buttons working (OnMouseButton): only the rest fades in.
        const Rect fade = appear < 1 ? FadeRect() : Rect{0, 0, client.w, client.h};
        if (appear < 1 && root_) {
            const Rect around[] = {{0, 0, client.w, fade.y},
                                   {0, fade.Bottom(), client.w, client.h - fade.Bottom()},
                                   {0, fade.y, fade.x, fade.h},
                                   {fade.Right(), fade.y, client.w - fade.Right(), fade.h}};
            for (const Rect& r : around)
                if (r.w > 0 && r.h > 0) {
                    p.PushClip(r);
                    root_->PaintTree(p);
                    p.PopClip();
                }
        }
        if (appear < 1)
            ctx->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                                  D2D1::IdentityMatrix(), appear),
                           nullptr);
        if (root_) {
            if (appear < 1) p.PushClip(fade);
            root_->PaintTree(p);
            if (appear < 1) p.PopClip();
        }
        for (Popup& popup : popups_) {
            const float k = popup.appear ? popup.appear->Get() : 1.0f;
            if (popup.options.scrim) p.Fill({0, 0, client.w, client.h}, P().scrim.Fade(k));
            p.PushOpacity(k);
            const float slide = (1 - k) * (popup.options.scrim ? 8.0f : 4.0f) * (popup.above ? 1.0f : -1.0f);
            if (slide != 0) ctx->SetTransform(D2D1::Matrix3x2F::Translation(0, slide));
            popup.content->PaintTree(p);
            if (slide != 0) ctx->SetTransform(D2D1::Matrix3x2F::Identity());
            p.PopOpacity();
        }
        PaintDropOverlay(p);
        if (appear < 1) ctx->PopLayer();
    }
    OnFramePainted();
    if (texts) a11y::TextsPainted(this, *texts);
    const double t2 = AnimFloat::Now();
    if (surface_.End(sizing_)) {
        if (!gpuPainted_) Trace("first frame");
        gpuPainted_ = true;
        gpuRetryMs_ = 300;
        if (gpuRetryTimer_) {
            CancelTimer(gpuRetryTimer_);
            gpuRetryTimer_ = 0;
        }
        // Posted startup work (the fit into the work area) runs first: no resize after the reveal.
        if (!revealed_ && posted_.empty() && IsWindowVisible(hwnd_)) Reveal();
        if (revealed_ && !contentShown_ && (contentDue_ || ContentReady())) ShowContent();
    } else if (!gfx::Gpu::Get().Ready()) {
        ScheduleGpuRecovery();
    } else {
        RequestLayout();
    }
    if (surface_.Switching()) RequestRender();  // the new device's frame replaces the old one next frame
    RedrawAllIfDeviceChanged(generation);
    g_frameStats.Add(t1 - t0, t2 - t1, AnimFloat::Now() - t2);
    gfx::Text::Get().EndFrame();
    // Tooltips set or cleared while painting or laying out (grid items, a collapsed rail), and a
    // bubble left behind by a widget that was destroyed.
    if (hot_ || tooltipFor_ || tooltipWidget_) UpdateTooltip();
    if (AnimFloat::AnyActive()) RequestRender();
}

// --- hit testing ----------------------------------------------------------------------

Widget* Host::HitTestAll(float x, float y, bool* blockedByModal) const {
    if (blockedByModal) *blockedByModal = false;
    for (auto it = popups_.rbegin(); it != popups_.rend(); ++it) {
        if (it->options.passthrough) continue;
        if (Widget* hit = it->content->HitTest(x, y)) return hit;
        if (it->options.modal) {
            if (blockedByModal) *blockedByModal = true;
            return nullptr;
        }
    }
    return root_ ? root_->HitTest(x, y) : nullptr;
}

Widget* Host::InteractiveAt(float x, float y) const {
    Widget* w = HitTestAll(x, y);
    while (w && !w->interactive) w = w->Parent();
    return w && w->IsEnabled() ? w : nullptr;
}

void Host::UpdateHot(float x, float y) {
    if (ncHover_) return;  // outside the client area; WM_NCMOUSEMOVE keeps hot_
    Widget* hot = mouseInside_ ? InteractiveAt(x, y) : nullptr;
    // Under an open menu nothing in the window hovers, as in Windows: no highlight, no tooltip and
    // no seek preview beside the menu. A panel (clickThrough) leaves the bar's buttons alive.
    if (hot && !capture_) {
        bool menuOpen = false, inPopup = false;
        for (const Popup& p : popups_) {
            if (p.options.passthrough) continue;
            if (p.content.get() == hot || p.content->IsAncestorOf(hot)) inPopup = true;
            if (p.options.dismissOnOutside && !p.options.clickThrough) menuOpen = true;
        }
        if (menuOpen && !inPopup) hot = nullptr;
    }
    if (capture_) hot = capture_->rect.Contains(x, y) ? capture_ : nullptr;
    if (hot == hot_) return;
    Widget* old = hot_;
    hot_ = hot;
    Widget* up = old ? old->Parent() : nullptr;
    if (old) old->OnMouseLeave();
    // A container keeps its hover while the pointer is on one of its children (the mini player's
    // overlay): it hears the leave once the pointer is off it altogether, not only off the child.
    for (Widget* a = up; a; a = a->Parent())
        if (a->interactive && !a->IsAncestorOf(hot_)) a->OnMouseLeave();
    if (hot_) hot_->OnMouseEnter();
    UpdateTooltip();
    RequestRender();
}

LRESULT Host::NcHitTest(LPARAM lp) {
    POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    ScreenToClient(hwnd_, &pt);
    RECT rc;
    GetClientRect(hwnd_, &rc);
    const float x = pt.x / Scale(), y = pt.y / Scale();
    if (options_.resizable && !fullscreen_ && !IsWindowMaximized()) {
        // Left, right and bottom: the frame outside the client area (WM_NCCALCSIZE), so the scroll
        // bar, the sidebar's edge and the control bar stay what they look like.
        const bool left = pt.x < 0, right = pt.x >= rc.right, bottom = pt.y >= rc.bottom;
        bool top = pt.y < 1;
        if (!top && pt.y < std::lround(kResizeTop * Scale())) {
            top = true;
            for (Widget* w = root_ ? root_->HitTest(x, y) : nullptr; w && top; w = w->Parent()) top = !w->interactive;
        }
        if (left || right || top || bottom) {
            const int c = static_cast<int>(std::lround(kResizeCorner * Scale()));
            const bool nearL = pt.x < c, nearR = pt.x >= rc.right - c, nearT = pt.y < c, nearB = pt.y >= rc.bottom - c;
            if ((top && nearL) || (left && nearT)) return HTTOPLEFT;
            if ((top && nearR) || (right && nearT)) return HTTOPRIGHT;
            if ((bottom && nearL) || (left && nearB)) return HTBOTTOMLEFT;
            if ((bottom && nearR) || (right && nearB)) return HTBOTTOMRIGHT;
            return left ? HTLEFT : right ? HTRIGHT : bottom ? HTBOTTOM : HTTOP;
        }
    }
    for (const Popup& p : popups_)
        if (p.options.modal || (!p.options.passthrough && p.content->rect.Contains(x, y))) return HTCLIENT;
    Widget* hit = root_ ? root_->HitTest(x, y) : nullptr;
    for (Widget* w = hit; w; w = w->Parent()) {
        if (w->ncRole == NcRole::Maximize) return HTMAXBUTTON;
        if (w->interactive) return HTCLIENT;
        if (w->ncRole == NcRole::Caption) return HTCAPTION;
    }
    return HTCLIENT;
}

Mods Host::CurrentMods() const {
    return {GetKeyState(VK_CONTROL) < 0 || (g_automationMods & 1), GetKeyState(VK_SHIFT) < 0 || (g_automationMods & 2),
            GetKeyState(VK_MENU) < 0 || (g_automationMods & 4)};
}

// --- mouse --------------------------------------------------------------------------

void Host::OnMouseButton(UINT msg, WPARAM wp, LPARAM lp) {
    const float x = GET_X_LPARAM(lp) / Scale(), y = GET_Y_LPARAM(lp) / Scale();
    MouseEvent e{x, y, MouseButton::Left, CurrentMods()};
    bool down = false, dbl = false;
    switch (msg) {
        case WM_LBUTTONDBLCLK: dbl = true; [[fallthrough]];
        case WM_LBUTTONDOWN: down = true; break;
        case WM_LBUTTONUP: break;
        case WM_RBUTTONDBLCLK:
        case WM_RBUTTONDOWN: down = true; e.button = MouseButton::Right; break;
        case WM_RBUTTONUP: e.button = MouseButton::Right; break;
        case WM_MBUTTONDBLCLK:
        case WM_MBUTTONDOWN: down = true; e.button = MouseButton::Middle; break;
        case WM_MBUTTONUP: e.button = MouseButton::Middle; break;
        case WM_XBUTTONDBLCLK:
        case WM_XBUTTONDOWN: down = true; [[fallthrough]];
        case WM_XBUTTONUP: e.button = GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? MouseButton::X1 : MouseButton::X2; break;
        default: return;
    }

    if (down) {
        // Before the first screen fades in the window shows only its background there: a press
        // must not reach the buttons laid out under it (at most 400-700 ms after start).
        if (!contentShown_ && FadeRect().Contains(x, y)) return;
        HideTooltip();
        // Clicking outside popups closes them (topmost first). Like a Windows menu, the click
        // that closes one is used up: it doesn't also pause the video or press the button under
        // it. A click inside a popup left open (the parent of a closed submenu) still acts there.
        static HWND swallowedFor = nullptr;  // the second click of a double click on a dismissal
        const bool afterDismiss = swallowedFor == hwnd_;
        swallowedFor = nullptr;
        if (dbl && afterDismiss) dbl = false;  // a fresh single click, not a double click
        bool dismissed = false, inside = false;
        while (!popups_.empty()) {
            Popup& top = popups_.back();
            if (top.options.passthrough) break;
            if (top.content->rect.Contains(x, y)) {
                inside = true;
                break;
            }
            if (!top.options.dismissOnOutside) break;
            // A right click passes too: it opens the menu of what it lands on (a song while the queue is open).
            const bool through =
                (e.button == MouseButton::Left || e.button == MouseButton::Right) && ClicksThrough(top, x, y);
            if (!through) dismissed = true;
            ClosePopupAt(popups_.size() - 1);
        }
        if (dismissed && !inside) {
            if (e.button == MouseButton::Left) swallowedFor = hwnd_;
            RequestRender();
            return;
        }
        bool blocked = false;
        Widget* hit = HitTestAll(x, y, &blocked);
        if (blocked) return;
        Widget* target = hit;
        while (target && !target->interactive) target = target->Parent();
        if (target && !target->IsEnabled()) target = nullptr;
        // The second click of a double click whose first click went to another widget is used up:
        // it was aimed at what that click replaced (a card's ▶ that started the video now under it).
        if (e.button == MouseButton::Left) {
            const bool stray = dbl && target != lastLeftDown_;
            lastLeftDown_ = target;
            if (stray) return;
        }

        Widget* focusTarget = hit;
        while (focusTarget && !focusTarget->focusable) focusTarget = focusTarget->Parent();
        if (focusTarget != focus_) SetFocus(focusTarget && focusTarget->IsEnabled() ? focusTarget : nullptr, false);
        else focusVisible_ = false;

        if (e.button == MouseButton::Left) {
            pressed_ = target;
            capture_ = target;
            ::SetCapture(hwnd_);
            if (target) {
                if (dbl) {
                    // Like Widget::OnClick: a copy, for a callback may destroy its widget (so below).
                    if (!target->OnDoubleClick(e))
                        if (const auto fn = target->onDoubleClick) fn();
                } else {
                    target->OnMouseDown(e);
                }
            }
        } else if (e.button == MouseButton::Right) {
            for (Widget* w = hit; w; w = w->Parent()) {
                if (w->onContextMenu && w->IsEnabled()) {
                    const auto menu = w->onContextMenu;
                    menu(e);
                    break;
                }
                if (w->interactive && w->IsEnabled() && w->OnMouseDown(e)) break;
            }
        } else {
            bool used = false;
            for (Widget* w = target; w && !used; w = w->Parent()) used = w->interactive && w->OnMouseDown(e);
            // The mouse's Back and Forward buttons, where nothing under the pointer uses them (the
            // video: previous / next file), are the keys of the same name: library history.
            if (!used && (e.button == MouseButton::X1 || e.button == MouseButton::X2))
                OnKey(e.button == MouseButton::X1 ? VK_BROWSER_BACK : VK_BROWSER_FORWARD, true, false);
        }
    } else if (e.button == MouseButton::Left) {
        Widget* t = capture_ ? capture_ : pressed_;
        Widget* wasPressed = pressed_;
        capture_ = nullptr;
        if (GetCapture() == hwnd_) ::ReleaseCapture();
        released_ = t;
        if (t) {
            t->OnMouseUp(e);
            if (t == wasPressed && InteractiveAt(x, y) == t) t->OnClick();
        }
        pressed_ = nullptr;
        AfterPress(x, y);
    } else {
        Widget* t = InteractiveAt(x, y);
        for (Widget* w = t; w; w = w->Parent())
            if (w->interactive && w->OnMouseUp(e)) break;
    }
    RequestRender();
}

// A press that ends without a release: another window took the capture (Alt+Tab, a dialog), the
// window was deactivated, or Esc. The widget undoes its drag (MouseEvent::cancelled).
void Host::CancelPress() {
    Widget* t = capture_;
    capture_ = nullptr;
    if (GetCapture() == hwnd_) ::ReleaseCapture();
    released_ = t;
    if (t) t->OnMouseUp({mouse_.x, mouse_.y, MouseButton::Left, CurrentMods(), true});
    pressed_ = nullptr;
    AfterPress(mouse_.x, mouse_.y);
    RequestRender();
}

// After a press, hover follows the pointer again. The pressed widget got the drag's moves even
// off itself, so one the pointer is no longer on hears the leave it missed: otherwise its hover
// (the seek bar's preview, a row's highlight, the speaker) stays where the drag left it.
void Host::AfterPress(float x, float y) {
    const Size c = ClientSize();
    if (x < 0 || y < 0 || x >= c.w || y >= c.h) mouseInside_ = false;  // released outside the window
    Widget* before = hot_;
    UpdateHot(x, y);
    if (released_ && released_ != hot_ && released_ != before) released_->OnMouseLeave();
    released_ = nullptr;
    // What the pointer is on now had no move yet: its item under the pointer lights up at once.
    if (hot_ && hot_ != before) hot_->OnMouseMove({x, y, MouseButton::Left, CurrentMods()});
    // The capture held back the leave tracking: re-armed, Windows posts WM_MOUSELEAVE at once when
    // the pointer is off the window (released over another one, or the capture went elsewhere).
    if (mouseInside_ && !g_automation) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
        trackingLeave_ = TrackMouseEvent(&tme) != FALSE;
    }
}

bool Host::HasInteractivePopup() const {
    for (const Popup& p : popups_)
        if (p.options.focusContent || p.options.dismissOnOutside) return true;
    return false;
}

size_t Host::TopModalPopupIndex() const {
    for (size_t i = popups_.size(); i-- > 0;)
        if (popups_[i].options.modal) return i;
    return popups_.size();
}

Widget* Host::TopModalPopup() const {
    const size_t idx = TopModalPopupIndex();
    return idx < popups_.size() ? popups_[idx].content.get() : nullptr;
}

bool Host::IsBlockedByModal(const Widget* w) const {
    if (!w) return false;
    const size_t modalIdx = TopModalPopupIndex();
    if (modalIdx >= popups_.size()) return false;
    for (size_t i = modalIdx; i < popups_.size(); ++i) {
        const Widget* p = popups_[i].content.get();
        if (p && (p == w || p->IsAncestorOf(w))) return false;
    }
    return true;
}

bool Host::ClicksThrough(const Popup& popup, float x, float y) const {
    if (!popup.options.clickThrough) return false;
    Widget* w = HitTestAll(x, y);  // the popup is not under the point
    while (w && !w->interactive) w = w->Parent();
    return w && w->focusable && w->IsEnabled() && w != popup.previousFocus;
}

// --- keyboard -------------------------------------------------------------------------

void Host::CollectFocusable(Widget* w, std::vector<Widget*>& out) const {
    if (!w->visible || !w->enabled) return;
    if (w->focusable) out.push_back(w);
    for (auto& c : w->Children()) CollectFocusable(c.get(), out);
}

void Host::MoveFocus(bool backwards) {
    Widget* scope = root_.get();
    for (auto it = popups_.rbegin(); it != popups_.rend(); ++it)
        if (!it->options.passthrough && it->options.focusContent) {
            scope = it->content.get();
            break;
        }
    if (!scope) return;
    std::vector<Widget*> list;
    CollectFocusable(scope, list);
    // Popups that take input but not the focus (a toast's action button) come after the window's
    // controls: Tab reaches them, and Shift+Tab with nothing focused goes straight to them.
    if (scope == root_.get())
        for (const Popup& p : popups_)
            if (!p.options.passthrough && !p.options.focusContent && !p.options.modal)
                CollectFocusable(p.content.get(), list);
    if (list.empty()) return;
    auto it = std::find(list.begin(), list.end(), focus_);
    size_t i = 0;
    if (it == list.end())
        i = backwards ? list.size() - 1 : 0;
    else if (backwards)
        i = (static_cast<size_t>(it - list.begin()) + list.size() - 1) % list.size();
    else
        i = (static_cast<size_t>(it - list.begin()) + 1) % list.size();
    SetFocus(list[i], true);
}

bool Host::OnKey(UINT vk, bool down, bool repeat) {
    if (!down) return false;
    KeyEvent e{vk, CurrentMods(), repeat};
    // Shift+F10 is the Menu key: widgets see only VK_APPS.
    if (vk == VK_F10 && e.mods.shift && !e.mods.ctrl && !e.mods.alt) e.key = vk = VK_APPS;
    HideTooltip();
    if (vk == VK_ESCAPE && capture_) {  // Esc drops a drag, as in Windows: a second one does the rest
        CancelPress();
        return true;
    }

    // The focus can stay on a hidden widget (the library's grid behind the player, a button of
    // the error card after the next file opened): it takes no keys and opens no menu, the window's
    // own shortcuts and menu work instead (Space pauses, the Menu key opens the video's menu).
    bool hiddenFocus = false;
    for (Widget* w = focus_; w && !hiddenFocus; w = w->Parent()) hiddenFocus = !w->visible;
    for (Widget* w = hiddenFocus ? nullptr : focus_; w; w = w->Parent())
        if (w->IsEnabled() && w->OnKeyDown(e)) {
            RequestRender();
            return true;
        }

    if (vk == VK_TAB && !e.mods.ctrl && !e.mods.alt) {
        MoveFocus(e.mods.shift);
        return true;
    }
    if (vk == VK_ESCAPE && !popups_.empty()) {
        for (size_t i = popups_.size(); i-- > 0;)
            if (!popups_[i].options.passthrough && popups_[i].options.dismissOnEscape) {
                ClosePopupAt(i);
                return true;
            }
    }
    if (vk == VK_APPS && !hiddenFocus && OpenContextMenu()) return true;
    // Space/Enter press the focused control only when it was reached with the
    // keyboard: after a mouse click Space stays the window's shortcut (play/pause).
    if ((vk == VK_RETURN || vk == VK_SPACE) && !e.mods.alt && focusVisible_ && focus_ && !hiddenFocus &&
        focus_->interactive && focus_->IsEnabled() && !focus_->WantsTextInput()) {
        focus_->OnClick();
        RequestRender();
        return true;
    }
    // Keyboard shortcuts of the window are suspended while a modal popup is open.
    for (const Popup& p : popups_)
        if (p.options.modal) return true;
    return onKey && onKey(e);
}

// The Menu key: the context menu of the focused widget, or of the nearest one around it that has
// one (a row's list), at the entry the keyboard is on.
bool Host::OpenContextMenu() {
    for (Widget* w = focus_; w; w = w->Parent())
        if (w->onContextMenu && w->IsEnabled()) {
            Point at;
            if (focus_->MenuPoint(at)) {
                const auto menu = w->onContextMenu;
                menu({at.x, at.y, MouseButton::Right, CurrentMods()});
            }
            RequestRender();
            return true;
        }
    return false;
}

// --- tooltip -----------------------------------------------------------------------------

void Host::UpdateTooltip() {
    Widget* target = hot_ && !hot_->tooltip.empty() ? hot_ : nullptr;
    // The keyboard focus's bubble stays while the pointer is on nothing with a tooltip of its own.
    if (!target && tooltipForFocus_ && tooltipFor_ && tooltipFor_ == focus_ && !focus_->tooltip.empty())
        target = focus_;
    // A widget that paints many items (a grid) changes its tooltip as the pointer moves between
    // them, and one whose tooltip was cleared (the expanded rail) or that moved loses the bubble.
    const bool moved = tooltipFor_ && (tooltipFor_->rect.x != tooltipRect_.x || tooltipFor_->rect.y != tooltipRect_.y ||
                                       tooltipFor_->rect.w != tooltipRect_.w || tooltipFor_->rect.h != tooltipRect_.h);
    if (target == tooltipFor_ && !moved && (!target || target->tooltip == tooltipText_) && (target || !tooltipWidget_))
        return;
    const bool forFocus = tooltipForFocus_ && target == tooltipFor_;
    HideTooltip();
    if (!target || pressed_) return;
    ArmTooltip(target, forFocus, false);
}

void Host::ShowTooltip(Widget* w) {
    HideTooltip();
    if (w && !w->tooltip.empty()) ArmTooltip(w, true, true);
}

// forFocus: the bubble belongs to the keyboard focus (under it, until the focus moves), not to
// the widget under the pointer.
void Host::ArmTooltip(Widget* target, bool forFocus, bool now) {
    tooltipFor_ = target;
    tooltipForFocus_ = forFocus;
    tooltipText_ = target->tooltip;
    tooltipRect_ = target->rect;
    const bool warm = now || AnimFloat::Now() - tooltipHiddenAt_ < kTooltipWarmMs;
    tooltipTimer_ = StartTimer(warm ? USER_TIMER_MINIMUM : kTooltipDelayMs, [this, warm] {
        tooltipTimer_ = 0;
        if (!tooltipFor_) return;
        if (tooltipForFocus_ ? tooltipFor_ != focus_ : hot_ == nullptr || !(mouseInside_ || ncHover_)) return;
        PopupOptions o;
        o.anchor = {mouse_.x, mouse_.y + 18, 0, 0};
        const Rect& r = tooltipFor_->rect;
        // Prefer centering under small controls (icon buttons), like native tooltips; the
        // keyboard's bubble always goes under its control.
        const bool under = r.w < 80 || tooltipForFocus_;
        if (under) o.anchor = {r.Cx(), r.Bottom() + 6, 0, 0};
        o.place = Place::At;
        if (tooltipFor_->tooltipBeside) {
            o.anchor = {r.x, r.Cy() - 14, r.w, 28};
            o.place = Place::Right;
            o.offset = 8;
        }
        o.passthrough = true;
        o.focusContent = false;
        o.dismissOnOutside = false;
        o.animate = !warm;
        auto bubble = std::make_unique<TooltipBubble>(tooltipText_);
        Size s = bubble->Measure(400, 200);
        if (under && !tooltipFor_->tooltipBeside) {  // a beside-tooltip is already placed
            o.anchor.x -= s.w / 2;
            // Controls along the bottom edge (the player bar): above them, not over the buttons.
            if (r.Bottom() + 6 + s.h > ClientSize().h - 8) o.anchor.y = r.y - 6 - s.h;
        }
        Widget* target = tooltipFor_;
        std::wstring text = tooltipText_;
        const bool forFocus = tooltipForFocus_;
        tooltipWidget_ = ShowPopup(std::move(bubble), o);  // (ShowPopup hides any tooltip first)
        tooltipFor_ = target;
        tooltipForFocus_ = forFocus;
        tooltipText_ = std::move(text);
        tooltipRect_ = target->rect;
    });
}

void Host::HideTooltip() {
    if (tooltipTimer_) {
        CancelTimer(tooltipTimer_);
        tooltipTimer_ = 0;
    }
    tooltipFor_ = nullptr;
    tooltipForFocus_ = false;
    tooltipText_.clear();
    if (tooltipWidget_) {
        Widget* w = tooltipWidget_;
        tooltipWidget_ = nullptr;
        tooltipHiddenAt_ = AnimFloat::Now();
        ClosePopup(w);
    }
}

// --- tree dump ---------------------------------------------------------------------------

namespace {

// `"..."` in UTF-8 with \" \\ \n \r \t escaped.
void AppendQuoted(std::string& out, std::wstring_view s) {
    std::wstring esc;
    esc.reserve(s.size() + 2);
    for (wchar_t ch : s) {
        switch (ch) {
            case L'"': esc += L"\\\""; break;
            case L'\\': esc += L"\\\\"; break;
            case L'\n': esc += L"\\n"; break;
            case L'\r': esc += L"\\r"; break;
            case L'\t': esc += L"\\t"; break;
            default: esc += ch; break;
        }
    }
    out += '"';
    if (!esc.empty()) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, esc.data(), static_cast<int>(esc.size()), nullptr, 0, nullptr, nullptr);
        const size_t at = out.size();
        out.resize(at + static_cast<size_t>(n));
        WideCharToMultiByte(CP_UTF8, 0, esc.data(), static_cast<int>(esc.size()), out.data() + at, n, nullptr, nullptr);
    }
    out += '"';
}

void AppendRect(std::string& out, const char* prefix, const Rect& r) {
    char buf[96];
    snprintf(buf, sizeof buf, "%s[%.0f,%.0f %.0fx%.0f]", prefix, r.x, r.y, r.w, r.h);
    out += buf;
}

// ` text="..."` and what happened to it: ` trunc` (does not fit its box: ellipsized, lines
// dropped or running past it), ` clip` (glyph ink cut by the clip rect), ` overflow` (glyphs
// outside the widget's rect), ` faded` (transparent), ` box=[...]` (the box, when it is not
// the widget's rect). Ink, not line boxes, decides clipping: a one-line label in a box shorter
// than the font's line height is fine as long as the glyphs themselves fit.
void AppendText(std::string& out, const TextRecord& t, const Rect& owner) {
    out += " text=";
    AppendQuoted(out, t.text);
    gfx::Text& text = gfx::Text::Get();
    // Natural size, measured here once: one unlimited line, or wrapped to the box.
    float natW = 0;
    if (IDWriteTextLayout* one = text.Layout(t.text, t.style, 100000.0f, 100000.0f, HAlign::Leading, VAlign::Top, 0)) {
        DWRITE_TEXT_METRICS m{};
        one->GetMetrics(&m);
        natW = m.width;
    }
    const bool unbounded = t.box.w >= 10000;  // scrolled text (TextBox): judged against the clip
    const bool wrap = (t.flags & gfx::kTextWrap) != 0;
    bool trunc = false, clip = false;
    float shownW = natW;
    if (unbounded) {
        trunc = t.halign == HAlign::Leading && (t.box.x < t.clip.x - 0.5f || t.box.x + natW > t.clip.Right() + 0.5f);
    } else {
        if (wrap) {
            if (IDWriteTextLayout* wrapped = text.Layout(t.text, t.style, std::max(1.0f, t.box.w), 100000.0f,
                                                         HAlign::Leading, VAlign::Top, gfx::kTextWrap)) {
                DWRITE_TEXT_METRICS m{};
                wrapped->GetMetrics(&m);
                shownW = m.width;  // wider than the box only for an unbreakable word
                trunc = shownW > t.box.w + 0.5f || ((t.flags & gfx::kTextEllipsis) && m.height > t.box.h + 1.0f);
            }
        } else {
            trunc = natW > t.box.w + 0.5f;
        }
        // The layout exactly as drawn: its ink against the clip rect in force at the time.
        if (IDWriteTextLayout* drawn = text.Layout(t.text, t.style, t.box.w, t.box.h, t.halign, t.valign, t.flags)) {
            DWRITE_OVERHANG_METRICS o{};
            if (SUCCEEDED(drawn->GetOverhangMetrics(&o))) {
                const float top = t.box.y - o.top, bottom = t.box.Bottom() + o.bottom;
                clip = top < t.clip.y - 1.0f || bottom > t.clip.Bottom() + 1.0f;
                if (!(t.flags & gfx::kTextEllipsis))
                    clip = clip || t.box.x - o.left < t.clip.x - 1.0f || t.box.Right() + o.right > t.clip.Right() + 1.0f;
            }
        }
    }
    if (trunc) out += " trunc";
    if (clip) out += " clip";
    if (!unbounded) {
        // Horizontal extent of the glyphs; an ellipsized line fills its box.
        const float w = (t.flags & gfx::kTextEllipsis) ? std::min(shownW, t.box.w) : shownW;
        float x0 = t.box.x;
        if (t.halign == HAlign::Center) x0 = t.box.Cx() - w / 2;
        if (t.halign == HAlign::Trailing) x0 = t.box.Right() - w;
        if (x0 < owner.x - 1.0f || x0 + w > owner.Right() + 1.0f) out += " overflow";
    }
    if (t.faded) out += " faded";
    if (std::abs(t.box.x - owner.x) > 0.5f || std::abs(t.box.y - owner.y) > 0.5f || std::abs(t.box.w - owner.w) > 0.5f ||
        std::abs(t.box.h - owner.h) > 0.5f)
        AppendRect(out, " box=", unbounded ? t.box.Intersect(t.clip) : t.box);
}

}  // namespace

bool Host::Idle() const {
    // A shown window whose content has not come yet is still a plain background.
    return hwnd_ && !layoutDirty_ && !renderPending_ && posted_.empty() && workIds_.empty() &&
           !AnimFloat::AnyActive() && (contentShown_ || !IsWindowVisible(hwnd_));
}

void Host::DumpTree(const std::wstring& path) {
    // One real frame with text recording on, so the dump sees exactly what is on screen.
    std::vector<TextRecord> texts;
    if (hwnd_ && gfx::Gpu::Get().Ready() && !IsIconic(hwnd_)) {
        textSink_ = &texts;
        Render();
        textSink_ = nullptr;
    }
    std::unordered_map<const Widget*, std::vector<const TextRecord*>> byOwner;
    for (const TextRecord& t : texts) {
        auto& list = byOwner[t.owner];
        // Text drawn twice in one place (outlines, shadows) is listed once.
        if (!list.empty() && list.back()->text == t.text && list.back()->box.x == t.box.x &&
            list.back()->box.y == t.box.y)
            continue;
        list.push_back(&t);
    }

    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return;
    std::string line = "=== window title=";
    wchar_t title[256] = {};
    if (hwnd_) GetWindowTextW(hwnd_, title, static_cast<int>(std::size(title)));
    AppendQuoted(line, title);
    const Size client = hwnd_ ? ClientSize() : Size{};
    char buf[256];
    snprintf(buf, sizeof buf, " client=%.0fx%.0f scale=%g theme=%s fullscreen=%d maximized=%d hwnd=%llu main=%d dpi=%u revealed=%d\n",
             client.w, client.h, Scale(), Theme::Get().Mode() == ThemeMode::Dark ? "dark" : "light", fullscreen_ ? 1 : 0,
             hwnd_ && IsWindowMaximized() ? 1 : 0, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hwnd_)),
             options_.mainWindow ? 1 : 0, dpi_, revealed_ ? 1 : 0);
    line += buf;
    fwrite(line.data(), 1, line.size(), f);

    std::function<void(const Widget*, int)> dump = [&](const Widget* w, int depth) {
        const char* name = typeid(*w).name();
        if (strncmp(name, "class ", 6) == 0) name += 6;
        line.assign(static_cast<size_t>(depth) * 2, ' ');
        line += name;
        if (!w->id.empty()) line += " #" + w->id;
        AppendRect(line, " ", w->rect);
        if (!w->visible) line += " hidden";
        if (!w->enabled) line += " disabled";
        if (w->interactive) line += " interactive";
        if (w == focus_) line += " focus";
        if (w == hot_) line += " hot";
        if (w == pressed_) line += " pressed";
        w->DebugInfo(line);
        if (auto it = byOwner.find(w); it != byOwner.end())
            for (const TextRecord* t : it->second) AppendText(line, *t, w->rect);
        if (!w->tooltip.empty()) {
            line += " tip=";
            AppendQuoted(line, w->tooltip);
        }
        line += '\n';
        fwrite(line.data(), 1, line.size(), f);
        for (auto& c : w->Children()) dump(c.get(), depth + 1);
    };
    if (root_) dump(root_.get(), 0);
    for (const Popup& p : popups_) {
        fputs("--- popup\n", f);
        dump(p.content.get(), 0);
    }
    fclose(f);
}

std::wstring Host::WriteTreeDump() {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring base = std::wstring(tmp) + L"moonbow-tree-" + std::to_wstring(GetCurrentProcessId());
    const std::wstring path =
        base + L"-" + std::to_wstring(static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hwnd_))) + L".txt";
    DumpTree(path);
    if (options_.mainWindow) CopyFileW(path.c_str(), (base + L".txt").c_str(), FALSE);
    return path;
}

void Host::PaintBackground(Painter& p) {
    const Size client = ClientSize();
    p.Fill({0, 0, client.w, client.h}, P().bgBase);
}

void Host::PaintSkeleton(HDC dc) {
    RECT rc;
    GetClientRect(hwnd_, &rc);
    const uint32_t c = P().bgBase.Rgb();
    HBRUSH b = CreateSolidBrush(RGB((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF));
    FillRect(dc, &rc, b);
    DeleteObject(b);
}

// --- window procedure ------------------------------------------------------------------

bool Host::HandleMessage(UINT, WPARAM, LPARAM, LRESULT*) {
    return false;
}

LRESULT CALLBACK Host::StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Host* host = nullptr;
    if (msg == WM_NCCREATE) {
        host = static_cast<Host*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        host->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(host));
    } else {
        host = reinterpret_cast<Host*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return host ? host->WndProc(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Host::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
    HWND self = hwnd_;
    LRESULT result = 0;
    if (HandleMessage(msg, wp, lp, &result)) return result;

    switch (msg) {
        case WM_SHOWWINDOW:
            if (wp && !contentShown_ && !contentTimer_ && !contentDue_) {
                contentTimer_ = StartTimer(ContentCapMs(), [this] {
                    contentTimer_ = 0;
                    contentDue_ = true;
                    Reveal();  // no frame yet (a slow device): the GDI skeleton shows meanwhile
                    if (gpuPainted_ || IsIconic(hwnd_)) ShowContent();
                });
            }
            // First show, after a restored placement too (App::RestoreWindowPlacement shows the
            // window with a saved rect): fit it once the show has applied that rect.
            if (wp && !fullscreen_ && !GetPropW(hwnd_, kFittedProp)) {
                SetPropW(hwnd_, kFittedProp, reinterpret_cast<HANDLE>(1));
                Post([this] {
                    if (!hwnd_ || fullscreen_) return;
                    const SIZE band = FrameBand();
                    FitToWorkArea(hwnd_, static_cast<int>(std::lround(options_.minWidth * Scale())) + 2 * band.cx,
                                  static_cast<int>(std::lround(options_.minHeight * Scale())) + band.cy,
                                  static_cast<int>(std::lround(24 * Scale())), band);
                });
            }
            break;

        case WM_NCCALCSIZE:
            // No caption: the client area runs to the top edge. Windows keeps its frame on the
            // other sides, invisible outside the visible edge: the resize band of a Windows 11
            // window (Windows Terminal does the same). Maximized, the frame is off screen on every
            // side. Also the wp == FALSE call during CreateWindowExW, so no SWP_FRAMECHANGED round
            // trip follows. Fullscreen and fixed-size windows are client area throughout.
            if (options_.customFrame) {
                if (!fullscreen_ && (options_.resizable || IsZoomed(hwnd_))) {
                    RECT* r = reinterpret_cast<RECT*>(lp);  // NCCALCSIZE_PARAMS::rgrc[0] when wp is TRUE
                    const LONG top = r->top;
                    DefWindowProcW(hwnd_, msg, wp, lp);
                    r->top = top;
                    if (IsZoomed(hwnd_))
                        r->top += GetSystemMetricsForDpi(SM_CYFRAME, dpi_) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi_);
                }
                return 0;
            }
            break;

        case WM_NCHITTEST:
            if (options_.customFrame) return NcHitTest(lp);
            break;

        case WM_NCMOUSEMOVE:
            if (wp == HTMAXBUTTON) {
                POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                ScreenToClient(hwnd_, &pt);
                Widget* w = root_ ? root_->HitTest(pt.x / Scale(), pt.y / Scale()) : nullptr;
                while (w && w->ncRole != NcRole::Maximize) w = w->Parent();
                if (w != hot_) {
                    if (hot_) hot_->OnMouseLeave();
                    hot_ = w;
                    if (hot_) hot_->OnMouseEnter();
                    RequestRender();
                }
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE | TME_NONCLIENT, hwnd_, 0};
                TrackMouseEvent(&tme);
                return 0;
            }
            if (wp == HTCAPTION) {
                // A caption widget that has a tooltip (the window title, when it is cut) shows it
                // like any hot widget; the caption still drags the window.
                POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                ScreenToClient(hwnd_, &pt);
                const float x = pt.x / Scale(), y = pt.y / Scale();
                Widget* w = root_ ? root_->HitTest(x, y) : nullptr;
                while (w && w->tooltip.empty() && w->ncRole != NcRole::Caption) w = w->Parent();
                if (w && w->tooltip.empty()) w = nullptr;
                if (w || ncHover_) {
                    mouse_ = {x, y};
                    if (w != hot_) {
                        if (hot_) hot_->OnMouseLeave();
                        hot_ = w;
                        if (hot_) hot_->OnMouseEnter();
                    }
                    ncHover_ = w != nullptr;
                    if (ncHover_ && !g_automation) {
                        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE | TME_NONCLIENT, hwnd_, 0};
                        TrackMouseEvent(&tme);
                    }
                    UpdateTooltip();
                    if (tooltipWidget_ && tooltipFor_ && !tooltipFor_->rect.Contains(x, y)) HideTooltip();
                    // Not DefWindowProc: its own caption tracking (for the system buttons this
                    // frame doesn't have) would end ours with a WM_NCMOUSELEAVE.
                    return 0;
                }
            }
            if (hot_ && hot_->ncRole == NcRole::Maximize) {
                hot_ = nullptr;
                RequestRender();
            }
            break;

        case WM_NCMOUSELEAVE:
            if (ncHover_) {
                ncHover_ = false;
                hot_ = nullptr;
                HideTooltip();
            }
            if (hot_ && hot_->ncRole == NcRole::Maximize) {
                hot_ = nullptr;
                pressed_ = nullptr;
                RequestRender();
            }
            break;

        case WM_NCLBUTTONDOWN:
            if (wp == HTMAXBUTTON) {
                pressed_ = hot_;
                RequestRender();
                return 0;
            }
            HideTooltip();  // a drag of the window by its title starts
            // Menus, panels and toasts go; a dialog and what it holds (pasted links, a name being
            // typed) stays while the window is moved or resized.
            while (!popups_.empty() && !popups_.back().options.modal) ClosePopupAt(popups_.size() - 1);
            break;

        case WM_NCLBUTTONUP:
            if (wp == HTMAXBUTTON) {
                if (pressed_ && pressed_ == hot_) pressed_->OnClick();
                pressed_ = nullptr;
                RequestRender();
                return 0;
            }
            break;

        case WM_NCLBUTTONDBLCLK:
            if (wp == HTMAXBUTTON) return 0;
            break;

        case WM_MOUSEMOVE: {
            const float x = GET_X_LPARAM(lp) / Scale(), y = GET_Y_LPARAM(lp) / Scale();
            const bool moved = x != mouse_.x || y != mouse_.y;
            mouse_ = {x, y};
            mouseInside_ = true;
            ncHover_ = false;
            if (!trackingLeave_ && !g_automation) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
                trackingLeave_ = TrackMouseEvent(&tme) != FALSE;
            }
            if (!moved) return 0;
            MouseEvent e{x, y, MouseButton::Left, CurrentMods()};
            if (capture_) {
                capture_->OnMouseMove(e);
                UpdateHot(x, y);
            } else {
                UpdateHot(x, y);
                if (hot_) hot_->OnMouseMove(e);
                UpdateTooltip();  // the hot widget may have changed its tooltip for the item under the pointer
            }
            if (tooltipWidget_ && tooltipFor_ && !tooltipFor_->rect.Contains(x, y)) HideTooltip();
            return 0;
        }

        case WM_MOUSELEAVE:
            // --automation never calls TrackMouseEvent, so a leave here was posted by a test
            // (input.ps1 -Leave) and runs the same path as a real one.
            trackingLeave_ = false;
            mouseInside_ = false;
            if (!capture_) UpdateHot(-1, -1);
            if (!ncHover_) HideTooltip();  // into a caption widget's tooltip: it keeps its own
            return 0;

        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MBUTTONDBLCLK:
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP:
        case WM_XBUTTONDBLCLK:
            OnMouseButton(msg, wp, lp);
            return msg >= WM_XBUTTONDOWN ? TRUE : 0;

        case WM_CAPTURECHANGED:
            if (reinterpret_cast<HWND>(lp) != hwnd_ && capture_) CancelPress();
            return 0;

        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd_, &pt);
            WheelEvent e{pt.x / Scale(), pt.y / Scale(),
                         static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA, msg == WM_MOUSEHWHEEL,
                         CurrentMods()};
            HideTooltip();
            for (Widget* w = HitTestAll(e.x, e.y); w; w = w->Parent())
                if (w->IsEnabled() && w->OnWheel(e)) {
                    wheeled_ = w;
                    break;
                }
            RequestRender();
            return 0;
        }

        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT || LOWORD(lp) == static_cast<WORD>(HTERROR)) {
                if (cursorHidden_) {
                    SetCursor(nullptr);
                } else {
                    Widget* w = capture_ ? capture_ : hot_;
                    SetCursor(LoadCursorW(nullptr, w && w->cursor ? w->cursor : IDC_ARROW));
                }
                return TRUE;
            }
            break;

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (msg == WM_SYSKEYDOWN && wp == VK_F4) break;
            g_inKey = true;
            const bool used = OnKey(static_cast<UINT>(wp), true, (lp & (1 << 30)) != 0);
            g_inKey = false;
            if (msg == WM_SYSKEYDOWN && wp == VK_SPACE) altSpaceMenu_ = !used;
            if (msg == WM_SYSKEYDOWN && wp == VK_MENU) break;
            // DefWindowProc turns an unused volume key into WM_APPCOMMAND: Windows' volume.
            if (!used && wp >= VK_VOLUME_MUTE && wp <= VK_VOLUME_UP) break;
            return 0;
        }

        case WM_SYSCHAR:
            // Alt+Enter is a shortcut, not a beep. Alt+Space opens the window menu (Move, Size,
            // Minimize) unless a shortcut took it.
            if (wp == VK_RETURN || (wp == VK_SPACE && !altSpaceMenu_)) return 0;
            break;

        case WM_SYSCOMMAND:
            // Keyboard menu mode only for Alt+Space. A lone Alt or F10 tap (lParam 0) would enter it
            // on the hidden window menu and eat the next key (Space = play), Alt+letter would beep.
            // Test runs never open the native menu.
            if ((wp & 0xFFF0) == SC_KEYMENU && (lp != VK_SPACE || g_automation)) return 0;
            // Fullscreen keeps the frame style, so Alt+Space offers these: they would leave it half way.
            if (fullscreen_ && ((wp & 0xFFF0) == SC_SIZE || (wp & 0xFFF0) == SC_MOVE || (wp & 0xFFF0) == SC_MAXIMIZE))
                return 0;
            break;

        case WM_CHAR:
            if (focus_ && wp >= 0x20 && wp != 0x7F && focus_->OnChar(static_cast<wchar_t>(wp))) RequestRender();
            return 0;

        case WM_IME_STARTCOMPOSITION:
            if (focus_ && focus_->WantsTextInput()) {
                if (HIMC imc = ImmGetContext(hwnd_)) {
                    const Rect c = focus_->CaretRect();
                    COMPOSITIONFORM cf{CFS_POINT, {static_cast<LONG>(c.x * Scale()), static_cast<LONG>(c.y * Scale())}, {}};
                    ImmSetCompositionWindow(imc, &cf);
                    ImmReleaseContext(hwnd_, imc);
                }
            }
            break;

        case WM_SIZE:
            if (wp == SIZE_MINIMIZED) {
                if (onMinimized) onMinimized();
            } else {
                const bool drawnAhead = surface_.Resize(LOWORD(lp), HIWORD(lp));
                layoutDirty_ = true;
                OnResize();
                if (drawnAhead) {
                    DoLayout();  // places mpv's window for the frame that is up
                    RequestRender();
                } else {
                    sizing_ = true;
                    Render();
                    sizing_ = false;
                }
            }
            return 0;

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wp);
            surface_.SetDpi(RenderDpi());
            const RECT* r = reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            RequestLayout();
            return 0;
        }

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            const SIZE band = FrameBand();
            mmi->ptMinTrackSize.x = static_cast<LONG>(options_.minWidth * Scale()) + 2 * band.cx;
            mmi->ptMinTrackSize.y = static_cast<LONG>(options_.minHeight * Scale()) + band.cy;
            // Maximized = the monitor's work area (plus the frame WM_NCCALCSIZE takes off), so the
            // window never covers the taskbar, whatever the style (tool windows, custom frame).
            MONITORINFO mi{sizeof(mi)};
            if (options_.customFrame && !fullscreen_ &&
                GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi)) {
                const int pad = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi_);
                const int fx = GetSystemMetricsForDpi(SM_CXFRAME, dpi_) + pad;
                const int fy = GetSystemMetricsForDpi(SM_CYFRAME, dpi_) + pad;
                mmi->ptMaxPosition = {mi.rcWork.left - mi.rcMonitor.left - fx, mi.rcWork.top - mi.rcMonitor.top - fy};
                mmi->ptMaxSize = {mi.rcWork.right - mi.rcWork.left + 2 * fx, mi.rcWork.bottom - mi.rcWork.top + 2 * fy};
                mmi->ptMaxTrackSize = {std::max(mmi->ptMaxTrackSize.x, mmi->ptMaxSize.x),
                                       std::max(mmi->ptMaxTrackSize.y, mmi->ptMaxSize.y)};
            }
            // Fullscreen entered from maximized keeps WS_MAXIMIZE: a restore from minimized comes back
            // to the "maximized" rect, which is the whole monitor then.
            if (fullscreen_) {
                mmi->ptMaxPosition = {0, 0};
                mmi->ptMaxSize = {fullscreenRect_.right - fullscreenRect_.left, fullscreenRect_.bottom - fullscreenRect_.top};
                mmi->ptMaxTrackSize = {std::max(mmi->ptMaxTrackSize.x, mmi->ptMaxSize.x),
                                       std::max(mmi->ptMaxTrackSize.y, mmi->ptMaxSize.y)};
            }
            // --scale: a window may outgrow the real monitor, as on a bigger high-DPI one
            // (1280x780 DIP at 200 % is 2560x1560 px). Maximized and fullscreen stay the monitor.
            if (g_scaleOverride != 1.0f) mmi->ptMaxTrackSize = {8192, 8192};
            return 0;
        }

        case WM_ACTIVATE:
            active_ = LOWORD(wp) != WA_INACTIVE;
            if (!active_) HideTooltip();
            if (!active_ && capture_) CancelPress();
            RequestRender();  // also restarts a focused text box's caret blink (TextBox::Paint)
            break;

        case WM_SETTINGCHANGE: {
            // Every top-level window gets it: the first one that sees the change tells the app.
            const bool was = g_highContrast;
            ReadSystemSettings();
            if (g_highContrast != was && onHighContrastChanged) onHighContrastChanged();
            if (g_textScale != gfx::Text::Get().Scale()) {
                gfx::Text::Get().SetScale(g_textScale);
                for (Host* h : Registry()) {
                    InvalidateRect(h->hwnd_, nullptr, FALSE);
                    h->RequestLayout();
                }
            }
            break;
        }

        case WM_SYSCOLORCHANGE:
            // Another contrast theme (Aquatic -> Desert): high contrast stays on, its colours change.
            if (HighContrast() && onHighContrastChanged) onHighContrastChanged();
            break;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd_, &ps);
            if (!gpuPainted_) PaintSkeleton(dc);
            EndPaint(hwnd_, &ps);
            Render();
            return 0;
        }

        case WM_TIMER: {
            auto it = timers_.find(wp);
            if (it == timers_.end()) return 0;
            std::function<void()> fn = it->second.first;
            if (!it->second.second) {
                ::KillTimer(hwnd_, wp);
                timers_.erase(it);
            }
            fn();
            workIds_.erase(std::remove(workIds_.begin(), workIds_.end(), wp), workIds_.end());
            return 0;
        }

        case WM_DROPFILES: {
            auto drop = reinterpret_cast<HDROP>(wp);
            std::vector<std::wstring> files;
            const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < n; ++i) {
                const UINT len = DragQueryFileW(drop, i, nullptr, 0);
                std::wstring path(len, L'\0');
                DragQueryFileW(drop, i, path.data(), len + 1);
                files.push_back(std::move(path));
            }
            DragFinish(drop);
            if (const auto fn = onDropFiles; fn && !files.empty()) fn(std::move(files));
            return 0;
        }

        case kDeviceReadyMessage: {
            // Sent for the quick WARP device and again for the hardware one (gfx/Gpu.h).
            gfx::Gpu& gpu = gfx::Gpu::Get();
            const bool hadDevice = gpu.Ready();
            if (!gpu.FinishDevice()) {
                if (gpu.DeviceFailed()) {
                    for (Host* h : Registry()) h->Reveal();  // nothing will ever be drawn: show what there is
                    MessageBoxW(hwnd_, L"Direct3D 11 / DirectComposition is not available.", L"Moonbow", MB_ICONERROR);
                }
                return 0;
            }
            for (Host* h : Registry()) {
                if (hadDevice)
                    h->RequestLayout();  // Surface::Begin rebuilds for the new device generation
                else
                    h->OnDeviceReady();
            }
            Trace(hadDevice ? "hardware device" : "first device");
            return 0;
        }

        case kRepaintMessage:
            RequestRender();
            return 0;

        case kAutomationModsMessage:
            if (g_automation) g_automationMods = static_cast<unsigned>(wp);
            return 0;

        case WM_GETOBJECT:
            if (!a11y::WantsRoot(lp)) break;
            // A frame now records the texts that name the widgets (ui/Accessibility.cpp).
            Render();
            return a11y::ReturnRoot(this, wp, lp);

        case kDumpTreeMessage:
            if (!g_automation) break;  // any process could otherwise have a window write files
            WriteTreeDump();
            return TRUE;

        case WM_APP_POST: {
            std::vector<std::function<void()>> tasks;
            tasks.swap(posted_);
            for (auto& t : tasks) t();
            if (!revealed_ && gpuPainted_) RequestRender();  // the frame that can reveal it now
            return 0;
        }

        case WM_CLOSE:
            if (onCloseRequest && !onCloseRequest()) return 0;
            DestroyWindow(hwnd_);
            return 0;

        case WM_DESTROY:
            a11y::WindowDestroyed(hwnd_);
            if (dropTarget_) {
                RevokeDragDrop(hwnd_);
                dropTarget_->Release();
                dropTarget_ = nullptr;
            }
            if (onDestroyed) onDestroyed();
            return 0;

        case WM_NCDESTROY:
            RemovePropW(self, kFittedProp);
            RemovePropW(self, kRevealedProp);
            surface_.Detach();
            hwnd_ = nullptr;
            break;

        default:
            break;
    }
    return DefWindowProcW(self, msg, wp, lp);
}

}  // namespace ui
