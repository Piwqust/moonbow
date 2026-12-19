#include "anim/WebFrames.h"

#include "core/Json.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "library/MediaTypes.h"

#include <windows.h>

#include <shlwapi.h>
#include <wincodec.h>
#include <wincrypt.h>
#include <wrl.h>

#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <utility>
#include <vector>

namespace anim {

namespace {

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

constexpr double kFps = 60;         // of an SVG: it has none of its own
constexpr int kPages = 3;           // pages drawing one animation side by side, each in a browser of its own: pages
                                    // of one browser wait for each other (28 ms a frame at 1080 x 1080 against 14)
constexpr DWORD kOpenMs = 12000;    // from opening to the first page ready, a cold browser included
constexpr UINT kTaskMessage = WM_APP + 1;

// Before the page's own scripts: their clock stands still until step() moves it, a frame at a time.
constexpr wchar_t kClock[] = LR"js((() => {
  let now = 0, id = 0, queue = new Map();
  const start = Date.now();
  performance.now = () => now;
  Date.now = () => start + now;
  window.requestAnimationFrame = f => (queue.set(++id, f), id);
  window.cancelAnimationFrame = i => queue.delete(i);
  window.moonbow = {
    scripted: () => queue.size > 0,
    step(t) {
      while (now < t) {
        now = Math.min(t, now + 1000 / 60);
        const due = [...queue.values()];
        queue.clear();
        for (const f of due) try { f(now); } catch {}
      }
    },
  };
})();)js";

// Fits the SVG to the page, stops its clock and tells its size and length in ms. Repeating animations are shown for
// as long as it takes all of them to come round together, from when the last one has begun: the loop has no seam.
constexpr char kSetUpSvg[] = R"js(document.fonts.ready.then(() => {
  const r = document.documentElement;
  if (r.localName !== 'svg') return null;
  const size = a => r.hasAttribute(a) && r[a].baseVal.unitType !== 2 ? r[a].baseVal.value : 0;
  const box = r.viewBox.baseVal;
  let w = size('width'), h = size('height');
  if (!(w > 0 && h > 0)) [w, h] = box && box.width > 0 && box.height > 0 ? [box.width, box.height] : [300, 150];
  if (!r.hasAttribute('viewBox')) r.setAttribute('viewBox', `0 0 ${w} ${h}`);
  r.setAttribute('width', '100%');
  r.setAttribute('height', '100%');
  for (const p of ['width', 'height']) r.style.setProperty(p, '100%', 'important');
  for (const p of ['max-width', 'max-height']) r.style.setProperty(p, 'none', 'important');
  r.pauseAnimations();
  const all = [];
  for (const e of document.querySelectorAll('animate,animateTransform,animateMotion,set')) {
    let start = 0, one = 0;
    try { start = e.getStartTime() * 1000; } catch { continue; }
    try { one = e.getSimpleDuration() * 1000; } catch {}
    const count = e.getAttribute('repeatCount'), until = e.getAttribute('repeatDur');
    const forever = one > 0 && (count === 'indefinite' || (until === 'indefinite' && !count));
    all.push({ start, one, end: forever ? Infinity : start + one * (parseFloat(count) || 1) });
  }
  for (const a of document.getAnimations()) {
    const running = a.playState === 'running';
    a.pause();
    if (!running || !a.effect) continue;
    const t = a.effect.getComputedTiming();
    all.push({ start: t.delay, one: t.duration * (t.direction.startsWith('alternate') ? 2 : 1), end: t.endTime });
  }
  const loops = all.filter(a => a.end === Infinity && a.one >= 1);
  const last = Math.max(0, ...all.filter(a => a.end !== Infinity).map(a => a.end));
  const begun = Math.max(0, ...loops.map(a => a.start));
  const gcd = (a, b) => b ? gcd(b, a % b) : a;
  let from = 0, length = 0;
  if (loops.length) {
    let round = 1;
    for (const a of loops) {
      const p = Math.round(a.one);
      round = round / gcd(round, p) * p;
      if (round > 30000) break;
    }
    const longest = Math.max(...loops.map(a => a.one));
    if (round > 30000) round = longest * Math.max(1, Math.round(10000 / longest));
    if (last > 0) length = Math.max(last, begun) + round;
    else [from, length] = [Math.ceil(begun / round) * round, round];
  } else if (last > 0) {
    length = last + 1000;  // the finished picture stays a moment before it starts over
  }
  const scripted = !length && moonbow.scripted();
  if (scripted) length = 10000;
  window.seek = t => {
    moonbow.step(from + t);
    r.setCurrentTime((from + t) / 1000);
    for (const a of document.getAnimations()) { a.pause(); a.currentTime = from + t; }
  };
  return { w, h, length: Math.min(length, 60000), scripted };
}))js";

