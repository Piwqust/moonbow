#include "app/SettingsActions.h"
#include "ui/Host.h"

#include "app/App.h"
#include "app/FileAssociations.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/library/LibraryCommon.h"
#include "app/player/ControlBar.h"
#include "app/player/LiveState.h"
#include "core/Json.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "net/Online.h"
#include "ui/Controls.h"

#include <shellapi.h>
#include <shobjidl.h>

namespace app {

namespace {

std::wstring PickProfileJson(HWND owner, bool save) {
    gfx::ComPtr<IFileDialog> dlg;
    if (FAILED(ui::Host::CoCreateDialog(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_PPV_ARGS(&dlg))))
        return {};
    const std::wstring name = Tr(L"Moonbow profile (.json)");
    const COMDLG_FILTERSPEC types[] = {{name.c_str(), L"*.json"}};
    dlg->SetFileTypes(1, types);
    dlg->SetDefaultExtension(L"json");
    FILEOPENDIALOGOPTIONS opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | (save ? FOS_OVERWRITEPROMPT : FOS_FILEMUSTEXIST));
    if (save) dlg->SetFileName(L"Moonbow settings.json");
    if (FAILED(dlg->Show(owner))) return {};
    gfx::ComPtr<IShellItem> item;
    PWSTR path = nullptr;
    std::wstring out;
    if (SUCCEEDED(dlg->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        out = path;
        CoTaskMemFree(path);
    }
    return out;
}

}  // namespace

bool RunSettingsAction(const std::string& action) {
    App& app = TheApp();
    auto toast = [&](const wchar_t* text, const char* icon) {
        for (ui::Host* h : ui::Host::All())
            if (h->IsActive()) {
                ui::ShowToast(h, Tr(text), icon);
                return;
            }
        if (app.main()) ui::ShowToast(app.main(), Tr(text), icon);
    };
    if (action == "clear-history") {
        lib::ClearHistory();
        toast(L"History cleared", "recent");
        return true;
    }
    if (action == "clear-online-data") {
        net::online::ClearAll();
        toast(L"Online data cleared", "privacy");
        return true;
    }
    if (action == "reset-picture") {
        Player& p = app.player();
        p.SetProperty("video-pan-x", 0.0);
        p.SetProperty("video-pan-y", 0.0);
        p.SetProperty("video-rotate", std::string("0"));
        // Through LiveState: it owns zoom, aspect, flip and the colour effects, and remembers
        // them per file, so setting mpv directly left its copies stale.
        LiveState& live = Live();
        live.flip = 0;          // applied with the colour effects below
        live.ResetPicture();    // brightness... hue, negate, grayscale
        live.SetZoomMode("fit");  // video-zoom 0, video-unscaled no
        live.SetAspect("auto");
        toast(L"Picture reset", "video");
        return true;
    }
    if (action == "open-logs-folder") {
        ui::Host::ShellOpen(nullptr, L"open", LogDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return true;
    }
    if (action == "open-scripts-folder" || action == "open-data-folder" || action == "open-shaders-folder") {
        std::wstring dir = DataDir();
        if (action != "open-data-folder") {
            dir += action == "open-scripts-folder" ? L"\\scripts" : L"\\shaders";
            CreateDirectoryW(dir.c_str(), nullptr);
        }
        ui::Host::ShellOpen(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return true;
    }
    if (action == "file-associations") {
        // Background test instances never touch the registry.
        if (ui::Host::Automation()) {
            toast(L"Couldn't register file types", "info");
            return true;
        }
        if (!RegisterFileAssociations()) {
            toast(L"Couldn't register file types", "info");
        } else if (SetDefaultPlayer()) {
            toast(L"Moonbow is now the default video player", "check_selected");
        } else {
            OpenDefaultAppsSettings();
            toast(L"Moonbow is registered. Pick it in Default apps.", "check_selected");
        }
        return true;
    }
    if (action == "torrent-associations") {
        if (ui::Host::Automation()) {
            toast(L"Couldn't register torrent associations", "info");
            return true;
        }
        if (RegisterTorrentAssociations())
            toast(L"Registered for .torrent and magnet links", "check_selected");
        else
            toast(L"Couldn't register torrent associations", "info");
        return true;
    }
    if (action == "web-remote-show") {
        ShowWebRemoteDialog();
        return true;
    }
    if (action == "rescan-library") {
        lib::RescanLibrary();
        toast(L"Rescanning the library…", "refresh");
        return true;
    }
    if (action == "export-profile") {
        if (ui::Host::Automation()) return true;
        ui::Host* owner = nullptr;
        for (ui::Host* h : ui::Host::All())
            if (h->IsActive()) owner = h;
        if (!owner) owner = app.main();
        const std::wstring path = PickProfileJson(owner ? owner->Hwnd() : nullptr, true);
        if (path.empty()) return true;
        json::Value doc = app.config().ExportProfileJson();
        const std::string layout = app.UiValue("controls.layout");
        if (!layout.empty()) doc.Set("controlLayout", layout);
        if (json::WriteFileAtomic(path, json::Serialize(doc, true)))
            toast(L"Settings exported", "check_selected");
        else
            toast(L"Couldn't export settings", "info");
        return true;
    }
    if (action == "import-profile") {
        if (ui::Host::Automation()) return true;
        ui::Host* owner = nullptr;
        for (ui::Host* h : ui::Host::All())
            if (h->IsActive()) owner = h;
        if (!owner) owner = app.main();
        const std::wstring path = PickProfileJson(owner ? owner->Hwnd() : nullptr, false);
        if (path.empty()) return true;
        std::string text;
        const std::optional<json::Value> doc = json::ReadFileUtf8(path, &text) ? json::Parse(text) : std::nullopt;
        if (!doc || !app.config().ImportProfileJson(*doc)) {
            toast(L"Couldn't import settings", "info");
            return true;
        }
        if (const json::Value* layout = doc->Find("controlLayout"); layout && layout->IsString() && !layout->AsString().empty())
            SetControlLayout(ControlLayout::Parse(layout->AsString()));
        app.config().Flush();
        app.FlushStores(false);
        toast(L"Settings imported", "check_selected");
        return true;
    }
    return false;
}

}  // namespace app
