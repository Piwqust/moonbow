#include "audio/PcmPipe.h"

#include <cstdio>
#include <cwchar>
#include <vector>

namespace audio {

PcmPipe::PcmPipe(Sink sink) : sink_(std::move(sink)) {
    static LONG counter = 0;
    wchar_t name[96];
    swprintf_s(name, L"\\\\.\\pipe\\moonbow-pcm-%lu-%ld", GetCurrentProcessId(), InterlockedIncrement(&counter));
    // One instance, ours: nobody else can open the name once mpv has, and no other machine can.
    pipe_ = CreateNamedPipeW(name, PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                             PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 0, 1 << 18, 0,
                             nullptr);
    stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (pipe_ == INVALID_HANDLE_VALUE || !stop_) {
        if (pipe_ != INVALID_HANDLE_VALUE) CloseHandle(pipe_);
        pipe_ = INVALID_HANDLE_VALUE;
        return;
    }
    path_ = name;
    thread_ = std::thread([this] { Read(); });
}

PcmPipe::~PcmPipe() {
    Finish();
    if (pipe_ != INVALID_HANDLE_VALUE) CloseHandle(pipe_);
    if (stop_) CloseHandle(stop_);
}

void PcmPipe::Finish() {
    if (!thread_.joinable()) return;
    SetEvent(stop_);
    thread_.join();
}

void PcmPipe::Read() {
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!event) return;
    // True once the call has finished; false when Finish asked to stop first (nothing was left to read then:
    // mpv has closed its end, and what it wrote is read before a read can wait).
    auto finished = [&](OVERLAPPED& ov) {
        const HANDLE both[] = {event, stop_};
        if (WaitForMultipleObjects(2, both, FALSE, INFINITE) == WAIT_OBJECT_0) return true;
        DWORD ignored = 0;
        CancelIoEx(pipe_, &ov);
        GetOverlappedResult(pipe_, &ov, &ignored, TRUE);
        return false;
    };
    OVERLAPPED connect{};
    connect.hEvent = event;
    bool connected = ConnectNamedPipe(pipe_, &connect) != 0;
    if (!connected) {
        const DWORD error = GetLastError();
        connected = error == ERROR_PIPE_CONNECTED || (error == ERROR_IO_PENDING && finished(connect));
    }
    if (connected) {
        std::vector<uint8_t> buffer(1 << 18);
        for (;;) {
            OVERLAPPED ov{};
            ov.hEvent = event;
            ResetEvent(event);
            DWORD got = 0;
            if (!ReadFile(pipe_, buffer.data(), static_cast<DWORD>(buffer.size()), nullptr, &ov) &&
                (GetLastError() != ERROR_IO_PENDING || !finished(ov)))
                break;  // mpv closed its end (broken pipe), or asked to stop
            if (!GetOverlappedResult(pipe_, &ov, &got, FALSE) || got == 0) break;
            sink_(buffer.data(), got);
        }
    }
    // Whatever ended this, a writer that is still there must not wait for a reader that is not.
    DisconnectNamedPipe(pipe_);
    CloseHandle(event);
}

}  // namespace audio
