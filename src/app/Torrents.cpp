#include "app/Torrents.h"

#include "Util.h"
#include "app/App.h"
#include "app/Dialogs.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/dialogs/DialogKit.h"
#include "app/library/LibraryCommon.h"
#include "core/Config.h"
#include "core/Paths.h"
#include "library/History.h"
#include "library/MediaTypes.h"
#include "net/Http.h"
#include "net/Online.h"
#include "torrent/TorrentEngine.h"
#include "ui/Controls.h"
#include "ui/Host.h"

#include <algorithm>
#include <memory>

namespace app::torrents {

using namespace ui;
using torrent::Engine;
using torrent::Entry;
using torrent::File;

namespace {

HWND g_notify = nullptr;
constexpr int kBlockedSeconds = 25;

int64_t MemoryBytes() {
    const int megabytes = _wtoi(TheApp().config().GetWString("network.torrentMemory").c_str());
    return static_cast<int64_t>(megabytes > 0 ? megabytes : 512) << 20;
}

int UploadLimit() { return _wtoi(TheApp().config().GetWString("network.torrentUpload").c_str()) * 1024; }

std::string Proxy() { return TheApp().config().GetString("network.torrentProxy"); }

// The engine keeps torrents offline then, rather than connect without the proxy (torrent::ParseProxy).
bool BadProxy() { return torrent::ParseProxy(Proxy()).kind == torrent::ProxyKind::Invalid; }
constexpr const wchar_t* kBadProxy = L"The torrent proxy isn't a SOCKS5 address like 127.0.0.1:1080, so torrents "
                                     L"stay offline. Fix it in Settings › Network.";

// --automation instances stay on 127.0.0.1 unless a test asks for the real network, and then they
// open no listening TCP port (no Windows Firewall prompt over the owner's work).
torrent::Network NetworkFor() {
    if (!Host::Automation()) return torrent::Network::Full;
    wchar_t value[16];
    const bool outgoing = GetEnvironmentVariableW(L"MOONBOW_TORRENT_NET", value, 16) && wcscmp(value, L"outgoing") == 0;
    return outgoing ? torrent::Network::Outgoing : torrent::Network::Loopback;
}

void Say(const wchar_t* text, int ms = 4000) { ShowToast(TheApp().main(), Tr(text), "torrent", ms); }

const wchar_t* AddError(const std::wstring& code) {
    if (code == L"file") return L"This .torrent file can't be read";
    if (code == L"link") return L"This is not a magnet link";
    return L"The torrent couldn't be added";
}

// The index in `playable` to start at when none was asked for: the file played last, or the one
// after it when that was watched to the end.
size_t Resume(const Entry& entry, const std::vector<File>& playable) {
    for (size_t i = 0; i < playable.size(); ++i) {
        if (playable[i].index != entry.lastFile) continue;
        const std::wstring url = torrent::StreamUrl(entry.hash, playable[i].index, playable[i].path);
        const library::HistoryEntry* h = TheApp().history().Find(url);
        return h && h->Progress() >= 0.95 && i + 1 < playable.size() ? i + 1 : i;
    }
    return 0;
}

// --- waiting for the file list ---------------------------------------------------------------

// The body of "Opening torrent": follows the engine until the metadata is there. The torrent stays
// online while it lives; closing the dialog before that forgets a torrent added just for it.
class WaitBody : public Widget {
public:
    WaitBody(MainWindow* window, dlg::Frame* frame, std::string hash, bool added)
        : window_(window), frame_(frame), hash_(std::move(hash)), added_(added), since_(GetTickCount64()) {
        dir = Dir::Column;
        gap = 8;
        width = Length::Grow();
        const std::optional<Entry> entry = Engine::Get().Find(hash_);
        const std::wstring name = entry && !entry->name.empty() ? entry->name : Utf8ToWide(hash_);
        auto* title = Add<Label>(name, TextStyle::BodyStrong, Tone::Primary);
        title->width = Length::Grow();
        title->wrap = true;
        title->maxLines = 2;
        status_ = Add<Label>(L"", TextStyle::Body, Tone::Secondary);
        status_->width = Length::Grow();
        status_->wrap = true;
        auto* note = Add<Label>(Tr(L"Then it plays, or a season shows its episodes. Nothing is saved to your drive."), TextStyle::Small,
                                Tone::Tertiary);
        note->width = Length::Grow();
        note->wrap = true;
        Engine::Get().Hold(hash_, true);
        Update();
        timer_ = window_->StartTimer(500, [this] { Update(); }, true);
    }

