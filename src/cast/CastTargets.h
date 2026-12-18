#pragma once
// The TV's side of playing on a TV: a DLNA renderer (SOAP over HTTP) or a Chromecast (messages over TLS),
// behind one set of calls. All of them block; Session gives them a thread of their own.
#include "cast/CastData.h"

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace cast {

class Target {
public:
    virtual ~Target() = default;
    virtual bool Connect() = 0;
    virtual bool Load(const Media& m) = 0;
    virtual void Pause(bool paused) = 0;
    virtual void Seek(double seconds) = 0;
    virtual void Volume(double level) = 0;  // 0..1
    virtual void Stop() = 0;                // and let go of the TV
    virtual Status Poll() = 0;
};
std::unique_ptr<Target> MakeTarget(const Device& d);

// Talks to the TV on its own thread: the newest wish of each kind goes out (a volume slider sends many), and
// once a second the TV is asked how it goes. The PC does not fall asleep meanwhile.
class Session {
public:
    // `status` runs on the session's thread. `load`: which Load it is about, 0 before the first.
    Session(const Device& d, std::function<void(const Status&, int load)> status);
    ~Session();  // stops the TV; returns when it answered or after a few seconds

    int Load(Media m);
    void Pause(bool paused);
    void Seek(double seconds);
    void Volume(double level);

private:
    void Run();
    void Wish(const std::function<void()>& set);

    Device device_;
    std::function<void(const Status&, int)> status_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::optional<Media> load_;
    std::optional<bool> pause_;
    std::optional<double> seek_, volume_;
    int loads_ = 0;
    bool quit_ = false;
    std::thread thread_;
};

}  // namespace cast