// After lottie.min.js, called with the animation's JSON. Its fonts may take a moment.
constexpr char kSetUpLottie[] = R"js((data => {
  document.body.style.margin = 0;
  const box = document.body.appendChild(document.createElement('div'));
  box.style.cssText = 'width:100vw;height:100vh;overflow:hidden';
  const a = lottie.loadAnimation({ container: box, renderer: 'svg', loop: false, autoplay: false, animationData: data });
  window.seek = t => a.goToAndStop(t * data.fr / 1000, true);
  return new Promise(ready => {
    const done = () => ready({});
    if (a.isLoaded) done();
    a.addEventListener('DOMLoaded', done);
    setTimeout(done, 6000);
  });
}))js";

struct Film {
    // Set before the pages start.
    std::wstring path;
    std::string lottie;  // the animation's text; empty for an SVG
    std::mutex mutex;
    std::condition_variable changed;
    // Under the mutex.
    Info info;
    bool ready = false, failed = false, inOrder = false;
    std::vector<std::vector<BYTE>> png;  // by frame, empty until drawn
    std::vector<bool> taken;
    std::multiset<int> asked;  // frames somebody waits for
    int wanted = 0;            // the one asked for last: without any, drawn on from there

    int Next() {  // a frame nobody draws yet, -1 when there is none
        const int n = static_cast<int>(taken.size());
        auto take = [&](int at) {
            if (taken[static_cast<size_t>(at)]) return false;
            return taken[static_cast<size_t>(at)] = true, true;
        };
        if (!inOrder)
            for (const int at : asked)
                if (take(at)) return at;
        for (int i = 0; i < n; ++i)
            if (const int at = inOrder ? i : (wanted + i) % n; take(at)) return at;
        return -1;
    }
    void Fail() {
        std::lock_guard lock(mutex);
        failed = true;
        changed.notify_all();
    }
};

std::string LottieWeb() {
    HRSRC res = FindResourceW(nullptr, L"MOONBOW_LOTTIE_WEB", RT_RCDATA);
    HGLOBAL mem = res ? LoadResource(nullptr, res) : nullptr;
    const char* data = mem ? static_cast<const char*>(LockResource(mem)) : nullptr;
    return data ? std::string(data, SizeofResource(nullptr, res)) : std::string();
}

std::wstring FileUrl(const std::wstring& path) {
    wchar_t url[4096];
    DWORD n = static_cast<DWORD>(std::size(url));
    return SUCCEEDED(UrlCreateFromPathW(path.c_str(), url, &n, 0)) ? std::wstring(url, n) : std::wstring();
}

// The thread the browser lives on: WebView2 wants a message loop. Everything below Stop() runs there.
class Browser {
public:
    static Browser& Get() {
        static Browser b;
        return b;
    }

    void Draw(std::shared_ptr<Film> film) {
        std::lock_guard lock(mutex_);
        if (stopped_) return film->Fail();
        Queue([this, film] { Open(film, 0); });
        if (!thread_.joinable()) thread_ = std::thread([this] { Run(); });
    }

    void Stop() {
        {
            std::lock_guard lock(mutex_);
            stopped_ = true;
            Queue([] { PostQuitMessage(0); });
        }
        if (thread_.joinable()) thread_.join();
    }

private:
    struct Page {
        std::weak_ptr<Film> film;
        std::string setUp;
        std::wstring folder;  // the address of the SVG's folder: what the page may read
        int engine = 0;       // which browser; 0 is there first and tells the film's size and length
        int frame = -1;       // being drawn
        ComPtr<ICoreWebView2Controller> controller;
        ComPtr<ICoreWebView2> web;
    };
    using PagePtr = std::shared_ptr<Page>;
    struct Engine {
        ComPtr<ICoreWebView2Environment> env;
        std::vector<std::shared_ptr<Film>> waiting;  // until env is there
    };

