#pragma once
// The PC's side of playing on a TV: a small HTTP server that hands out one file at a time, and a converter for
// what the TV can't play. It lives only while something is cast, listens on the one address the TV can reach,
// and answers only paths with the random key the TV was given.
//
// The converter is a hidden mpv in encode mode (the graphics card's H.264 encoder where there is one) that
// writes into a pipe. The TV sets the pace: it reads as far ahead as it buffers, then the pipe is full and
// the encoder waits. A seek is a new conversion from there.
#include "cast/CastData.h"

#include <atomic>
#include <condition_variable>
#include <list>
#include <memory>
#include <mutex>
#include <thread>

struct MpvApi;

namespace cast {

struct Offer {
    std::wstring file;            // sent as it is, unless `convert`
    bool cover = false;           // not the file but the picture in its tags
    std::string mime;
    bool convert = false;
    bool video = true, hdr = false;
    double start = 0;
    std::vector<std::pair<std::string, std::string>> options;  // mpv's: the tracks to take
    std::vector<std::pair<std::string, std::string>> tracks;   // "sub-files" or "audio-files", a file beside it
};

class Server {
public:
    Server(const MpvApi& api, const std::string& address);
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    bool Ok() const { return port_ != 0; }
    // The address the TV asks for it. The two offers before it stay (a cover, what plays until the TV changes over).
    std::string Put(Offer offer);
    // A device has come for something: the way from the TV to this PC is open.
    bool Reached() const { return reached_; }

private:
    struct Client {
        uintptr_t socket;
        std::thread thread;
        std::atomic<bool> done{false};
    };
    void Accept();
    void Serve(uintptr_t socket);
    void SendFile(uintptr_t socket, const Offer& o, bool head, const std::string& range);
    void SendConverted(uintptr_t socket, const Offer& o, bool head);
    bool Convert(uintptr_t socket, const Offer& o, const char* encoder, const char* encoderOptions,
                 const std::string& filter, const std::atomic<int>& turn, int mine);

    const MpvApi& api_;
    std::string address_;
    int port_ = 0;
    uintptr_t listen_;
    std::atomic<bool> stop_{false}, reached_{false};
    std::mutex mutex_;
    std::vector<std::pair<std::string, std::shared_ptr<const Offer>>> offers_;
    std::list<Client> clients_;
    std::mutex convert_;         // one conversion at a time
    std::atomic<int> turn_{0};   // a newer one ends the one that runs
    std::thread thread_;
};

}  // namespace cast
