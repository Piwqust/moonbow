#pragma once
// Playing on a TV: the list of TVs in the network and the session with one of them (src/cast talks to it).
// The player stays the remote control. While a TV plays, Player sends it the pauses, seeks and volume
// (Player::Remote), the window shows the TV's position, and the queue, history and media keys work as always.
//
// The TV gets the file as it is where it can play it. It is converted on the way when it can't, when another
// sound track is chosen, or when subtitles are on (they become part of the picture).
#include "Player.h"
#include "app/Signal.h"
#include "cast/CastData.h"

#include <windows.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ui {
class Widget;
}

namespace cast {
class Finder;
class Server;
class Session;
}

namespace app {

class Cast final : public Player::Remote {
public:
    static Cast& Get();

    bool On() const { return session_ != nullptr; }
    const std::wstring& DeviceName() const { return device_.name; }
    const std::string& DeviceId() const { return device_.id; }
    std::wstring StateText() const;  // "Connecting…", "Converted for the TV", empty while all is plain

    // A list of devices is on screen: the network is asked while at least one is.
    void Look(bool on);
    const std::vector<cast::Device>& Devices() const { return devices_; }

    void Start(const cast::Device& d);
    // Back to this PC, from where the TV was. `why`: said in a toast, and playback waits paused.
    void Stop(const std::wstring& why = {});
    void Quit();  // the app closes: the TV stops too

    Signal<> changed;  // the devices, the device in use, what it is doing

    void OnPause(bool paused) override;
    void OnSeek(double seconds) override;
    void OnVolume(double volume) override;

private:
    Cast() = default;
    void OnPlayer(unsigned changes);
    void OnStatus(const cast::Status& s, int load);
    void Send(double at, bool convert);
    std::string Tracks() const;  // what is chosen to be heard and read; another answer means: send again
    void Tell();

    std::vector<cast::Device> devices_;
    std::unique_ptr<cast::Finder> finder_;
    int looking_ = 0;

    cast::Device device_;
    std::unique_ptr<cast::Server> server_;
    std::unique_ptr<cast::Session> session_;
    uint64_t run_ = 0;  // of this session: what an older one still says is dropped
    ScopedConnection playerConn_, liveConn_;

    uint64_t sentSerial_ = 0;  // the Player's load the TV has
    std::string sentTracks_;
    int load_ = 0;             // Session::Load's number for it
    bool converting_ = false, direct_ = false;  // direct_: the TV fetches the address itself
    bool connected_ = false, shown_ = false, ended_ = false;
    double base_ = 0;          // where a converted stream began
    ULONGLONG sentAt_ = 0;
    // What the person asked for and the TV hasn't done yet: its answers of a second ago don't undo it.
    std::optional<bool> wishPause_;
    ULONGLONG wishPauseAt_ = 0, wishSeekAt_ = 0, wishVolumeAt_ = 0;
    std::optional<double> wishSeek_;
};

// The card over the picture while a TV plays: its name, what it does, and the way back.
std::unique_ptr<ui::Widget> MakeCastCard();

}  // namespace app
