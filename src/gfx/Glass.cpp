#include "gfx/Glass.h"

#include "core/Log.h"

#include <d2d1effects.h>
#include <DispatcherQueue.h>
#include <windows.graphics.effects.interop.h>
#include <windows.ui.composition.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.Effects.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Composition.Desktop.h>

#include <vector>

namespace gfx {

namespace {

namespace wuc = winrt::Windows::UI::Composition;
namespace wge = winrt::Windows::Graphics::Effects;
namespace abi = ABI::Windows::Graphics::Effects;
using winrt::Windows::Foundation::IPropertyValue;
using winrt::Windows::Foundation::PropertyValue;

constexpr wchar_t kClass[] = L"MoonbowGlass";

// CLSID_D2D1GaussianBlur and CLSID_D2D1ColorMatrix (defined here so we don't need dxguid.lib).
constexpr GUID kGaussianBlur = {0x1feb6d69, 0x2fe6, 0x4ac9, {0x8c, 0x58, 0x1d, 0x7f, 0x93, 0xe7, 0xa6, 0xa5}};
constexpr GUID kColorMatrix = {0x921f03d6, 0x641c, 0x47df, {0x85, 0x2d, 0xb4, 0xbb, 0x61, 0x53, 0xae, 0x11}};

// A Direct2D effect as the compositor takes it: its CLSID, its properties in order, one input.
struct Effect : winrt::implements<Effect, wge::IGraphicsEffect, wge::IGraphicsEffectSource, abi::IGraphicsEffectD2D1Interop> {
    Effect(const GUID& id, wge::IGraphicsEffectSource source, std::vector<IPropertyValue> props)
        : id_(id), source_(std::move(source)), props_(std::move(props)) {}

    winrt::hstring Name() const { return name_; }
    void Name(const winrt::hstring& n) { name_ = n; }

    HRESULT __stdcall GetEffectId(GUID* id) noexcept override {
        *id = id_;
        return S_OK;
    }
    HRESULT __stdcall GetNamedPropertyMapping(LPCWSTR, UINT*, abi::GRAPHICS_EFFECT_PROPERTY_MAPPING*) noexcept override {
        return E_INVALIDARG;  // nothing is animated
    }
    HRESULT __stdcall GetPropertyCount(UINT* count) noexcept override {
        *count = static_cast<UINT>(props_.size());
        return S_OK;
    }
    HRESULT __stdcall GetProperty(UINT i, ABI::Windows::Foundation::IPropertyValue** value) noexcept override {
        if (i >= props_.size()) return E_INVALIDARG;
        return props_[i].as(__uuidof(ABI::Windows::Foundation::IPropertyValue), reinterpret_cast<void**>(value));
    }
    HRESULT __stdcall GetSource(UINT i, abi::IGraphicsEffectSource** source) noexcept override {
        if (i) return E_INVALIDARG;
        return source_.as(__uuidof(abi::IGraphicsEffectSource), reinterpret_cast<void**>(source));
    }
    HRESULT __stdcall GetSourceCount(UINT* count) noexcept override {
        *count = 1;
        return S_OK;
    }

private:
    GUID id_;
    wge::IGraphicsEffectSource source_;
    std::vector<IPropertyValue> props_;
    winrt::hstring name_;
};

IPropertyValue Value(float v) { return PropertyValue::CreateSingle(v).as<IPropertyValue>(); }
IPropertyValue Value(uint32_t v) { return PropertyValue::CreateUInt32(v).as<IPropertyValue>(); }
IPropertyValue Value(bool v) { return PropertyValue::CreateBoolean(v).as<IPropertyValue>(); }

// The compositor needs a DispatcherQueue on its thread. Looked up, not linked: coremessaging.dll
// would load at every start, and only this needs it. Kept for the life of the process.
bool EnsureQueue() {
    if (winrt::Windows::System::DispatcherQueue::GetForCurrentThread()) return true;
    using Create = HRESULT(WINAPI*)(DispatcherQueueOptions, ABI::Windows::System::IDispatcherQueueController**);
    const HMODULE dll = LoadLibraryExW(L"coremessaging.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto create = dll ? reinterpret_cast<Create>(reinterpret_cast<void*>(GetProcAddress(dll, "CreateDispatcherQueueController"))) : nullptr;
    ABI::Windows::System::IDispatcherQueueController* queue = nullptr;
    return create && SUCCEEDED(create({sizeof(DispatcherQueueOptions), DQTYPE_THREAD_CURRENT, DQTAT_COM_NONE}, &queue));
}

}  // namespace

struct Glass::Impl {
    HWND parent = nullptr, hwnd = nullptr;
    wuc::Compositor compositor{nullptr};
    wuc::Desktop::DesktopWindowTarget target{nullptr};
    wuc::ContainerVisual plate{nullptr};
    wuc::SpriteVisual blur{nullptr};
    wuc::ShapeVisual rim{nullptr};
    wuc::CompositionRoundedRectangleGeometry clip{nullptr}, edge{nullptr};
    wuc::CompositionColorBrush rimColor{nullptr};
    Look look;
    SIZE size{};
    bool shown = false;

    ~Impl() {
        if (target) target.Root(nullptr);
        if (hwnd) DestroyWindow(hwnd);
    }

