#pragma once
// Finding the TVs and speakers of the home network: DLNA renderers (SSDP) and Chromecasts (mDNS). Asks by
// multicast from every network card and listens for the answers, only while a list of devices is on screen.
#include "cast/CastData.h"

#include <atomic>
#include <functional>
#include <memory>
#include <thread>

namespace cast {

class Finder {
public:
    // `found` runs on the finder's thread, once for each device.
    // `fixed` ("dlna=http://127.0.0.1:1/d.xml;cast=127.0.0.1:2;…", tests): these instead of asking the network.
    Finder(std::string fixed, std::function<void(const Device&)> found);
    ~Finder();  // within a fraction of a second

private:
    void Run(const std::string& fixed, const std::function<void(const Device&)>& found);
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

// One request to a device of the home network; blocks, at most a few seconds. The body of a 2xx answer (or of
// a SOAP fault), empty when there is none.
struct LanAnswer {
    int status = 0;
    std::string body;
};
LanAnswer LanRequest(const std::string& url, const char* method = "GET", const std::string& headers = {},
                     const std::string& body = {});

// This PC's address on the way to `host`: what a device there can reach. Empty: no way.
std::string LocalAddressTo(const std::string& host);

// Winsock for the life of the object.
struct Sockets {
    Sockets();
    ~Sockets();
};

}  // namespace cast
