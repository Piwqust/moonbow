#include "video/ContactSheet.h"

#include "MpvApi.h"
#include "Player.h"
#include "Util.h"
#include "anim/AnimStream.h"
#include "gfx/Gpu.h"
#include "library/MediaTypes.h"

#include <mpv/render.h>
#include <shlwapi.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <malloc.h>

namespace video {

namespace {

struct RenderApi {
    decltype(&mpv_render_context_create) create = nullptr;
    decltype(&mpv_render_context_set_update_callback) setUpdate = nullptr;
    decltype(&mpv_render_context_update) update = nullptr;
    decltype(&mpv_render_context_render) render = nullptr;
    decltype(&mpv_render_context_free) free = nullptr;

    bool Load(HMODULE m) {
        if (!m) m = GetModuleHandleW(L"libmpv-2.dll");
        if (!m) return false;
        create = reinterpret_cast<decltype(create)>(GetProcAddress(m, "mpv_render_context_create"));
        setUpdate = reinterpret_cast<decltype(setUpdate)>(GetProcAddress(m, "mpv_render_context_set_update_callback"));
        update = reinterpret_cast<decltype(update)>(GetProcAddress(m, "mpv_render_context_update"));
        render = reinterpret_cast<decltype(render)>(GetProcAddress(m, "mpv_render_context_render"));
        free = reinterpret_cast<decltype(free)>(GetProcAddress(m, "mpv_render_context_free"));
        return create && setUpdate && update && render && free;
    }
};

struct SheetWake {
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::atomic<unsigned> updates{0};
    ~SheetWake() {
        if (ev) CloseHandle(ev);
    }
};

void OnRenderWake(void* ctx) {
    auto* w = static_cast<SheetWake*>(ctx);
    w->updates.fetch_add(1, std::memory_order_release);
    if (w->ev) SetEvent(w->ev);
}

void OnMpvWake(void* ctx) {
    auto* w = static_cast<SheetWake*>(ctx);
    if (w->ev) SetEvent(w->ev);
}

bool SaveDibPng(const std::wstring& path, const uint8_t* bgraTopDown, int width, int height) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(co);

    bool ok = false;
    {
        gfx::ComPtr<IWICImagingFactory> factory;
        gfx::ComPtr<IWICStream> stream;
        gfx::ComPtr<IWICBitmapEncoder> encoder;
        gfx::ComPtr<IWICBitmapFrameEncode> frame;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
            SUCCEEDED(factory->CreateStream(&stream)) &&
            SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
            SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
            SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
            SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
            SUCCEEDED(frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height)))) {
            WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGR;
            if (SUCCEEDED(frame->SetPixelFormat(&fmt)) &&
                SUCCEEDED(frame->WritePixels(static_cast<UINT>(height), static_cast<UINT>(width * 4),
                                             static_cast<UINT>(width * height * 4), const_cast<BYTE*>(bgraTopDown))) &&
                SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit())) {
                ok = true;
            }
        }
    }
    if (needUninit) CoUninitialize();
    return ok;
}

}  // namespace