    void Build() {
        compositor = wuc::Compositor();
        const auto desktop = compositor.as<ABI::Windows::UI::Composition::Desktop::ICompositorDesktopInterop>();
        winrt::check_hresult(desktop->CreateDesktopWindowTarget(
            hwnd, TRUE, reinterpret_cast<ABI::Windows::UI::Composition::Desktop::IDesktopWindowTarget**>(winrt::put_abi(target))));
        plate = compositor.CreateContainerVisual();
        // Clipped as one: the blur and its edge can't come apart when the plate moves.
        clip = compositor.CreateRoundedRectangleGeometry();
        plate.Clip(compositor.CreateGeometricClip(clip));
        blur = compositor.CreateSpriteVisual();
        blur.RelativeSizeAdjustment({1, 1});
        rim = compositor.CreateShapeVisual();
        rim.RelativeSizeAdjustment({1, 1});
        edge = compositor.CreateRoundedRectangleGeometry();
        edge.Offset({0.5f, 0.5f});
        rimColor = compositor.CreateColorBrush();
        auto line = compositor.CreateSpriteShape(edge);
        line.StrokeBrush(rimColor);
        line.StrokeThickness(1);
        rim.Shapes().Append(line);
        plate.Children().InsertAtTop(blur);
        plate.Children().InsertAtTop(rim);
        target.Root(plate);
    }

    void SetLook(const Look& l) {
        const auto source = wuc::CompositionEffectSourceParameter(L"backdrop");
        const auto soft = winrt::make<Effect>(
            kGaussianBlur, source,
            std::vector<IPropertyValue>{Value(l.sigma), Value(uint32_t{D2D1_GAUSSIANBLUR_OPTIMIZATION_BALANCED}),
                                        Value(uint32_t{D2D1_BORDER_MODE_HARD})});
        // Blur greys the colours out: more saturation brings them back. Then the mix with the tint,
        // in one matrix (a row per input channel, the last one added).
        constexpr float kSaturation = 1.6f;
        const float k = 1 - l.density, lum[] = {0.2126f, 0.7152f, 0.0722f}, tint[] = {l.r, l.g, l.b};
        float m[20]{};
        for (int in = 0; in < 3; ++in)
            for (int out = 0; out < 3; ++out) m[in * 4 + out] = k * (lum[in] * (1 - kSaturation) + (in == out ? kSaturation : 0));
        for (int out = 0; out < 3; ++out) m[16 + out] = tint[out] * l.density;
        m[19] = 1;
        const auto mixed = winrt::make<Effect>(
            kColorMatrix, soft.as<wge::IGraphicsEffectSource>(),
            std::vector<IPropertyValue>{PropertyValue::CreateSingleArray(m).as<IPropertyValue>(),
                                        Value(uint32_t{D2D1_COLORMATRIX_ALPHA_MODE_PREMULTIPLIED}), Value(true)});
        auto brush = compositor.CreateEffectFactory(mixed.as<wge::IGraphicsEffect>()).CreateBrush();
        brush.SetSourceParameter(L"backdrop", compositor.CreateBackdropBrush());
        blur.Brush(brush);
        rimColor.Color({static_cast<uint8_t>(l.rim * 255), 255, 255, 255});
        look = l;
    }
};

Glass::Glass(std::unique_ptr<Impl> p) : p_(std::move(p)) {}
Glass::~Glass() = default;

std::unique_ptr<Glass> Glass::Create(HWND parent) {
    static const bool registered = [] {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kClass;
        return RegisterClassExW(&wc) != 0;
    }();
    if (!registered) return nullptr;
    auto p = std::make_unique<Impl>();
    p->parent = parent;
    try {
        if (!EnsureQueue()) winrt::throw_hresult(E_FAIL);
        // Disabled like mpv's window, so the mouse reaches the widgets.
        p->hwnd = CreateWindowExW(WS_EX_NOPARENTNOTIFY | WS_EX_NOREDIRECTIONBITMAP | WS_EX_TRANSPARENT, kClass, L"",
                                  WS_CHILD | WS_CLIPSIBLINGS | WS_DISABLED, 0, 0, 1, 1, parent, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
        if (!p->hwnd) winrt::throw_last_error();
        p->Build();
    } catch (const winrt::hresult_error& e) {
        char text[64];
        snprintf(text, sizeof text, "glass: not available (0x%08lX)", static_cast<unsigned long>(e.code().value));
        Log(text);
        return nullptr;
    }
    return std::unique_ptr<Glass>(new Glass(std::move(p)));
}

bool Glass::Show(const RECT& at, float radius, float opacity, const Look& look) {
    Impl& p = *p_;
    const winrt::Windows::Foundation::Numerics::float2 size{static_cast<float>(at.right - at.left), static_cast<float>(at.bottom - at.top)};
    try {
        if (!(look == p.look)) p.SetLook(look);
        p.plate.Offset({static_cast<float>(at.left), static_cast<float>(at.top), 0});
        p.plate.Size(size);
        p.plate.Opacity(opacity);
        p.clip.Size(size);
        p.clip.CornerRadius({radius, radius});
        p.edge.Size({size.x - 1, size.y - 1});
        p.edge.CornerRadius({radius - 0.5f, radius - 0.5f});
    } catch (const winrt::hresult_error&) {
        return false;
    }
    // As large as the parent: the plate moves inside it, the window itself stays put.
    RECT rc{};
    GetClientRect(p.parent, &rc);
    if (!p.shown || rc.right != p.size.cx || rc.bottom != p.size.cy) {
        p.size = {rc.right, rc.bottom};
        p.shown = true;
        SetWindowPos(p.hwnd, HWND_TOP, 0, 0, rc.right, rc.bottom, SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOCOPYBITS);
    }
    return true;
}

void Glass::Hide() {
    if (!p_->shown) return;
    p_->shown = false;
    ShowWindow(p_->hwnd, SW_HIDE);
}

}  // namespace gfx
