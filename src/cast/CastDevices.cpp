#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <winhttp.h>

#include "cast/CastDevices.h"

#include "Util.h"

#include <set>
#include <vector>

namespace cast {

namespace {

// The IPv4 addresses of this PC, one for each network card that is up.
std::vector<in_addr> OwnAddresses() {
    ULONG size = 32768;
    std::vector<BYTE> buf(size);
    auto list = [&] { return reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()); };
    constexpr ULONG kFlags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG rc = GetAdaptersAddresses(AF_INET, kFlags, nullptr, list(), &size);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        buf.resize(size);
        rc = GetAdaptersAddresses(AF_INET, kFlags, nullptr, list(), &size);
    }
    std::vector<in_addr> out;
    if (rc != NO_ERROR) return out;
    for (const IP_ADAPTER_ADDRESSES* a = list(); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK ||
            (a->Flags & IP_ADAPTER_NO_MULTICAST)) continue;
        for (const IP_ADAPTER_UNICAST_ADDRESS* u = a->FirstUnicastAddress; u; u = u->Next)
            if (u->Address.lpSockaddr && u->Address.lpSockaddr->sa_family == AF_INET)
                out.push_back(reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr)->sin_addr);
    }
    return out;
}

struct Internet {
    HINTERNET h = nullptr;
    ~Internet() {
        if (h) WinHttpCloseHandle(h);
    }
};

}  // namespace

Sockets::Sockets() {
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
}

Sockets::~Sockets() { WSACleanup(); }

std::string LocalAddressTo(const std::string& host) {
    sockaddr_in to{}, own{};
    to.sin_family = AF_INET;
    to.sin_port = htons(9);
    if (InetPtonA(AF_INET, host.c_str(), &to.sin_addr) != 1) return {};
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == INVALID_SOCKET) return {};
    int n = sizeof(own);
    char text[INET_ADDRSTRLEN]{};  // "connecting" a datagram socket sends nothing, it only picks the way
    if (connect(s, reinterpret_cast<sockaddr*>(&to), sizeof(to)) == 0 &&
        getsockname(s, reinterpret_cast<sockaddr*>(&own), &n) == 0)
        InetNtopA(AF_INET, &own.sin_addr, text, sizeof(text));
    closesocket(s);
    return text;
}

LanAnswer LanRequest(const std::string& url, const char* method, const std::string& headers, const std::string& body) {
    LanAnswer out;
    const auto at = SplitHttp(url);
    if (!at) return out;
    Internet session, connection, request;
    session.h = WinHttpOpen(L"Moonbow", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
    if (!session.h) return out;
    WinHttpSetTimeouts(session.h, 3000, 3000, 5000, 8000);
    connection.h = WinHttpConnect(session.h, Utf8ToWide(at->host).c_str(), static_cast<INTERNET_PORT>(at->port), 0);
    if (!connection.h) return out;
    request.h = WinHttpOpenRequest(connection.h, Utf8ToWide(method).c_str(), Utf8ToWide(at->path).c_str(), nullptr,
                                   nullptr, nullptr, WINHTTP_FLAG_ESCAPE_DISABLE);
    if (!request.h) return out;
    const std::wstring extra = Utf8ToWide(headers);
    if (!WinHttpSendRequest(request.h, extra.empty() ? nullptr : extra.c_str(), static_cast<DWORD>(extra.size()),
                            const_cast<char*>(body.data()),
                            static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0) ||
        !WinHttpReceiveResponse(request.h, nullptr))
        return out;
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size,
                        nullptr);
    out.status = static_cast<int>(status);
    char buf[8192];
    DWORD got = 0;
    while (out.body.size() < (1u << 20) && WinHttpReadData(request.h, buf, sizeof(buf), &got) &&
           got) out.body.append(buf, got);
    return out;
}

Finder::Finder(std::string fixed, std::function<void(const Device&)> found) {
    thread_ = std::thread([this, fixed = std::move(fixed), found = std::move(found)] { Run(fixed, found); });
}

Finder::~Finder() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
}

void Finder::Run(const std::string& fixed, const std::function<void(const Device&)>& found) {
    const Sockets winsock;
    std::set<std::string> seen;
    auto tell = [&](const Device& d) {
        if (seen.insert(d.id).second) found(d);
    };
    auto describe = [&](const std::string& location) {
        if (!seen.insert(location).second) return;
        Device d;
        if (const LanAnswer a = LanRequest(location); a.status == 200 && ReadDescription(a.body, location, &d)) tell(d);
        else seen.erase(location);  // a TV that is waking up: its next answer may do better
    };
    if (!fixed.empty()) {
        for (size_t at = 0; at < fixed.size();) {
            const size_t end = std::min(fixed.find(';', at), fixed.size());
            const std::string one = fixed.substr(at, end - at);
            if (one.rfind("dlna=", 0) == 0) describe(one.substr(5));
            if (one.rfind("cast=", 0) == 0) {
                Device d;
                d.kind = Device::Kind::Chromecast;
                d.host = one.substr(5, one.find(':') - 5);
                d.port = atoi(one.c_str() + one.find(':') + 1);
                d.name = L"Chromecast", d.model = L"Chromecast", d.id = one;
                tell(d);
            }
            at = end + 1;
        }
        return;
    }

    // One socket for both questions: the answers come back to the port that asked.
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return;
    const DWORD ttl = 4, wait = 200;
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, reinterpret_cast<const char*>(&ttl), sizeof(ttl));
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&wait), sizeof(wait));
    const std::pair<const char*, int> groups[] = {{"239.255.255.250", 1900}, {"224.0.0.251", 5353}};
    const std::string questions[] = {SsdpSearch(), MdnsQuery()};
    const ULONGLONG start = GetTickCount64();
    ULONGLONG next = start;
    while (!stop_) {
        const ULONGLONG now = GetTickCount64();
        if (now >= next) {  // datagrams get lost: often at first, then for the TV that is being switched on
            for (const in_addr& own : OwnAddresses()) {
                setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, reinterpret_cast<const char*>(&own), sizeof(own));
                for (int i = 0; i < 2; ++i) {
                    sockaddr_in to{};
                    to.sin_family = AF_INET;
                    to.sin_port = htons(static_cast<u_short>(groups[i].second));
                    InetPtonA(AF_INET, groups[i].first, &to.sin_addr);
                    sendto(s, questions[i].data(), static_cast<int>(questions[i].size()), 0,
                           reinterpret_cast<sockaddr*>(&to), sizeof(to));
                }
            }
            next = now + (now - start < 4000 ? 1000 : 5000);
        }
        char packet[9000];
        sockaddr_in from{};
        int length = sizeof(from);
        const int got = recvfrom(s, packet, sizeof(packet), 0, reinterpret_cast<sockaddr*>(&from), &length);
        if (got <= 0) continue;
        const std::string_view answer(packet, static_cast<size_t>(got));
        char address[INET_ADDRSTRLEN]{};
        InetNtopA(AF_INET, &from.sin_addr, address, sizeof(address));
        if (answer.substr(0, 4) == "HTTP") {
            if (const std::string location = SsdpLocation(answer); !location.empty()) describe(location);
        } else {
            for (const Device& d : ReadMdns(answer, address)) tell(d);
        }
    }
    closesocket(s);
}

}  // namespace cast
