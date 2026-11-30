#include "app/IpcServer.h"

#include <vector>

namespace app {

namespace {

constexpr wchar_t kPipeName[] = L"\\\\.\\pipe\\moonbow-ipc";

}  // namespace

void IpcServer::Start(Handler handler) {
    Stop();
    handler_ = std::move(handler);
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stopEvent_) return;
    running_.store(true, std::memory_order_release);
    worker_ = std::thread([this] { Run(); });
}

void IpcServer::Stop() {
    running_.store(false, std::memory_order_release);
    if (stopEvent_) SetEvent(stopEvent_);
    if (worker_.joinable()) worker_.join();
    if (stopEvent_) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
    handler_ = nullptr;
}

void IpcServer::Run() {
    while (running_.load(std::memory_order_acquire)) {
        HANDLE pipe = CreateNamedPipeW(
            kPipeName, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 4, 8192, 8192, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) {
            if (WaitForSingleObject(stopEvent_, 200) == WAIT_OBJECT_0) break;
            continue;
        }

        HANDLE ioEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ioEvent) {
            CloseHandle(pipe);
            break;
        }
        OVERLAPPED ov{};
        ov.hEvent = ioEvent;
        bool connected = ConnectNamedPipe(pipe, &ov) != FALSE;
        if (!connected) {
            const DWORD err = GetLastError();
            if (err == ERROR_PIPE_CONNECTED) {
                connected = true;
            } else if (err == ERROR_IO_PENDING) {
                HANDLE waits[2] = {stopEvent_, ioEvent};
                if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
                    DWORD unused = 0;
                    connected = GetOverlappedResult(pipe, &ov, &unused, FALSE) != FALSE;
                } else {
                    CancelIoEx(pipe, &ov);
                }
            }
        }
        CloseHandle(ioEvent);

        if (connected && running_.load(std::memory_order_acquire)) ServeClient(pipe);
        FlushFileBuffers(pipe);
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
    }
}

void IpcServer::ServeClient(HANDLE pipe) {
    std::string pending;
    char buf[4096];
    while (running_.load(std::memory_order_acquire)) {
        DWORD got = 0;
        if (!ReadOverlapped(pipe, buf, sizeof(buf), &got) || got == 0) break;
        pending.append(buf, got);
        if (pending.size() > 65536) break;

        size_t nl;
        while ((nl = pending.find('\n')) != std::string::npos) {
            const std::string line = pending.substr(0, nl);
            pending.erase(0, nl + 1);
            std::string reply;
            if (const std::optional<net::IpcRequest> req = net::ParseIpcLine(line)) {
                reply = handler_ ? handler_(*req) : net::FormatIpcReply(false, {}, "unavailable");
            } else if (!line.empty() && line != "\r") {
                reply = net::FormatIpcReply(false, {}, "invalid command");
            }
            if (!reply.empty() && !WriteOverlapped(pipe, reply.data(), static_cast<DWORD>(reply.size()))) return;
        }
    }
    if (!pending.empty() && running_.load(std::memory_order_acquire)) {
        if (const std::optional<net::IpcRequest> req = net::ParseIpcLine(pending)) {
            const std::string reply = handler_ ? handler_(*req) : net::FormatIpcReply(false, {}, "unavailable");
            WriteOverlapped(pipe, reply.data(), static_cast<DWORD>(reply.size()));
        }
    }
}

bool IpcServer::ReadOverlapped(HANDLE pipe, char* buf, DWORD cap, DWORD* got) {
    *got = 0;
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ev) return false;
    OVERLAPPED ov{};
    ov.hEvent = ev;
    BOOL ok = ReadFile(pipe, buf, cap, got, &ov);
    if (!ok) {
        if (GetLastError() == ERROR_IO_PENDING) {
            HANDLE waits[2] = {stopEvent_, ev};
            if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0 + 1)
                ok = GetOverlappedResult(pipe, &ov, got, FALSE);
            else
                CancelIoEx(pipe, &ov);
        }
    }
    CloseHandle(ev);
    return ok != FALSE;
}

bool IpcServer::WriteOverlapped(HANDLE pipe, const char* data, DWORD len) {
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ev) return false;
    DWORD written = 0;
    OVERLAPPED ov{};
    ov.hEvent = ev;
    BOOL ok = WriteFile(pipe, data, len, &written, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        HANDLE waits[2] = {stopEvent_, ev};
        if (WaitForMultipleObjects(2, waits, FALSE, 2000) == WAIT_OBJECT_0 + 1)
            ok = GetOverlappedResult(pipe, &ov, &written, FALSE);
        else
            CancelIoEx(pipe, &ov);
    }
    CloseHandle(ev);
    return ok != FALSE;
}

}  // namespace app
