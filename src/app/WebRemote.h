#pragma once
// LAN mobile Web Remote HTTP/1.1 server with PIN auth and Direct2D QR dialog.

#include "net/IpcProtocol.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace app {

class WebRemote {
public:
    using StateFn = std::function<std::string()>;
    using CmdFn = std::function<std::string(const net::IpcRequest&)>;

    WebRemote() = default;
    ~WebRemote() { Stop(); }
    WebRemote(const WebRemote&) = delete;
    WebRemote& operator=(const WebRemote&) = delete;

    void Start(int port, StateFn getState, CmdFn runCmd);
    void Stop();
    bool Running() const { return running_.load(std::memory_order_acquire); }
    int Port() const { return port_.load(std::memory_order_acquire); }
    std::string Pin() const;
    std::string RegeneratePin();
    std::string Url() const;

private:
    void Run();
    void HandleClient(uintptr_t clientSock);

    StateFn getState_;
    CmdFn runCmd_;
    std::atomic<bool> running_{false};
    std::atomic<int> port_{8765};
    mutable std::mutex pinMu_;
    std::string pin_;
    std::atomic<uintptr_t> listenSock_{static_cast<uintptr_t>(~0ULL)};
    std::thread worker_;
    bool wsaStarted_ = false;
};

void ShowWebRemoteDialog();

}  // namespace app
