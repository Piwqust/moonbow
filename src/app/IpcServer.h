#pragma once
// Overlapped Win32 Named Pipe server (\\.\pipe\moonbow-ipc) accepting line-delimited JSON commands.

#include "net/IpcProtocol.h"

#include <windows.h>

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace app {

class IpcServer {
public:
    using Handler = std::function<std::string(const net::IpcRequest&)>;

    IpcServer() = default;
    ~IpcServer() { Stop(); }
    IpcServer(const IpcServer&) = delete;
    IpcServer& operator=(const IpcServer&) = delete;

    void Start(Handler handler);
    void Stop();
    bool Running() const { return running_.load(std::memory_order_acquire); }

private:
    void Run();
    void ServeClient(HANDLE pipe);
    bool ReadOverlapped(HANDLE pipe, char* buf, DWORD cap, DWORD* got);
    bool WriteOverlapped(HANDLE pipe, const char* data, DWORD len);

    Handler handler_;
    HANDLE stopEvent_ = nullptr;
    std::thread worker_;
    std::atomic<bool> running_{false};
};

}  // namespace app