    ~WaitBody() override {
        *alive_ = false;
        window_->CancelTimer(timer_);
        Engine::Get().Hold(hash_, false);
        if (!found_ && added_)
            if (const auto entry = Engine::Get().Find(hash_); entry && !entry->HasMetadata())
                Engine::Get().Remove(hash_);
    }

private:
    void Update() {
        if (found_) return;
        const std::optional<Entry> entry = Engine::Get().Find(hash_);
        if (entry && entry->HasMetadata()) {
            found_ = true;
            // Posted: closing the dialog destroys this widget, which runs this timer.
            window_->Post([alive = alive_, frame = frame_, hash = hash_] {
                if (!*alive) return;  // closed in the meantime
                // Play() holds nothing: opening the stream keeps the torrent online.
                frame->Close();
                Show(hash);
            });
            return;
        }
        const torrent::Status s = Engine::Get().StatusOf(hash_);
        std::wstring text;
        // A broken proxy took (or kept) the torrent offline: once it is fixed, ask for it again.
        const bool broken = BadProxy();
        if (!broken && broken_) Engine::Get().Hold(hash_, true);
        broken_ = broken;
        if (broken)
            text = Tr(kBadProxy);
        else if (!s.error.empty())
            text = s.error;
        else if (s.peers > 0)
            text = Fmt(Tr(L"Getting the list of files · peers: {0}"), {std::to_wstring(s.peers)});
        else if (GetTickCount64() - since_ > 45000)
            text = Tr(L"Nobody who shares it has answered yet. The torrent may be dead, or your provider blocks "
                      L"torrents: then set a proxy in Settings › Network.");
        else if (s.known > 0)
            text = Fmt(Tr(L"Connecting · peers found: {0}"), {std::to_wstring(s.known)});
        else
            text = Tr(L"Looking for people who share it…");
        status_->SetText(text);
    }