    void Queue(std::function<void()> task) {  // mutex_ held
        tasks_.push_back(std::move(task));
        if (window_) PostMessageW(window_, kTaskMessage, 0, 0);
    }

    void Run() {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"MoonbowWebFrames";
        RegisterClassW(&wc);
        // Never shown: no WS_VISIBLE, no taskbar button.
        const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"", WS_POPUP, -32000,
                                            -32000, 1920, 1920, nullptr, nullptr, wc.hInstance, nullptr);
        {
            std::lock_guard lock(mutex_);
            window_ = window;
        }
        RunTasks();
        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0) {
            if (m.hwnd == window && m.message == kTaskMessage) RunTasks();
            else DispatchMessageW(&m);
        }
        for (const PagePtr& p : pages_) {
            if (const auto film = p->film.lock()) film->Fail();
            if (p->controller) p->controller->Close();
        }
        pages_.clear();
        for (Engine& e : engines_) {
            for (const auto& f : e.waiting) f->Fail();
            e = {};
        }
        DestroyWindow(window);
        if (SUCCEEDED(com)) CoUninitialize();
    }

    void RunTasks() {
        for (;;) {
            std::function<void()> task;
            {
                std::lock_guard lock(mutex_);
                if (tasks_.empty()) return;
                task = std::move(tasks_.front());
                tasks_.pop_front();
            }
            task();
        }
    }

    void Open(const std::shared_ptr<Film>& film, int engine) {
        Engine& e = engines_[static_cast<size_t>(engine)];
        if (e.env) return OpenPage(film, engine);
        e.waiting.push_back(film);
        if (e.waiting.size() > 1) return;  // the browser is on its way
        auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
        // Drawn by the CPU and not held to the screen's refresh: twice as fast to capture as from the GPU. No network.
        options->put_AdditionalBrowserArguments(L"--disable-gpu --disable-gpu-vsync --disable-frame-rate-limit "
                                                L"--host-resolver-rules=\"MAP * ~NOTFOUND\"");
        // A data folder of its own is what makes it a browser of its own.
        const std::wstring data = DataDir() + L"\\cache\\webview" + std::to_wstring(engine);
        const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
            nullptr, data.c_str(), options.Get(),
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [this, engine](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
                    Opened(engine, result, env);
                    return S_OK;
                }).Get());
        if (FAILED(hr)) Opened(engine, hr, nullptr);
    }

    void Opened(int engine, HRESULT hr, ICoreWebView2Environment* env) {
        if (FAILED(hr)) Log("animation: no WebView2 (" + std::to_string(hr) + ")");
        Engine& e = engines_[static_cast<size_t>(engine)];
        e.env = env;
        for (const auto& f : std::exchange(e.waiting, {})) {
            if (env) OpenPage(f, engine);
            else if (engine == 0) f->Fail();  // without the others the film only takes longer
        }
    }

    void OpenPage(const std::shared_ptr<Film>& film, int engine) {
        auto page = std::make_shared<Page>();
        page->film = film;
        page->engine = engine;
        if (!film->lottie.empty()) {
            page->setUp = LottieWeb() + "\n;" + kSetUpLottie + "(" + film->lottie + ")";
        } else {
            page->setUp = kSetUpSvg;
            page->folder = FileUrl(library::ParentFolder(film->path) + L"\\");
        }
        pages_.push_back(page);
        const HRESULT hr = engines_[static_cast<size_t>(engine)].env->CreateCoreWebView2Controller(
            window_, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                         [this, page](HRESULT result, ICoreWebView2Controller* c) -> HRESULT {
                             if (FAILED(result) || !c || FAILED(c->get_CoreWebView2(&page->web))) Lost(page, "no page");
                             else Load(page, c);
                             return S_OK;
                         }).Get());
        if (FAILED(hr)) Lost(page, "no page");
    }

    void Load(const PagePtr& page, ICoreWebView2Controller* c) {
        const auto film = page->film.lock();
        page->controller = c;
        if (!film) return Close(page);
        c->put_IsVisible(TRUE);
        ICoreWebView2* web = page->web.Get();
        ComPtr<ICoreWebView2Settings> settings;
        if (SUCCEEDED(web->get_Settings(&settings))) settings->put_AreDefaultScriptDialogsEnabled(FALSE);
        EventRegistrationToken token;
        // A file's script opens no windows and saves nothing.
        web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                                        [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) { return a->put_Handled(TRUE); }).Get(),
                                    &token);
        ComPtr<ICoreWebView2_4> web4;
        if (SUCCEEDED(page->web.As(&web4)))
            web4->add_DownloadStarting(Callback<ICoreWebView2DownloadStartingEventHandler>(
                                           [](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* a) { return a->put_Cancel(TRUE); }).Get(),
                                       &token);
        std::weak_ptr<Page> weak = page;  // the handlers live as long as the page's browser side does
        web->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
                                          [this, weak](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* a) -> HRESULT {
                                              if (const PagePtr p = weak.lock()) Guard(p, a);
                                              return S_OK;
                                          }).Get(),
                                      &token);
        web->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        web->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(
                                   [this, weak](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs*) -> HRESULT {
                                       if (const PagePtr p = weak.lock()) Lost(p, "the browser failed");
                                       return S_OK;
                                   }).Get(),
                               &token);
        web->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
                                         [this, weak](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* a) -> HRESULT {
                                             BOOL ok = FALSE;
                                             a->get_IsSuccess(&ok);
                                             const PagePtr p = weak.lock();
                                             if (p && !ok) Lost(p, "the file did not load");
                                             else if (p && !p->setUp.empty()) SetUp(p);
                                             return S_OK;
                                         }).Get(),
                                     &token);
        if (!film->lottie.empty()) {
            web->Navigate(L"about:blank");
            return;
        }
        web->AddScriptToExecuteOnDocumentCreated(
            kClock, Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(
                        [page, url = FileUrl(film->path)](HRESULT, LPCWSTR) { return page->web ? page->web->Navigate(url.c_str()) : S_OK; }).Get());
    }

    // The page reads its own folder and what it carries inside, nothing else on the disk or the network.
    void Guard(const PagePtr& page, ICoreWebView2WebResourceRequestedEventArgs* args) {
        ComPtr<ICoreWebView2WebResourceRequest> request;
        LPWSTR raw = nullptr;
        if (FAILED(args->get_Request(&request)) || FAILED(request->get_Uri(&raw)) || !raw) return;
        const std::wstring uri = raw;
        CoTaskMemFree(raw);
        if (uri.starts_with(L"data:") || uri.starts_with(L"blob:") || uri.starts_with(L"about:") ||
            (!page->folder.empty() && _wcsnicmp(uri.c_str(), page->folder.c_str(), page->folder.size()) == 0))
            return;
        ComPtr<ICoreWebView2WebResourceResponse> no;
        const auto& env = engines_[static_cast<size_t>(page->engine)].env;
        if (env && SUCCEEDED(env->CreateWebResourceResponse(nullptr, 403, L"Forbidden", L"", &no))) args->put_Response(no.Get());
    }

    void SetUp(const PagePtr& page) {
        const std::string script = std::exchange(page->setUp, {});
        Evaluate(page, script, [this, page](const json::Value* value) {
            const auto film = page->film.lock();
            if (!film) return Close(page);
            if (!value || !value->IsObject()) return Lost(page, "no animation in it");
            if (page->engine == 0 && film->lottie.empty()) {
                const double length = value->GetNumber("length");
                std::lock_guard lock(film->mutex);
                Info& info = film->info;
                FitSide(std::max(1.0, value->GetNumber("w")), std::max(1.0, value->GetNumber("h")), kFullSide, &info);
                info.fps = kFps;
                info.frames = std::max(1, static_cast<int>(std::lround(length / 1000 * kFps)));
                film->inOrder = value->GetBool("scripted");
            }
            int frames = 0;
            {
                std::lock_guard lock(film->mutex);
                frames = film->info.frames;
                if (page->engine == 0) {
                    film->png.resize(static_cast<size_t>(frames));
                    film->taken.resize(static_cast<size_t>(frames));
                    film->ready = true;
                    film->changed.notify_all();
                }
            }
            page->controller->put_Bounds({0, 0, film->info.w, film->info.h});
            json::Value size = json::Value::MakeObject(), color = json::Value::MakeObject(), clear = json::Value::MakeObject();
            size.Set("width", film->info.w);
            size.Set("height", film->info.h);
            size.Set("deviceScaleFactor", 1);
            size.Set("mobile", false);
            for (const char* c : {"r", "g", "b", "a"}) clear.Set(c, 0);
            color.Set("color", clear);
            Call(page, L"Emulation.setDeviceMetricsOverride", size, {});
            Call(page, L"Emulation.setDefaultBackgroundColorOverride", color, [this, page](HRESULT, LPCWSTR) { Next(page); });
            for (int i = 1; page->engine == 0 && i < std::min(kPages, frames); ++i) Open(film, i);
        });
    }

    void Next(const PagePtr& page) {
        const auto film = page->film.lock();
        int n = -1;
        double fps = 1;
        if (film) {
            std::lock_guard lock(film->mutex);
            n = film->Next();
            fps = film->info.fps;
        }
        page->frame = n;
        if (n < 0) return Close(page);  // all drawn, or nobody watches any more
        Evaluate(page, "seek(" + json::FormatNumber(n * 1000.0 / fps) + "),1", [this, page, n](const json::Value* value) {
            if (!value) return Lost(page, "a frame failed");
            json::Value how = json::Value::MakeObject();
            how.Set("format", "png");
            how.Set("optimizeForSpeed", true);
            Call(page, L"Page.captureScreenshot", how, [this, page, n](HRESULT hr, LPCWSTR reply) { Take(page, n, hr, reply); });
        });
    }

    void Take(const PagePtr& page, int n, HRESULT hr, LPCWSTR reply) {
        constexpr std::wstring_view kData = L"\"data\":\"";
        const wchar_t* from = SUCCEEDED(hr) && reply ? wcsstr(reply, kData.data()) : nullptr;
        const wchar_t* to = from ? wcschr(from += kData.size(), L'"') : nullptr;
        DWORD size = 0;
        const DWORD chars = to ? static_cast<DWORD>(to - from) : 0;
        if (!chars || !CryptStringToBinaryW(from, chars, CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr)) return Lost(page, "a frame failed");
        std::vector<BYTE> png(size);
        CryptStringToBinaryW(from, chars, CRYPT_STRING_BASE64, png.data(), &size, nullptr, nullptr);
        if (const auto film = page->film.lock()) {
            std::lock_guard lock(film->mutex);
            film->png[static_cast<size_t>(n)] = std::move(png);
            film->changed.notify_all();
        }
        Next(page);
    }

    void Lost(const PagePtr& page, const char* why) {
        if (std::find(pages_.begin(), pages_.end(), page) == pages_.end()) return;  // said already
        Log(std::string("animation: ") + why);
        // The film needs the first page, and the frame a later one was drawing.
        if (const auto film = page->film.lock(); film && (page->engine == 0 || page->frame >= 0)) film->Fail();
        Close(page);
    }

    // Later, from the message loop: WebView2 crashes when a page is closed inside one of its own callbacks.
    void Close(PagePtr page) {
        std::erase(pages_, page);
        std::lock_guard lock(mutex_);
        Queue([this, page] {
            if (page->controller) page->controller->Close();
            page->controller.Reset();
            page->web.Reset();
            // The browser's processes go with its last page.
            if (std::none_of(pages_.begin(), pages_.end(), [&](const PagePtr& p) { return p->engine == page->engine; }))
                engines_[static_cast<size_t>(page->engine)].env.Reset();
        });
    }

    void Call(const PagePtr& page, const wchar_t* method, const json::Value& params, std::function<void(HRESULT, LPCWSTR)> done) {
        if (!page->web) return;
        page->web->CallDevToolsProtocolMethod(
            method, json::ToWide(json::Serialize(params)).c_str(),
            Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>([done = std::move(done)](HRESULT hr, LPCWSTR reply) -> HRESULT {
                if (done) done(hr, reply);
                return S_OK;
            }).Get());
    }

    // `done` gets the script's value, null when it threw.
    void Evaluate(const PagePtr& page, const std::string& script, std::function<void(const json::Value*)> done) {
        json::Value params = json::Value::MakeObject();
        params.Set("expression", script);
        params.Set("returnByValue", true);
        params.Set("awaitPromise", true);
        Call(page, L"Runtime.evaluate", params, [done = std::move(done)](HRESULT hr, LPCWSTR reply) {
            const auto r = SUCCEEDED(hr) && reply ? json::Parse(json::ToUtf8(reply)) : std::nullopt;
            const json::Value* result = r && !r->Find("exceptionDetails") ? r->Find("result") : nullptr;
            if (r && !result) Log("animation: " + json::ToUtf8(reply).substr(0, 300));
            done(result ? result->Find("value") : nullptr);
        });
    }

    std::mutex mutex_;
    std::deque<std::function<void()>> tasks_;
    std::thread thread_;
    bool stopped_ = false;
    HWND window_ = nullptr;
    // The browser thread's own.
    std::array<Engine, kPages> engines_;
    std::vector<PagePtr> pages_;
};

