#include "gfx/Picture.h"

#include "gfx/Gpu.h"

#include <wincodec.h>

#include <algorithm>
#include <fstream>
#include <iterator>

namespace gfx {

std::vector<uint8_t> SmallPicture(const std::wstring& path, unsigned side, size_t keep) {
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> file{std::istreambuf_iterator<char>(in), {}};
    const bool jpeg = file.size() > 3 && file[0] == 0xFF && file[1] == 0xD8, png = file.size() > 8 && memcmp(file.data(), "\x89PNG", 4) == 0;
    if ((jpeg || png) && file.size() <= keep) return file;
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::vector<uint8_t> out;
    {
        ComPtr<IWICImagingFactory> wic;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICBitmapScaler> scaler;
        ComPtr<IWICBitmapSource> bgr;
        ComPtr<IStream> stream;
        ComPtr<IWICBitmapEncoder> encoder;
        ComPtr<IWICBitmapFrameEncode> page;
        UINT w = 0, h = 0;
        HGLOBAL mem = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
            SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
            SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h &&
            SUCCEEDED(wic->CreateBitmapScaler(&scaler))) {
            const double k = std::min(1.0, static_cast<double>(side) / std::max(w, h));
            w = std::max(1u, static_cast<UINT>(w * k)), h = std::max(1u, static_cast<UINT>(h * k));
            if (SUCCEEDED(scaler->Initialize(frame.Get(), w, h, WICBitmapInterpolationModeFant)) &&
                SUCCEEDED(WICConvertBitmapSource(GUID_WICPixelFormat24bppBGR, scaler.Get(), &bgr)) &&
                SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) &&
                SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder)) &&
                SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(encoder->CreateNewFrame(&page, nullptr)) &&
                SUCCEEDED(page->Initialize(nullptr)) && SUCCEEDED(page->WriteSource(bgr.Get(), nullptr)) && SUCCEEDED(page->Commit()) &&
                SUCCEEDED(encoder->Commit()) && SUCCEEDED(GetHGlobalFromStream(stream.Get(), &mem))) {
                STATSTG stat{};
                if (const void* p = GlobalLock(mem); p && SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)))
                    out.assign(static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + stat.cbSize.QuadPart);
                GlobalUnlock(mem);
            }
        }
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return out;
}

Pixels ResourcePicture(const wchar_t* name) {
    Pixels out;
    HRSRC res = FindResourceW(nullptr, name, RT_RCDATA);
    HGLOBAL mem = res ? LoadResource(nullptr, res) : nullptr;
    auto* bytes = mem ? static_cast<BYTE*>(LockResource(mem)) : nullptr;
    if (!bytes) return out;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapSource> bgra;
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) ||
        FAILED(wic->CreateStream(&stream)) || FAILED(stream->InitializeFromMemory(bytes, SizeofResource(nullptr, res))) ||
        FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h)) ||
        FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, frame.Get(), &bgra)))
        return out;
    out.data.resize(static_cast<size_t>(w) * h * 4);
    if (FAILED(bgra->CopyPixels(nullptr, w * 4, static_cast<UINT>(out.data.size()), out.data.data()))) return {};
    out.w = w;
    out.h = h;
    return out;
}

}  // namespace gfx
