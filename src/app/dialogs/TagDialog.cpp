// "Edit Tags…" in the menus of songs and albums (library/TagWriter). Several songs at once: a box shows what
// they share, and only the boxes the person changes are written.
#include "app/Dialogs.h"

#include "Util.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/dialogs/DialogKit.h"
#include "app/library/LibraryCommon.h"
#include "gfx/Gpu.h"
#include "library/TagWriter.h"

#include <wincodec.h>

#include <algorithm>
#include <fstream>
#include <iterator>

namespace app {

using namespace ui;
using namespace dlg;

namespace {

std::wstring Trimmed(std::wstring s) {
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && iswspace(s[i])) ++i;
    return s.substr(i);
}

std::wstring PairText(int n, int total) {
    if (n <= 0 && total <= 0) return {};
    return (n > 0 ? std::to_wstring(n) : std::wstring()) + (total > 0 ? L"/" + std::to_wstring(total) : std::wstring());
}

// "3/12", "3", "/12" or nothing.
void ReadPair(const std::wstring& s, std::optional<int>* n, std::optional<int>* total) {
    const size_t slash = s.find(L'/');
    *n = std::clamp(_wtoi(s.substr(0, slash).c_str()), 0, 9999);
    *total = slash == std::wstring::npos ? 0 : std::clamp(_wtoi(s.c_str() + slash + 1), 0, 9999);
}

struct Field {
    const wchar_t* label;
    std::wstring (*get)(const library::TagInfo&);
    void (*set)(library::TagEdit&, const std::wstring&);
};

const Field kTitle{L"Title", [](const library::TagInfo& t) { return t.title; }, [](library::TagEdit& e, const std::wstring& s) { e.title = s; }};
const Field kArtist{L"Artist", [](const library::TagInfo& t) { return t.artist; }, [](library::TagEdit& e, const std::wstring& s) { e.artist = s; }};
const Field kAlbumArtist{L"Album artist", [](const library::TagInfo& t) { return t.albumArtist; },
                         [](library::TagEdit& e, const std::wstring& s) { e.albumArtist = s; }};
const Field kAlbum{L"Album", [](const library::TagInfo& t) { return t.album; }, [](library::TagEdit& e, const std::wstring& s) { e.album = s; }};
const Field kGenre{L"Genre", [](const library::TagInfo& t) { return t.genre; }, [](library::TagEdit& e, const std::wstring& s) { e.genre = s; }};
const Field kYear{L"Year", [](const library::TagInfo& t) { return t.year > 0 ? std::to_wstring(t.year) : std::wstring(); },
                  [](library::TagEdit& e, const std::wstring& s) { e.year = std::clamp(_wtoi(s.c_str()), 0, 9999); }};
const Field kTrack{L"Track", [](const library::TagInfo& t) { return PairText(t.track, t.trackTotal); },
                   [](library::TagEdit& e, const std::wstring& s) { ReadPair(s, &e.track, &e.trackTotal); }};
const Field kDisc{L"Disc", [](const library::TagInfo& t) { return PairText(t.disc, t.discTotal); },
                  [](library::TagEdit& e, const std::wstring& s) { ReadPair(s, &e.disc, &e.discTotal); }};

struct Shown {  // a box and what it started with
    const Field* field;
    TextBox* box;
    std::wstring start;
};

// The picked picture as a file inside a tag: small JPEG and PNG files as they are, the rest (a photo of 10 MB,
// WebP, BMP) as a JPEG of at most 1200 pixels, or an album would carry it in every song. Empty when it can't be read.
std::vector<uint8_t> CoverBytes(const std::wstring& path) {
    constexpr UINT kSide = 1200;
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> file{std::istreambuf_iterator<char>(in), {}};
    const bool jpeg = file.size() > 3 && file[0] == 0xFF && file[1] == 0xD8, png = file.size() > 8 && memcmp(file.data(), "\x89PNG", 4) == 0;
    if ((jpeg || png) && file.size() <= 1u << 20) return file;
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::vector<uint8_t> out;
    {
        gfx::ComPtr<IWICImagingFactory> wic;
        gfx::ComPtr<IWICBitmapDecoder> decoder;
        gfx::ComPtr<IWICBitmapFrameDecode> frame;
        gfx::ComPtr<IWICBitmapScaler> scaler;
        gfx::ComPtr<IWICBitmapSource> bgr;
        gfx::ComPtr<IStream> stream;
        gfx::ComPtr<IWICBitmapEncoder> encoder;
        gfx::ComPtr<IWICBitmapFrameEncode> page;
        UINT w = 0, h = 0;
        HGLOBAL mem = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
            SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
            SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h &&
            SUCCEEDED(wic->CreateBitmapScaler(&scaler))) {
            const double k = std::min(1.0, static_cast<double>(kSide) / std::max(w, h));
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

void Save(std::vector<std::wstring> paths, library::TagEdit edit, const std::wstring& picture) {
    App& app = TheApp();
    if (paths.size() > 20) lib::Toast(Tr(L"Saving the tags…"), "save");
    app.RunInBackground([paths = std::move(paths), edit = std::move(edit), picture]() mutable -> std::function<void()> {
        if (!picture.empty() && (edit.picture = CoverBytes(picture)).empty()) return [] { lib::Toast(Tr(L"This picture can't be read"), "info"); };
        size_t odd = 0, failed = 0;
        for (const std::wstring& p : paths) {
            const library::TagWrite r = library::WriteTags(p, edit);
            odd += r == library::TagWrite::Unsupported;
            failed += r == library::TagWrite::Failed;
        }
        return [odd, failed, all = paths.size(), cover = edit.cover != library::TagEdit::Cover::Keep] {
            if (cover) TheApp().images().Reload();
            if (odd + failed < all) lib::RescanLibrary();
            if (odd + failed == 0)
                lib::Toast(Tr(L"Tags saved"), "save");
            else if (all == 1)
                lib::Toast(Tr(failed ? L"Could not write the file: it is read-only or in use" : L"This file's tags can't be changed here"), "info");
            else
                lib::Toast(Fmt(Tr(L"Not changed: {0} of {1}"), {std::to_wstring(odd + failed), std::to_wstring(all)}), "info");
        };
    });
}

void Show(const std::vector<std::wstring>& paths, const std::vector<library::TagInfo>& tags) {
    MainWindow* w = TheApp().main();
    if (!w) return;
    const bool many = paths.size() > 1;
    auto frame = std::make_unique<Frame>(many ? Fmt(Tr(L"Tags of {0}"), {lib::CountSongs(static_cast<long long>(paths.size()))})
                                              : std::wstring(Tr(L"Edit Tags")),
                                         FitWidth(w, 640));
    Frame* f = frame.get();
    f->Body()->dir = Dir::Row;
    f->Body()->align = Align::Start;
    f->Body()->gap = 20;

    auto* left = f->Body()->Add<Widget>();
    left->dir = Dir::Column;
    left->align = Align::Center;
    left->gap = 8;
    auto* cover = left->Add<CoverTile>();
    cover->tooltip = Tr(L"Choose a cover");
    if (std::any_of(tags.begin(), tags.end(), [](const library::TagInfo& t) { return t.hasCover; })) {
        cover->current = paths[0];
        auto* remove = left->Add<LinkButton>(Tr(L"Remove cover"), TextStyle::Small);
        remove->onClick = [cover, remove] {
            cover->path.clear();
            cover->current.clear();
            remove->visible = false;
            remove->InvalidateLayout();
        };
    }

    auto* right = f->Body()->Add<Widget>();
    right->dir = Dir::Column;
    right->width = Length::Grow();
    right->gap = 12;
    auto boxes = std::make_shared<std::vector<Shown>>();
    auto row = [&](std::initializer_list<const Field*> fields) {
        auto* line = right->Add<Widget>();
        line->dir = Dir::Row;
        line->width = Length::Grow();
        line->gap = 12;
        for (const Field* field : fields) {
            auto* cell = line->Add<Widget>();
            cell->dir = Dir::Column;
            cell->width = Length::Grow();
            cell->gap = 5;
            cell->Add<Label>(Tr(field->label), TextStyle::Small, Tone::Secondary);
            std::wstring start = field->get(tags[0]);
            const bool same = std::all_of(tags.begin(), tags.end(), [&](const library::TagInfo& t) { return field->get(t) == start; });
            if (!same) start.clear();
            auto* box = cell->Add<TextBox>(same ? std::wstring() : std::wstring(Tr(L"Different")));
            box->width = Length::Grow();
            box->height = Length::Px(34);
            box->a11yName = Tr(field->label);
            box->SetText(start);
            boxes->push_back({field, box, std::move(start)});
        }
    };
    if (!many) row({&kTitle});
    row({&kArtist, &kAlbumArtist});
    row({&kAlbum, &kGenre});
    if (many) row({&kYear, &kDisc});
    else row({&kYear, &kTrack, &kDisc});

    f->Footer()->Add<DButton>(Tr(L"Cancel"), BtnStyle::Neutral)->onClick = [f] { f->Close(); };
    f->Footer()->Add<Spacer>();
    auto submit = [f, paths, boxes, cover, had = cover->current] {
        library::TagEdit e;
        for (const Shown& s : *boxes)
            if (const std::wstring text = Trimmed(s.box->Text()); text != s.start) s.field->set(e, text);
        if (!cover->path.empty()) {
            e.cover = library::TagEdit::Cover::Set;
        } else if (cover->current != had) {
            e.cover = library::TagEdit::Cover::Remove;
        }
        const std::wstring picture = cover->path;
        f->Close();
        if (!e.Empty()) Save(paths, std::move(e), picture);
    };
    f->Footer()->Add<DButton>(Tr(L"Save"), BtnStyle::Accent)->onClick = submit;
    f->onSubmit = submit;
    for (const Shown& s : *boxes) s.box->onSubmit = [submit](const std::wstring&) { submit(); };
    ShowFrame(w, std::move(frame), boxes->front().box);
}

}  // namespace

void ShowTagDialog(std::vector<std::wstring> paths) {
    std::erase_if(paths, [](const std::wstring& p) { return !library::WritesTags(p) || lib::IsUrl(p); });
    if (paths.empty()) return;
    TheApp().RunInBackground([paths = std::move(paths)]() -> std::function<void()> {
        std::vector<library::TagInfo> tags(paths.size());
        for (size_t i = 0; i < paths.size(); ++i) library::ReadTagsFromFile(paths[i], &tags[i]);
        return [paths, tags = std::move(tags)] { Show(paths, tags); };
    });
}

}  // namespace app