class WebSource : public Source {
public:
    explicit WebSource(std::shared_ptr<Film> film) : film_(std::move(film)) {
        info_ = film_->info;
        if (info_.frames == 1) ShowStill();
    }

    bool Frame(int n, uint32_t* px, const std::atomic<bool>& cancel) override {
        const size_t at = std::min(static_cast<size_t>(n), film_->png.size() - 1);
        const std::vector<BYTE>* png = nullptr;
        {
            std::unique_lock lock(film_->mutex);
            film_->wanted = static_cast<int>(at);
            const auto asked = film_->asked.insert(static_cast<int>(at));
            while (film_->png[at].empty() && !cancel && !film_->failed) film_->changed.wait_for(lock, std::chrono::milliseconds(50));
            film_->asked.erase(asked);
            if (film_->png[at].empty()) return false;
            png = &film_->png[at];  // never touched again once it is there
        }
        return Decode(*png, px);
    }

private:
    bool Decode(const std::vector<BYTE>& png, uint32_t* px) {
        thread_local const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);  // mpv's own thread
        (void)com;
        if (!wic_ && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_)))) return false;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> bgra;
        UINT w = 0, h = 0;
        const UINT stride = static_cast<UINT>(info_.w) * 4;
        return SUCCEEDED(wic_->CreateStream(&stream)) &&
               SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(png.data()), static_cast<DWORD>(png.size()))) &&
               SUCCEEDED(wic_->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) &&
               SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) &&
               static_cast<int>(w) == info_.w && static_cast<int>(h) == info_.h && SUCCEEDED(wic_->CreateFormatConverter(&bgra)) &&
               SUCCEEDED(bgra->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                          WICBitmapPaletteTypeCustom)) &&
               SUCCEEDED(bgra->CopyPixels(nullptr, stride, stride * h, reinterpret_cast<BYTE*>(px)));
    }

    std::shared_ptr<Film> film_;
    ComPtr<IWICImagingFactory> wic_;
};

