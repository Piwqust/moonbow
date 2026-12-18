#include "Trace.h"
#include "Util.h"
#include "app/App.h"
#include "app/CrashReport.h"
#include "app/FileAssociations.h"
#include "app/I18n.h"
#include "app/Gallery.h"
#include "app/MainWindow.h"
#include "app/StartGuard.h"
#include "audio/WorkerMain.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "gfx/Gpu.h"
#include "gfx/Text.h"
#include "net/Http.h"
#include "setup/SetupMain.h"
#include "torrent/TorrentSource.h"
#include "ui/Host.h"

#include <objbase.h>
#include <ole2.h>
#include <shellapi.h>
#include <delayimp.h>

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace {

// Every delay-loaded DLL (build.bat) is Windows' own: from System32, never from the exe's folder. A
// hook rather than SetDefaultDllDirectories here, so the player's own loads (VapourSynth, found on
// PATH) stay as they were; the setup modes restrict everything (setup/SetupMain.cpp).
FARPROC WINAPI SystemDelayLoad(unsigned event, PDelayLoadInfo info) {
    if (event != dliNotePreLoadLibrary) return nullptr;
    return reinterpret_cast<FARPROC>(LoadLibraryExA(info->szDll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32));
}

}  // namespace

extern "C" const PfnDliHook __pfnDliNotifyHook2 = SystemDelayLoad;

namespace {

std::vector<std::wstring> Arguments() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> args;
    for (int i = 1; argv && i < argc; ++i) {
        std::wstring a = argv[i];
        // A number, a version or a page name, not a file.
        const bool value = i > 1 && (wcscmp(argv[i - 1], L"--scale") == 0 || wcscmp(argv[i - 1], L"--wait-pid") == 0 ||
                                     wcscmp(argv[i - 1], L"--switch-version") == 0 ||
                                     wcscmp(argv[i - 1], L"--setup-page") == 0);
        if (!a.empty() && a[0] != L'-' && a.find(L"://") == std::wstring::npos && !value &&
            torrent::AsMagnet(a).empty()) {  // a magnet link or an info hash is no file name
            wchar_t full[MAX_PATH * 4];
            const DWORD n = GetFullPathNameW(a.c_str(), static_cast<DWORD>(std::size(full)), full, nullptr);
            if (n > 0 && n < std::size(full)) a.assign(full, n);
        }
        args.push_back(std::move(a));
    }
    LocalFree(argv);
    return args;
}

enum class Forward { NoWindow, Refused, Done };

// Moonbows on one data folder form a single-instance group. A hash of the folder, never 0.
uintptr_t InstanceGroup() {
    std::wstring dir = DataDir();
    if (!dir.empty()) CharUpperBuffW(dir.data(), static_cast<DWORD>(dir.size()));
    return static_cast<uintptr_t>(std::hash<std::wstring>{}(dir)) | 1;
}

// The main window of our group (app::kInstanceGroupProp). Matching by title alone also found
// --new-instance windows: a second window, or a test instance cloaked by --automation, where the
// files then played unseen.
HWND FindMainWindow(uintptr_t group) {
    HWND w = nullptr;
    while ((w = FindWindowExW(nullptr, w, L"MoonbowHost", nullptr)) != nullptr)
        if (!GetWindow(w, GW_OWNER) && reinterpret_cast<uintptr_t>(GetPropW(w, app::kInstanceGroupProp)) == group)
            return w;
    return nullptr;
}

// Hands the files to an already running Moonbow window.
Forward ForwardToRunningInstance(const std::vector<std::wstring>& args, uintptr_t group) {
    HWND other = FindMainWindow(group);
    if (!other) return Forward::NoWindow;
    std::wstring payload;
    for (const auto& a : args)
        payload += a + L"\n";  // App::TakeOpenOptions reads the switches
    DWORD pid = 0;
    GetWindowThreadProcessId(other, &pid);
    AllowSetForegroundWindow(pid);
    COPYDATASTRUCT cds{app::kCopyDataOpen, static_cast<DWORD>((payload.size() + 1) * sizeof(wchar_t)),
                       const_cast<wchar_t*>(payload.c_str())};
    DWORD_PTR result = 0;
    // A window that is closing answers FALSE: this process then opens the files itself.
    return SendMessageTimeoutW(other, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds), SMTO_ABORTIFHUNG, 2000,
                               &result) != 0 &&
                   result != 0
               ? Forward::Done
               : Forward::Refused;
}