    MainWindow* window_;
    dlg::Frame* frame_;
    std::string hash_;
    bool added_;
    bool found_ = false;
    bool broken_ = false;  // the last look found a broken proxy
    uint64_t since_;
    UINT_PTR timer_ = 0;
    Label* status_ = nullptr;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

void ShowWaiting(const std::string& hash, bool added) {
    MainWindow* w = TheApp().main();
    if (!w) return;
    auto frame = std::make_unique<dlg::Frame>(Tr(L"Opening torrent"), dlg::FitWidth(w, 560));
    dlg::Frame* f = frame.get();
    f->Body()->Add<WaitBody>(w, f, hash, added);
    f->Footer()->Add<Spacer>();
    auto* cancel = f->Footer()->Add<dlg::DButton>(Tr(L"Cancel"), dlg::BtnStyle::Neutral);
    cancel->onClick = [f] { f->Close(); };
    dlg::ShowFrame(w, std::move(frame), cancel);
}

// Adds one input; empty when it can't be added (with a toast saying why). `added`: it was new.
std::string AddOne(const std::wstring& input, bool* added) {
    const size_t before = Engine::Get().Entries().size();
    std::string hash;
    std::wstring error;
    if (!Engine::Get().Add(input, &hash, &error)) {
        Say(AddError(error));
        return {};
    }
    if (added) *added = Engine::Get().Entries().size() > before;
    return hash;
}

// A torrent came although Torrents are switched off (core/Parts.h): says so and offers to turn them on and go on.
bool OfferPart(std::function<void()> then) {
    if (Has(parts::Torrents)) return false;
    lib::Toast(Tr(L"Torrents are switched off"), "torrent", Tr(L"Turn on"), [then = std::move(then)] {
        TheApp().config().SetBool(parts::kKeys[parts::Torrents], true);
        TheApp().main()->Post(then);  // after App::SyncParts, posted by the line above, has started the engine
    });
    return true;
}

}  // namespace

void Start() {
    torrent::Options options;
    options.dir = DataFilePath(L"torrents");
    options.memoryBytes = MemoryBytes();
    options.uploadLimit = UploadLimit();
    options.network = NetworkFor();
    options.proxy = Proxy();
    options.userAgent = WideToUtf8(net::UserAgent());
    Engine::Get().Start(std::move(options));
    g_notify = TheApp().main()->Hwnd();
    Engine::Get().SetOnChange([window = g_notify] { PostMessageW(window, kTorrentMessage, 0, 0); });
}

void ApplySettings() {
    if (!Has(parts::Torrents)) return;
    Engine::Get().SetLimits(MemoryBytes(), UploadLimit());
    if (Engine::Get().SetProxy(Proxy())) Say(kBadProxy, 8000);
}

void Reload() {
    if (Has(parts::Torrents)) Engine::Get().Reload();
}

void Shutdown() { Engine::Get().Shutdown(); }

void OnEngineChanged() { TheApp().libraryChanged.Emit(); }

bool Any(const std::vector<std::wstring>& inputs) {
    return std::any_of(inputs.begin(), inputs.end(), [](const std::wstring& s) { return torrent::IsTorrentInput(s); });
}

void AddOnly(const std::vector<std::wstring>& inputs) {
    if (OfferPart([inputs] { AddOnly(inputs); })) return;
    int count = 0;
    for (const std::wstring& input : inputs)
        if (torrent::IsTorrentInput(input) && !AddOne(input, nullptr).empty()) ++count;
    if (count > 0)
        lib::Toast(Fmt(Tr(L"Added to Torrents: {0}"), {std::to_wstring(count)}), "torrent", Tr(L"Show"), [] {
            TheApp().ShowPlayer(false);
            TheApp().Navigate(Route{Section::Torrents, {}});
        });
}

void Open(const std::vector<std::wstring>& inputs) {
    std::vector<std::wstring> torrents;
    for (const std::wstring& input : inputs)
        if (torrent::IsTorrentInput(input)) torrents.push_back(input);
    if (torrents.empty() || OfferPart([inputs] { Open(inputs); })) return;
    bool added = false;
    const std::string hash = AddOne(torrents.front(), &added);
    if (torrents.size() > 1) AddOnly({torrents.begin() + 1, torrents.end()});
    if (hash.empty()) return;
    const std::optional<Entry> entry = Engine::Get().Find(hash);
    if (entry && entry->HasMetadata())
        Show(hash);
    else
        ShowWaiting(hash, added);
}

void Play(const std::string& hash, int file) {
    const std::optional<Entry> entry = Engine::Get().Find(hash);
    if (!entry) return;
    if (!entry->HasMetadata()) {
        ShowWaiting(hash, false);
        return;
    }
    const std::vector<File> playable = torrent::PlayableFiles(*entry);
    if (playable.empty()) {
        Say(L"This torrent has no video or music in it");
        return;
    }
    if (BadProxy()) {
        Say(kBadProxy, 8000);
        return;
    }
    size_t start = Resume(*entry, playable);
    std::vector<QueueItem> items;
    for (size_t i = 0; i < playable.size(); ++i) {
        if (playable[i].index == file) start = i;
        const std::wstring url = torrent::StreamUrl(hash, playable[i].index, playable[i].path);
        items.push_back({url, Title(url), 0});
    }
    TheApp().PlayQueueItems(std::move(items), static_cast<int>(start), entry->name);
}

bool PlayUrl(const std::wstring& url) {
    std::string hash;
    int file = 0;
    if (!torrent::ParseStreamUrl(url, &hash, &file)) return false;
    const std::optional<Entry> entry = Engine::Get().Find(hash);
    if (!entry || !entry->Find(file)) return false;
    Play(hash, file);
    return true;
}

void ShowAddDialog() {
    MainWindow* w = TheApp().main();
    if (!w) return;
    // A link already in the clipboard fills the field: one Enter and it plays.
    std::wstring prefill;
    if (!Host::Automation()) prefill = torrent::AsMagnet(dlg::ClipboardText(w->Hwnd()));
    lib::ShowTextPrompt(
        Tr(L"Add torrent"), Tr(L"Magnet link or info hash"), prefill, Tr(L"Play"),
        [](const std::wstring& text) {
            if (torrent::IsTorrentInput(text))
                Open({text});
            else
                Say(L"This is not a magnet link");
        },
        L"magnet:?xt=urn:btih:…");
}

void OpenFiles() {
    MainWindow* w = TheApp().main();
    if (!w) return;
    const std::vector<std::wstring> files =
        dlg::PickFiles(w->Hwnd(), true, {{Tr(L"Torrent files"), L"*.torrent"}});
    if (!files.empty()) Open(files);
}

void PasteFromClipboard() {
    MainWindow* w = TheApp().main();
    if (!w || Host::Automation()) return;  // test runs never read the clipboard
    const std::wstring text = dlg::ClipboardText(w->Hwnd());
    if (text.size() > 8192) return;
    if (!torrent::AsMagnet(text).empty())
        Open({text});
    else if (text.find(L"://") != std::wstring::npos)
        ShowNetworkStreamDialog();
}

std::wstring Title(const std::wstring& url) {
    const std::wstring stem = library::StemOf(torrent::StreamFileName(url));
    const std::wstring episode = library::EpisodeLabel(stem);
    // "S04E01 · Living the Dream" once TVmaze or TMDB knows the episode.
    if (!episode.empty())
        if (const net::online::MediaMeta* m = net::online::Meta(url);
            m && m->state == net::online::MediaMeta::State::Matched && m->tv && !m->episodeTitle.empty())
            return episode.substr(0, episode.find(L" · ")) + L" · " + m->episodeTitle;
    return episode.empty() ? stem : episode;
}

void Show(const std::string& hash) {
    const std::optional<Entry> entry = Engine::Get().Find(hash);
    if (!entry || !entry->HasMetadata() || torrent::PlayableFiles(*entry).size() <= 1) return Play(hash);
    TheApp().ShowPlayer(false);
    TheApp().Navigate(Route{Section::Torrents, Utf8ToWide(hash)});
}

std::wstring NameOf(const std::wstring& url) {
    std::string hash;
    if (!torrent::ParseStreamUrl(url, &hash, nullptr)) return {};
    const std::optional<Entry> entry = Engine::Get().Find(hash);
    return entry ? entry->name : std::wstring();
}

void OnFileLoaded(const std::wstring& url) {
    std::string hash;
    int index = 0;
    if (!torrent::ParseStreamUrl(url, &hash, &index)) return;
    Engine::Get().SetLastFile(hash, index);
    const std::optional<Entry> entry = Engine::Get().Find(hash);
    const File* video = entry ? entry->Find(index) : nullptr;
    if (!video) return;
    // Separate dubs (common next to a video) join the audio menu once it plays: opening each one
    // before the start would delay it. The subtitles came with the file (Player::LoadfileOptions).
    // "auto": offered without overriding what mpv or the user chose.
    for (const File& f : torrent::CompanionFiles(*entry, *video, false))
        TheApp().player().Command({"audio-add", WideToUtf8(torrent::StreamUrl(hash, f.index, f.path)), "auto",
                                   WideToUtf8(library::FileNameOf(f.path))});
}

std::wstring StatusLine(const std::wstring& url, double duration) {
    std::string hash;
    int index = 0;
    if (!torrent::ParseStreamUrl(url, &hash, &index)) return {};
    if (BadProxy()) return Tr(kBadProxy);
    const torrent::Status s = Engine::Get().StatusOf(hash);
    if (!s.online) return {};
    if (!s.error.empty()) return s.error;
    // Peers found and connected, and not one byte for long: what a provider that cuts BitTorrent does.
    if (s.downloaded == 0 && s.known > 0 && s.activeSeconds >= kBlockedSeconds)
        return Tr(L"Peers don't send anything: your provider may block torrents. Set a proxy in Settings › Network.");
    if (s.peers == 0) return Tr(L"Looking for people who share it…");
    std::wstring line = Fmt(Tr(L"Peers: {0} · {1}/s"),
                            {std::to_wstring(s.peers), dlg::FormatBytes(static_cast<double>(s.downRate))});
    // Slower than the video plays: it will stop again, and this says why.
    const std::optional<Entry> entry = Engine::Get().Find(hash);
    const File* f = entry ? entry->Find(index) : nullptr;
    if (f && duration > 0) {
        const double need = static_cast<double>(f->size) / duration;
        if (static_cast<double>(s.downRate) < need * 0.9)
            line += L" · " + Fmt(Tr(L"needs {0}/s"), {dlg::FormatBytes(need)});
    }
    return line;
}

}  // namespace app::torrents