// Everything that shows one file (the player, the preview over its seek bar) reads the same film.
std::unique_ptr<Source> OpenFilm(const std::wstring& path, const std::string& lottie, const Info& info) {
    static std::mutex mutex;
    static std::map<std::wstring, std::weak_ptr<Film>> films;
    WIN32_FILE_ATTRIBUTE_DATA d{};
    GetFileAttributesExW(library::LongPath(path).c_str(), GetFileExInfoStandard, &d);
    const std::wstring key = library::PathKey(path) + L"|" + std::to_wstring(d.ftLastWriteTime.dwLowDateTime) + L"|" + std::to_wstring(d.nFileSizeLow);
    std::shared_ptr<Film> film;
    {
        std::lock_guard lock(mutex);
        std::erase_if(films, [](const auto& f) { return f.second.expired(); });
        film = films[key].lock();
        if (!film) {
            film = std::make_shared<Film>();
            film->path = path;
            film->lottie = lottie;
            film->info = info;
            films[key] = film;
            Browser::Get().Draw(film);
        }
    }
    std::unique_lock lock(film->mutex);
    film->changed.wait_for(lock, std::chrono::milliseconds(kOpenMs), [&] { return film->ready || film->failed; });
    if (!film->ready || film->failed) return nullptr;
    return std::make_unique<WebSource>(film);
}

}  // namespace

std::unique_ptr<Source> OpenSvgInBrowser(const std::wstring& path) { return OpenFilm(path, {}, {}); }

std::unique_ptr<Source> OpenLottieInBrowser(const std::wstring& path, const std::string& text, const Info& info) {
    return OpenFilm(path, text, info);
}

void ShutdownBrowser() { Browser::Get().Stop(); }

}  // namespace anim
