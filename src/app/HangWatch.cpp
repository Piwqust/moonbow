#include "app/HangWatch.h"

#include "app/CrashReport.h"
#include "app/Stability.h"
#include "core/Log.h"
#include "ui/Host.h"

#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

namespace app {

namespace {

constexpr DWORD kIntervalMs = 10000;
constexpr DWORD kProbeMs = 4000;

class Watch {
public:
    Watch(HWND window, DWORD intervalMs, DWORD probeMs)
        : window_(window), intervalMs_(intervalMs), probeMs_(probeMs), quit_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
          thread_([this] { Run(); }) {}
    ~Watch() {
        SetEvent(quit_);
        if (thread_.joinable()) thread_.join();
        CloseHandle(quit_);
    }
    Watch(const Watch&) = delete;
    Watch& operator=(const Watch&) = delete;

private:
    void Run() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        const DWORD uiThread = GetWindowThreadProcessId(window_, nullptr);  // the return value is the thread
        stability::HangDetector detector;
        ULONGLONG firstMiss = 0, hungAt = 0;
        DWORD wait = intervalMs_;
        while (WaitForSingleObject(quit_, wait) == WAIT_TIMEOUT) {
            if (!IsWindow(window_)) break;
            const ULONGLONG asked = GetTickCount64();
            DWORD_PTR ignored = 0;
            const bool answered = SendMessageTimeoutW(window_, WM_NULL, 0, 0, SMTO_BLOCK, probeMs_, &ignored) != 0;
            if (!answered && !detector.Missing()) firstMiss = asked;
            switch (detector.Feed(answered)) {
                case stability::HangDetector::Event::Hung: {
                    hungAt = GetTickCount64();
                    const double seconds = static_cast<double>(hungAt - firstMiss) / 1000.0;
                    Log("hang: the window has not answered for " + std::to_string(static_cast<int>(seconds)) +
                        " s, writing a report");
                    WriteHangReport(seconds, uiThread);
                    break;
                }
                case stability::HangDetector::Event::Recovered:
                    Log("hang: the window answered again after " +
                        std::to_string(static_cast<int>((GetTickCount64() - firstMiss) / 1000)) + " s");
                    ClearHangMarker();
                    break;
                case stability::HangDetector::Event::None: break;
            }
            wait = detector.Missing() ? 0 : intervalMs_;
        }
    }

    const HWND window_;
    const DWORD intervalMs_, probeMs_;
    HANDLE quit_;
    std::thread thread_;  // last: it starts running the moment it is built
};

std::unique_ptr<Watch> g_watch;

}  // namespace

void StartHangWatch(HWND window) {
    if (g_watch || !window) return;
    DWORD interval = kIntervalMs, probe = kProbeMs;
    if (ui::Host::Automation()) {
        wchar_t text[64];
        unsigned a = 0, b = 0;
        if (GetEnvironmentVariableW(L"MOONBOW_TEST_HANGWATCH", text, 64) > 0 && swscanf_s(text, L"%u,%u", &a, &b) == 2 &&
            a >= 100 && b >= 100)
            interval = a, probe = b;
    }
    g_watch = std::make_unique<Watch>(window, interval, probe);
}

void StopHangWatch() {
    g_watch.reset();
}

}  // namespace app