// "Only allow one Moonbow window" (library.singleInstance). Read straight from the
// settings file: parsing the whole config here would cost startup time.
bool SingleInstanceDisabled() {
    const std::wstring path = DataFilePath(L"settings.json");
    if (path.empty()) return false;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    std::string text(1 << 16, ' ');
    DWORD read = 0;
    ReadFile(f, text.data(), static_cast<DWORD>(text.size()), &read, nullptr);
    CloseHandle(f);
    text.resize(read);
    const size_t at = text.find("\"library.singleInstance\"");
    if (at == std::string::npos) return false;
    const size_t value = text.find_first_not_of(" \t\r\n:", at + 24);
    return value != std::string::npos && text.compare(value, 5, "false") == 0;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    Trace("wWinMain");
    const std::vector<std::wstring> args = Arguments();
    const bool gallery = !args.empty() && args[0] == L"--gallery";
    // Developer flags: --new-instance (skip single-instance hand-off) and
    // --data-dir <dir> (settings, history... somewhere other than %APPDATA%\Moonbow).
    bool newInstance = gallery;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == L"--new-instance") newInstance = true;
        if (args[i] == L"--automation") ui::Host::SetAutomation(true);
        if (args[i] == L"--data-dir" && i + 1 < args.size()) SetDataDirForTests(args[i + 1]);
    }
    // A portable copy: "portable.txt" next to Moonbow.exe (the release zip has one) keeps the
    // settings, the library and the history in a "Data" folder beside it. --data-dir still wins.
    if (!DataDirOverridden())
        if (const std::wstring exe = ExeDir();
            !exe.empty() && GetFileAttributesW((exe + L"portable.txt").c_str()) != INVALID_FILE_ATTRIBUTES)
            SetDataDirForTests(exe + L"Data");
    // For translators: every English string of the interface (and the built-in Russian) as JSON.
    if (args.size() >= 2 && args[0] == L"--export-strings") return app::ExportStrings(args[1]) ? 0 : 1;
    // The background worker (audio/WorkerClient.h): no window, no settings, no crash dialog.
    if (!args.empty() && args[0] == L"--worker") return audio::worker::RunWorker(args);
    app::InstallCrashHandler(net::AppVersion());
    // Setup.exe (this exe with a package appended), uninstall and version switches: no player.
    if (int code = 0; setup::RunSetupMode(args, &code)) return code;
    // The setup's hooks (src/setup/Installer.cpp): file types for this user, no window.
    if (!args.empty() && args[0] == L"--register-file-types") {
        // Explorer's verb labels are written once, so in the language a first run would pick.
        app::SetLanguage(PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN ? app::Language::Russian
                                                                                    : app::Language::English);
        return app::RegisterFileAssociations() ? 0 : 1;
    }
    if (!args.empty() && args[0] == L"--unregister-file-types") return app::UnregisterFileAssociations() ? 0 : 1;
    // The installer's "default video player" tick; where Windows refuses, its Settings page.
    if (!args.empty() && args[0] == L"--set-default-player") {
        if (app::SetDefaultPlayer()) return 0;
        app::OpenDefaultAppsSettings();
        return 1;
    }
    // --scale <factor> (--automation only): lay out as if at factor x the monitor's scale;
    // 1.5 or 150 both mean 150 % on a 100 % screen.
    for (size_t i = 0; i + 1 < args.size(); ++i)
        if (args[i] == L"--scale" && ui::Host::Automation()) {
            float f = wcstof(args[i + 1].c_str(), nullptr);
            if (f > 4.0f) f /= 100.0f;
            if (f > 0) ui::Host::SetScaleOverride(f);
        }
    std::vector<std::wstring> files;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == L"--data-dir" || args[i] == L"--scale") { ++i; continue; }
        const bool option = args[i] == L"--enqueue" || args[i] == L"--fullscreen" || args[i] == L"--play-and-exit" ||
                            args[i].rfind(L"--start", 0) == 0;
        if (option || (!args[i].empty() && args[i][0] != L'-')) files.push_back(args[i]);
    }

    if (!newInstance && SingleInstanceDisabled()) newInstance = true;
    const uintptr_t group = InstanceGroup();
    // The real profile keeps the old name; a --data-dir group gets a mutex of its own.
    wchar_t mutexName[64] = L"Moonbow.SingleInstance.v2";
    if (DataDirOverridden())
        swprintf_s(mutexName, L"Moonbow.SingleInstance.v2.%016llx", static_cast<unsigned long long>(group));
    HANDLE mutex = newInstance ? nullptr : CreateMutexW(nullptr, FALSE, mutexName);
    if (!newInstance) app::g_instanceGroup = group;
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        // Explorer starts one process per file when several are opened: the first may not have
        // its window yet. Wait for it (up to ~3 s) instead of opening a window of our own.
        Forward f = ForwardToRunningInstance(files, group);
        for (int i = 0; f == Forward::NoWindow && i < 30; ++i) {
            Sleep(100);
            f = ForwardToRunningInstance(files, group);
        }
        if (f == Forward::Done) {
            CloseHandle(mutex);
            return 0;
        }
    }
    // Always, also with --new-instance: two writers on one data folder wipe each other's saves.
    if (!gallery) ClaimDataDir();
    if (!gallery) OpenLog(net::AppVersion());
    // Two starts in a row that did not get as far as a window make this one a safe start (app/StartGuard.h).
    if (!gallery) app::BeginStart(args);
    if (ui::Host::Automation())
        for (const std::wstring& a : args)
            if (a == L"--crash-test" || a == L"--crash-test-terminate") app::CrashForTest(a == L"--crash-test-terminate");

    // The GPU driver takes ~150 ms to load: start it now, alongside OLE, fonts, settings and the
    // window, instead of after the window is shown.
    if (!gallery) gfx::Gpu::Get().StartDevice();

    // OLE (STA COM + drag and drop targets).
    OleInitialize(nullptr);
    int code = 1;
    if (gfx::Gpu::Get().CreateFactories()) {
        gfx::Text::Get().SetScale(ui::Host::TextScale());
        gfx::Text::Get().InitAsync(instance);
        code = gallery ? app::RunGallery() : app::App::Get().Run(instance, files);
    }
    OleUninitialize();
    // Closing normally is not a failed start. One that gave up before a window existed (no graphics at all, the window
    // would not be made: code 1) is, and keeps its mark: two of them in a row make the next start a safe one.
    if (code == 0) app::EndStart();
    if (mutex) CloseHandle(mutex);
    Trace("close: wWinMain returns");
    Log("exit");
    CloseLog();
    return code;
}