bool GenerateContactSheet(const MpvApi& api, HMODULE mpvModule, const std::wstring& videoPath, double duration,
                          const std::wstring& outPngPath, const std::atomic<bool>* cancel) {
    if (!api.mpv_create || videoPath.empty() || videoPath.find(L"://") != std::wstring::npos || outPngPath.empty())
        return false;

    RenderApi render;
    if (!render.Load(mpvModule)) return false;

    const ContactSheetPlan plan = PlanContactSheet(duration);
    if (plan.timestamps.empty()) return false;

    mpv_handle* h = api.mpv_create();
    if (!h) return false;

    char vf[256];
    snprintf(vf, sizeof(vf),
             "scale=w=%d:h=%d:force_original_aspect_ratio=decrease:force_divisible_by=2:flags=bicubic,"
             "pad=%d:%d:(ow-iw)/2:(oh-ih)/2:black",
             plan.tileW, plan.tileH, plan.tileW, plan.tileH);
    anim::RegisterMpvProtocol(api.module, h);

    const char* opts[][2] = {
        {"vo", "libmpv"},
        {"aid", "no"},
        {"sid", "no"},
        {"pause", "yes"},
        {"keep-open", "always"},
        {"idle", "yes"},
        {"force-window", "no"},
        {"msg-level", "all=no"},
        {"osd-level", "0"},
        {"osd-on-seek", "no"},
        {"demuxer-readahead-secs", "0"},
        {"demuxer-max-bytes", "8MiB"},
        {"demuxer-max-back-bytes", "0"},
        {"demuxer-seekable-cache", "no"},
        {"vd-lavc-skiploopfilter", "nonref"},
        {"vd-lavc-threads", "4"},
        {"hr-seek", "no"},
        {"hwdec", "no"},
        {"vf", vf},
    };
    for (const auto& kv : opts) api.mpv_set_option_string(h, kv[0], kv[1]);
    if (api.mpv_initialize(h) < 0) {
        api.mpv_terminate_destroy(h);
        return false;
    }

    mpv_render_context* ctx = nullptr;
    mpv_render_param createParams[] = {{MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_SW)},
                                       {MPV_RENDER_PARAM_INVALID, nullptr}};
    if (render.create(&ctx, h, createParams) < 0) {
        api.mpv_terminate_destroy(h);
        return false;
    }

    SheetWake wake;
    render.setUpdate(ctx, &OnRenderWake, &wake);
    api.mpv_set_wakeup_callback(h, &OnMpvWake, &wake);

    void* tileMem = _aligned_malloc(static_cast<size_t>(plan.tileW) * plan.tileH * 4, 64);
    if (!tileMem) {
        render.free(ctx);
        api.mpv_terminate_destroy(h);
        return false;
    }
    auto* tilePx = static_cast<uint8_t*>(tileMem);

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = plan.canvasW;
    bi.bmiHeader.biHeight = -plan.canvasH;  // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* canvasBits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP dib = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &canvasBits, nullptr, 0) : nullptr;
    if (!dc || !dib || !canvasBits) {
        if (dib) DeleteObject(dib);
        if (dc) DeleteDC(dc);
        _aligned_free(tileMem);
        render.free(ctx);
        api.mpv_terminate_destroy(h);
        return false;
    }
    HGDIOBJ oldBmp = SelectObject(dc, dib);

    // Dark canvas background (#141418).
    RECT fullRect{0, 0, plan.canvasW, plan.canvasH};
    HBRUSH bgBrush = CreateSolidBrush(RGB(20, 20, 24));
    FillRect(dc, &fullRect, bgBrush);
    DeleteObject(bgBrush);

    HFONT headerFont = CreateFontW(-20, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                   CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HFONT timeFont = CreateFontW(-13, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(240, 240, 244));
    HGDIOBJ oldFont = SelectObject(dc, headerFont);
    const std::wstring headerLeft = FileNameOf(videoPath);
    const std::wstring headerRight = FormatTime(duration, duration >= 3600);
    RECT headerRect{plan.margin, plan.margin, plan.canvasW - plan.margin, plan.margin + plan.headerH};
    DrawTextW(dc, headerLeft.c_str(), -1, &headerRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SetTextColor(dc, RGB(170, 172, 180));
    DrawTextW(dc, headerRight.c_str(), -1, &headerRect, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    bool ok = true;
    int renderedCount = 0;
    const std::string utf8File = WideToUtf8(anim::MpvPath(videoPath, true));
    const ULONGLONG overallDeadline = GetTickCount64() + 90000;

    for (size_t i = 0; i < plan.timestamps.size() && ok; ++i) {
        if ((cancel && cancel->load()) || GetTickCount64() > overallDeadline) {
            ok = false;
            break;
        }
        char tbuf[32];
        snprintf(tbuf, sizeof(tbuf), "%.3f", plan.timestamps[i]);
        const unsigned before = wake.updates.load(std::memory_order_acquire);
        bool startedFile = (i > 0);
        if (i == 0) {
            const std::string startOpt = std::string("start=") + tbuf;
            const char* cmd[] = {"loadfile", utf8File.c_str(), "replace", "-1", startOpt.c_str(), nullptr};
            if (api.mpv_command(h, cmd) < 0) {
                ok = false;
                break;
            }
        } else {
            const char* cmd[] = {"seek", tbuf, "absolute+keyframes", nullptr};
            if (api.mpv_command(h, cmd) < 0) continue;
        }

        bool restart = false;
        bool rendered = false;
        const ULONGLONG tileDeadline = GetTickCount64() + 8000;
        for (;;) {
            if ((cancel && cancel->load()) || GetTickCount64() > tileDeadline) break;
            for (;;) {
                mpv_event* ev = api.mpv_wait_event(h, 0);
                if (ev->event_id == MPV_EVENT_NONE) break;
                if (ev->event_id == MPV_EVENT_START_FILE) startedFile = true;
                if (ev->event_id == MPV_EVENT_PLAYBACK_RESTART) restart = true;
                if ((ev->event_id == MPV_EVENT_END_FILE && startedFile) || ev->event_id == MPV_EVENT_SHUTDOWN) {
                    ok = false;
                    break;
                }
            }
            if (!ok) break;
            if (wake.updates.load(std::memory_order_acquire) != before &&
                (render.update(ctx) & MPV_RENDER_UPDATE_FRAME)) {
                int sz[2] = {plan.tileW, plan.tileH};
                size_t stride = static_cast<size_t>(plan.tileW) * 4;
                mpv_render_param rp[] = {{MPV_RENDER_PARAM_SW_SIZE, sz},
                                         {MPV_RENDER_PARAM_SW_FORMAT, const_cast<char*>("bgr0")},
                                         {MPV_RENDER_PARAM_SW_STRIDE, &stride},
                                         {MPV_RENDER_PARAM_SW_POINTER, tilePx},
                                         {MPV_RENDER_PARAM_INVALID, nullptr}};
                if (render.render(ctx, rp) >= 0) rendered = true;
            }
            if (restart && rendered) break;
            WaitForSingleObject(wake.ev, 40);
        }
        if (!rendered) continue;
        ++renderedCount;

        const int col = static_cast<int>(i % static_cast<size_t>(plan.cols));
        const int row = static_cast<int>(i / static_cast<size_t>(plan.cols));
        const int dstX = plan.margin + col * (plan.tileW + plan.gap);
        const int dstY = plan.margin + plan.headerH + row * (plan.tileH + plan.gap);
        auto* dst = static_cast<uint8_t*>(canvasBits);
        for (int y = 0; y < plan.tileH; ++y) {
            std::memcpy(dst + (static_cast<size_t>(dstY + y) * plan.canvasW + dstX) * 4,
                        tilePx + static_cast<size_t>(y) * plan.tileW * 4, static_cast<size_t>(plan.tileW) * 4);
        }

        // Timestamp badge in bottom-right of the tile.
        const std::wstring stamp = FormatTime(plan.timestamps[i], duration >= 3600);
        SelectObject(dc, timeFont);
        RECT calc{0, 0, plan.tileW, 24};
        DrawTextW(dc, stamp.c_str(), -1, &calc, DT_CALCRECT | DT_SINGLELINE);
        const int bw = calc.right + 10;
        const int bh = calc.bottom + 4;
        RECT badge{dstX + plan.tileW - bw - 6, dstY + plan.tileH - bh - 6, dstX + plan.tileW - 6, dstY + plan.tileH - 6};
        HBRUSH badgeBrush = CreateSolidBrush(RGB(16, 16, 20));
        FillRect(dc, &badge, badgeBrush);
        DeleteObject(badgeBrush);
        SetTextColor(dc, RGB(245, 245, 248));
        DrawTextW(dc, stamp.c_str(), -1, &badge, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    GdiFlush();
    const bool saved = ok && renderedCount > 0 && SaveDibPng(outPngPath, static_cast<const uint8_t*>(canvasBits), plan.canvasW, plan.canvasH);

    SelectObject(dc, oldFont);
    if (headerFont) DeleteObject(headerFont);
    if (timeFont) DeleteObject(timeFont);
    SelectObject(dc, oldBmp);
    DeleteObject(dib);
    DeleteDC(dc);
    _aligned_free(tileMem);
    render.free(ctx);
    api.mpv_terminate_destroy(h);
    return saved;
}

namespace {

// The same file on disk, whatever the two paths look like.
bool SameFile(const std::wstring& a, const std::wstring& b) {
    auto id = [](const std::wstring& path, BY_HANDLE_FILE_INFORMATION* i) {
        HANDLE h = CreateFileW(library::LongPath(path).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        const bool ok = GetFileInformationByHandle(h, i) != FALSE;
        CloseHandle(h);
        return ok;
    };
    BY_HANDLE_FILE_INFORMATION x{}, y{};
    return id(a, &x) && id(b, &y) && x.dwVolumeSerialNumber == y.dwVolumeSerialNumber &&
           x.nFileIndexHigh == y.nFileIndexHigh && x.nFileIndexLow == y.nFileIndexLow;
}

}  // namespace

bool ExportAbClip(const MpvApi& api, const std::wstring& videoPath, double startSec, double endSec,
                  const std::wstring& outPath, const ClipSource& info, const std::atomic<bool>* cancel,
                  std::atomic<int>* percent) {
    if (!api.mpv_create || videoPath.empty() || videoPath.find(L"://") != std::wstring::npos || outPath.empty() ||
        !std::isfinite(startSec) || !std::isfinite(endSec) || endSec <= startSec + 0.1 || SameFile(videoPath, outPath))
        return false;

    mpv_handle* h = api.mpv_create();
    if (!h) return false;

    char startBuf[32], endBuf[32];
    snprintf(startBuf, sizeof(startBuf), "%.3f", std::max(0.0, startSec));
    snprintf(endBuf, sizeof(endBuf), "%.3f", endSec);

    SetQuietMpvOptions(api, h);
    anim::RegisterMpvProtocol(api.module, h);
    auto opt = [&](const char* name, const std::string& val) { api.mpv_set_option_string(h, name, val.c_str()); };
    for (const char* name : {"keep-open", "idle", "gapless-audio", "prefetch-playlist"}) opt(name, "no");
    opt("hr-seek", "yes");
    opt("start", startBuf);
    if (info.duration <= 0 || endSec < info.duration - 0.05) opt("end", endBuf);  // else to the very last packet
    const ClipFormat format = ClipFormatOf(outPath);
    if (format == ClipFormat::Copy) {
        opt("vo", "null");
        opt("ao", "null");
        opt("untimed", "yes");
        opt("stream-record", WideToUtf8(outPath));
    } else {
        // Encoding mode ("o") replaces the output drivers and writes what the planned chain produces.
        DeleteFileW(outPath.c_str());  // the person confirmed replacing it
        opt("o", WideToUtf8(outPath));
        for (const auto& [name, value] : PlanClip(format, info)) opt(name.c_str(), value);
    }

    bool ok = api.mpv_initialize(h) >= 0;
    if (ok) {
        const std::string file = WideToUtf8(anim::MpvPath(videoPath, true));
        const char* load[] = {"loadfile", file.c_str(), "replace", nullptr};
        ok = api.mpv_command(h, load) >= 0;
    }

    // Copying is fast; encoding, an HDR picture especially, runs at a fraction of real time.
    const ULONGLONG deadline = GetTickCount64() + 120000 + static_cast<ULONGLONG>((endSec - startSec) * 10000);
    while (ok) {
        const mpv_event* ev = api.mpv_wait_event(h, 0.1);
        if (ev->event_id == MPV_EVENT_END_FILE) {
            const auto* end = static_cast<const mpv_event_end_file*>(ev->data);
            ok = end && end->reason == MPV_END_FILE_REASON_EOF;
            break;
        }
        if (ev->event_id == MPV_EVENT_SHUTDOWN) ok = false;
        if ((cancel && cancel->load()) || GetTickCount64() > deadline) ok = false;
        double at = 0;
        if (percent && api.mpv_get_property(h, "time-pos", MPV_FORMAT_DOUBLE, &at) >= 0)
            *percent = std::clamp(static_cast<int>((at - startSec) / (endSec - startSec) * 100), 0, 99);
    }
    api.mpv_terminate_destroy(h);
    if (!ok) {
        DeleteFileW(outPath.c_str());
        return false;
    }
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    return GetFileAttributesExW(outPath.c_str(), GetFileExInfoStandard, &fad) &&
           (fad.nFileSizeHigh > 0 || fad.nFileSizeLow > 0);
}

}  // namespace video
