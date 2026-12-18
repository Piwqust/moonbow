#include "cast/CastServer.h"
#include "cast/CastTargets.h"
#include "cast/CastDevices.h"  // winsock2.h stays inside the cast folder: these headers don't bring it

#include "app/Cast.h"

#include "Util.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/library/LibraryCommon.h"
#include "app/player/LiveState.h"
#include "app/player/NowPlaying.h"
#include "core/Json.h"
#include "core/Log.h"
#include "library/MediaTypes.h"
#include "ui/Controls.h"
#include "ui/Host.h"
#include "ui/Theme.h"

#include <algorithm>
#include <cmath>
#include <future>
#include <thread>

namespace app {

namespace {

using State = cast::Status::State;

constexpr ULONGLONG kPatienceMs = 4000;   // the TV's answers may lag a wish this long
constexpr ULONGLONG kFetchMs = 20000;     // a TV that hasn't come for the file by then can't reach this PC

const Track* Chosen(const wchar_t* type) {
    for (const Track& t : TheApp().player().State().tracks)
        if (t.type == type && t.selected) return &t;
    return nullptr;
}

bool FirstOfItsKind(const Track& track) {
    for (const Track& t : TheApp().player().State().tracks)
        if (t.type == track.type) return t.id == track.id;
    return true;
}

// The track by its number in a fresh mpv: files beside the video come after the video's own tracks.
void Take(cast::Offer& offer, const Track& t, const char* option, const char* files) {
    int64_t id = t.id;
    if (t.external) {
        id = 1;
        for (const Track& x : TheApp().player().State().tracks) id += x.type == t.type && !x.external;
        offer.tracks.push_back({files, WideToUtf8(library::LongPath(t.file))});
    }
    offer.options.push_back({option, std::to_string(id)});
}

}  // namespace

Cast& Cast::Get() {
    static Cast c;
    return c;
}

void Cast::Tell() {
    changed.Emit();
    Live().changed.Emit();  // the panels
}

void Cast::Look(bool on) {
    looking_ += on ? 1 : -1;
    if (on && !finder_) {
        devices_.clear();
        if (On()) devices_.push_back(device_);
        // Tests name their own devices; nothing is ever asked of the real network then.
        std::string fixed = ui::Host::Automation() ? TheApp().config().GetString("network.castDevices") : std::string();
        if (ui::Host::Automation() && fixed.empty()) fixed = "none";
        finder_ = std::make_unique<cast::Finder>(fixed, [post = TheApp().UiPoster()](const cast::Device& d) {
            post([d] {
                Cast& self = Get();
                auto& list = self.devices_;
                if (!self.finder_ || std::any_of(list.begin(), list.end(),
                                                 [&](const cast::Device& x) { return x.id == d.id; })) return;
                list.push_back(d);
                std::stable_sort(list.begin(), list.end(), [](const cast::Device& a,
                                                              const cast::Device& b) { return _wcsicmp(a.name.c_str(),
                                                                  b.name.c_str()) < 0; });
                self.Tell();
            });
        });
    } else if (looking_ <= 0 && finder_) {
        // Its end may wait for a device that is just being asked.
        TheApp().RunInBackground([f = std::shared_ptr<cast::Finder>(std::move(finder_))]() mutable -> std::function<void()> {
            f.reset();
            return [] {};
        });
    }
}

void Cast::Start(const cast::Device& d) {
    Player& p = TheApp().player();
    if (On() && device_.id == d.id) return;
    const bool moving = On();
    if (moving) Stop();
    const std::string address = [&] {
        const cast::Sockets winsock;
        return cast::LocalAddressTo(d.host);
    }();
    auto server = std::make_unique<cast::Server>(p.Api(), address);
    if (address.empty() || !server->Ok()) {
        lib::Toast(Fmt(Tr(L"Couldn't connect to “{0}”"), {d.name}), "tv");
        return;
    }
    Log("cast: to a " + std::string(d.kind == cast::Device::Kind::Dlna ? "DLNA renderer" : "Chromecast") + ", " +
        WideToUtf8(d.model));
    device_ = d;
    server_ = std::move(server);
    connected_ = shown_ = ended_ = false;
    sentSerial_ = 0;
    load_ = 0;
    wishPause_.reset();
    wishSeek_.reset();
    p.SetRemote(this);
    session_ = std::make_unique<cast::Session>(d, [post = TheApp().UiPoster(), run = ++run_](const cast::Status& s,
        int load) {
        post([s, load, run] {
            if (Cast& self = Get(); self.On() && self.run_ == run) self.OnStatus(s, load);
        });
    });
    playerConn_ = Connect(TheApp().playerChanged, [this](unsigned changes) { OnPlayer(changes); });
    liveConn_ = Connect(Live().changed, [this] { OnPlayer(0); });
    TheApp().CastChanged();
    OnPlayer(kChangeSettled);
    Tell();
}

void Cast::Stop(const std::wstring& why) {
    if (!On()) return;
    playerConn_ = {};
    liveConn_ = {};
    // The TV is told on the session's own thread, which takes a moment.
    TheApp().RunInBackground([session = std::shared_ptr<cast::Session>(std::move(session_)),
                              server = std::shared_ptr<cast::Server>(std::move(server_))]() mutable -> std::function<void()> {
        session.reset();
        server.reset();
        return [] {};
    });
    Player& p = TheApp().player();
    if (!why.empty()) {
        p.SetPause(true);
        lib::Toast(why, "tv");
        Log("cast: ended by the TV or its connection");
    }
    device_ = {};
    p.SetRemote(nullptr);
    TheApp().CastChanged();
    TheApp().OnPlayerEvents();
    Tell();
}

void Cast::Quit() {
    if (!session_ && !finder_) return;
    playerConn_ = {};
    liveConn_ = {};
    if (On()) TheApp().player().SetRemote(nullptr);
    // The TV stops; one that doesn't answer must not hold the window open.
    auto done = std::make_shared<std::promise<void>>();
    std::thread([session = std::shared_ptr<cast::Session>(std::move(session_)),
                 finder = std::shared_ptr<cast::Finder>(std::move(finder_)), done]() mutable {
        session.reset();
        finder.reset();
        done->set_value();
    }).detach();
    done->get_future().wait_for(std::chrono::seconds(2));
    server_.reset();
}

std::wstring Cast::StateText() const {
    if (!On()) return {};
    const PlayerState& s = TheApp().player().State();
    if (!connected_) return Tr(L"Connecting…");
    if (!s.fileLoaded) return Tr(L"Open a file, and it plays there");
    if (!shown_) return Tr(L"Loading…");
    return converting_ ? std::wstring(Tr(L"Converted for this device on the way")) : std::wstring();
}

std::string Cast::Tracks() const {
    const PlayerState& s = TheApp().player().State();
    std::string key;
    if (const Track* a = Chosen(L"audio")) key = "a" + std::to_string(a->id);
    if (const Track* t = Chosen(L"sub"); t && s.hasVideo && Live().V().subVisible)
        key += " s" + std::to_string(t->id) + " " + std::to_string(std::lround(Live().V().subDelay * 100));
    return key;
}

void Cast::OnPlayer(unsigned) {
    Player& p = TheApp().player();
    const PlayerState& s = p.State();
    if (!On() || !connected_) return;
    if (!s.fileLoaded || !p.InfoSettled() || !p.TracksConfirmed()) return;
    if (sentSerial_ != s.loadSerial) {
        Send(s.position, false);
    } else if (Tracks() != sentTracks_) {
        Send(s.position, false);  // another language, subtitles on or off
    }
}

void Cast::Send(double at, bool convert) {
    Player& p = TheApp().player();
    const PlayerState& s = p.State();
    const std::wstring path = p.LoadedPath();
    const bool address = path.find(L"://") != std::wstring::npos, web = path.rfind(L"http://", 0) == 0 ||
        path.rfind(L"https://", 0) == 0;
    sentSerial_ = s.loadSerial;
    sentTracks_ = Tracks();
    // A disc, a camera, a torrent: only the player itself can read them.
    if ((address && !web) || (!address && library::KindOf(path) == library::MediaKind::Other &&
                              cast::MimeOf(path).empty())) {
        Stop(Tr(L"This can't be played on a TV"));
        return;
    }
    const Track *video = s.hasVideo ? Chosen(L"video") : nullptr, *audio = Chosen(L"audio"), *subs = s.hasVideo &&
        Live().V().subVisible ? Chosen(L"sub") : nullptr;
    cast::Source source;
    source.path = path;
    if (video) source.videoCodec = video->codec, source.videoProfile = video->codecProfile;
    if (audio) source.audioCodec = audio->codec;
    source.changed = subs || (audio && !FirstOfItsKind(*audio));
    converting_ = convert || cast::NeedsConverting(source, device_);
    direct_ = web && !converting_;

    cast::Media m;
    const auto snap = TheApp().library().Current();
    m.title = lib::MediaTitle(path, snap ? snap->FindItem(path) : nullptr, CurrentTags().title);
    m.artist = CurrentTags().artist;
    m.video = s.hasVideo;
    m.converted = converting_;
    m.duration = s.duration;
    m.start = ended_ || s.eof ? 0 : std::max(0.0, m.duration > 0 ? std::min(at, m.duration - 2) : at);
    if (direct_) {
        m.url = WideToUtf8(path);
        m.mime = cast::MimeOf(path);
    } else {
        cast::Offer o;
        o.file = path;
        o.video = s.hasVideo;
        o.convert = converting_;
        if (converting_) {
            o.start = m.start;
            o.hdr = s.hdr;
            if (audio) Take(o, *audio, "aid", "audio-files");
            if (subs) {
                Take(o, *subs, "sid", "sub-files");
                // They look and come as they do here.
                for (const char* name : {"sub-delay", "sub-scale", "sub-pos", "sub-font", "sub-font-size", "sub-bold",
                                         "sub-color", "sub-outline-size",
                                         "sub-outline-color", "sub-ass-override", "sub-codepage"})
                    if (const std::string v = p.GetPropertyString(name); !v.empty()) o.options.push_back({name, v});
            }
            if (Live().V().audioDelay != 0) o.options.push_back({"audio-delay", json::FormatNumber(Live().V().audioDelay)});
            o.mime = !o.video ? "audio/mpeg" : device_.kind == cast::Device::Kind::Chromecast ? "video/x-matroska" :
                "video/mpeg";
        } else {
            o.mime = cast::MimeOf(path);
        }
        m.mime = o.mime;
        if (!o.video && !address) {
            cast::Offer cover;
            cover.file = path;
            cover.cover = true;
            cover.mime = "image/jpeg";
            m.cover = server_->Put(std::move(cover));
        }
        m.url = server_->Put(std::move(o));
    }
    base_ = converting_ ? m.start : 0;
    ended_ = shown_ = false;
    sentAt_ = GetTickCount64();
    wishSeek_ = m.start;
    wishSeekAt_ = sentAt_;
    if (s.paused) wishPause_ = true, wishPauseAt_ = 0;  // a TV begins to play by itself
    else wishPause_.reset();
    load_ = session_->Load(std::move(m));
    Log(std::string("cast: sent ") + (direct_ ? "an address" : converting_ ? "a file, converted" : "a file"));
    Tell();
}

void Cast::OnStatus(const cast::Status& st, int load) {
    App& app = TheApp();
    Player& p = app.player();
    const ULONGLONG now = GetTickCount64();
    if (st.state == State::Lost) {
        Stop(Fmt(Tr(connected_ ? L"The connection to “{0}” was lost" : L"Couldn't connect to “{0}”"), {device_.name}));
        return;
    }
    if (!connected_) {
        connected_ = true;
        Tell();
        OnPlayer(kChangeSettled);
    }
    Player::RemoteState r;
    r.position = p.State().position;
    r.paused = p.State().paused;
    if (st.volume >= 0 && now - wishVolumeAt_ > kPatienceMs) r.volume = st.volume * 100;
    if (load == load_ && load_ != 0 && !ended_) {
        switch (st.state) {
            case State::Failed:
                if (!converting_) Send(r.position, true);  // once more, in what every TV plays
                else Stop(Fmt(Tr(L"“{0}” can't play this file"), {device_.name}));
                return;
            case State::Idle:
                if (!shown_) break;
                Stop(Fmt(Tr(L"Stopped on “{0}”"), {device_.name}));
                return;
            case State::Ended:
                ended_ = r.ended = r.paused = true;
                if (p.State().duration > 0) r.position = p.State().duration;
                break;
            case State::Loading:
                r.buffering = true;
                if (!direct_ && !server_->Reached() && now - sentAt_ > kFetchMs) {
                    Stop(Tr(L"The TV can't reach this PC: allow Moonbow in Windows Firewall"));
                    return;
                }
                break;
            default: {
                if (!shown_) {
                    shown_ = true;
                    wishSeekAt_ = now;
                    Tell();
                }
                const bool paused = st.state == State::Paused;
                if (wishPause_ && *wishPause_ == paused) wishPause_.reset();
                if (wishPause_ && now - wishPauseAt_ > kPatienceMs) {
                    if (wishPauseAt_ == 0) session_->Pause(*wishPause_), wishPauseAt_ = now;
                    else wishPause_.reset();  // it has its own mind
                }
                if (!wishPause_) r.paused = paused;
                const double at = base_ + st.position;
                if (wishSeek_ && (std::abs(at - *wishSeek_) < 5 || now - wishSeekAt_ > kPatienceMs)) wishSeek_.reset();
                r.position = wishSeek_ ? *wishSeek_ : at;
                break;
            }
        }
    }
    p.ShowRemote(r);
    app.OnPlayerEvents();
}

void Cast::OnPause(bool paused) {
    if (!On()) return;  // Stop pauses the player on its way out
    if (ended_ && !paused) return TheApp().player().SeekAbsolute(0, true);  // play again
    wishPause_ = paused;
    wishPauseAt_ = GetTickCount64();
    if (shown_) session_->Pause(paused);
    else if (paused) wishPauseAt_ = 0;  // as soon as it plays
    else wishPause_.reset();
}

void Cast::OnSeek(double seconds) {
    if (!On() || !load_ || sentSerial_ != TheApp().player().State().loadSerial) return;
    if (converting_ || ended_) {  // a converted stream can't be wound: a new one from there
        ended_ = false;
        Send(seconds, converting_);
        return;
    }
    wishSeek_ = seconds;
    wishSeekAt_ = GetTickCount64();
    session_->Seek(seconds);
}

void Cast::OnVolume(double volume) {
    if (!On()) return;
    wishVolumeAt_ = GetTickCount64();
    session_->Volume(volume / 100);
}

// --- the card --------------------------------------------------------------------------------------------

namespace {

class CastCard : public ui::Widget {
public:
    CastCard() {
        using namespace ui;
        dir = Dir::Column;
        align = Align::Center;
        gap = 6;
        pad = {32, 24, 32, 24};
        id = "cast-card";
        Add<IconView>("tv", 40, Tone::Primary);
        Add<Label>(Tr(L"Playing on"), TextStyle::Small, Tone::Tertiary)->pad = {0, 8, 0, 0};
        name_ = Add<Label>(std::wstring(), TextStyle::Large, Tone::Primary);
        state_ = Add<Label>(std::wstring(), TextStyle::Body, Tone::Secondary);
        Add<Widget>()->height = Length::Px(8);
        auto* back = Add<Button>(Tr(L"Play on This PC"), ButtonKind::Secondary);
        back->onClick = [] {
            if (MainWindow* w = TheApp().main()) w->Post([] { Cast::Get().Stop(); });  // the card goes with it
        };
        conn_ = Connect(Cast::Get().changed, [this] { Sync(); });
        Sync();
    }
    void Paint(ui::Painter& p) override {
        p.Shadow(rect, 14, 24, 8, 0.45f);
        p.Fill(rect, ui::P().bgChrome, 14);
    }

private:
    void Sync() {
        name_->SetText(Cast::Get().DeviceName());
        state_->SetText(Cast::Get().StateText());
        state_->visible = !state_->Text().empty();
        InvalidateLayout();
    }
    ui::Label* name_ = nullptr;
    ui::Label* state_ = nullptr;
    ScopedConnection conn_;
};

}  // namespace

std::unique_ptr<ui::Widget> MakeCastCard() { return std::make_unique<CastCard>(); }

}  // namespace app
