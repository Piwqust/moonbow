#pragma once
// Reads and writes on the pipes between the player and its worker, with a time limit and a way out. Both
// ends are opened for overlapped I/O, so a call can give up and cancel what it started, where a plain
// ReadFile would wait for ever on a worker that hangs.

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <functional>

namespace audio::worker {

enum class Io { Done, TimedOut, Cancelled, Closed };

// All `size` bytes, or why not. `deadline` is a GetTickCount64() value (0: none); `cancelled` is asked
// every 25 ms while the call waits (it may be empty).
inline Io PipeTransfer(HANDLE pipe, bool write, void* data, DWORD size, ULONGLONG deadline,
                       const std::function<bool()>& cancelled) {
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!event) return Io::Closed;
    Io result = Io::Done;
    auto* at = static_cast<uint8_t*>(data);
    while (size > 0 && result == Io::Done) {
        OVERLAPPED ov{};
        ov.hEvent = event;
        const BOOL started = write ? WriteFile(pipe, at, size, nullptr, &ov) : ReadFile(pipe, at, size, nullptr, &ov);
        if (!started && GetLastError() != ERROR_IO_PENDING) {
            result = Io::Closed;  // the other end is gone
            break;
        }
        for (;;) {
            // Without a `cancelled` to ask, sleep until the end: an idle worker must not wake 40 times a second.
            DWORD slice = INFINITE;
            if (deadline) {
                const ULONGLONG now = GetTickCount64();
                slice = deadline > now ? static_cast<DWORD>(std::min<ULONGLONG>(deadline - now, 0x7FFFFFFF)) : 0;
            }
            if (cancelled) slice = std::min<DWORD>(slice, 25);
            if (WaitForSingleObject(event, slice) == WAIT_OBJECT_0) break;
            const bool stop = cancelled && cancelled();
            if (!stop && !(deadline && GetTickCount64() >= deadline)) continue;
            DWORD ignored = 0;
            CancelIoEx(pipe, &ov);
            GetOverlappedResult(pipe, &ov, &ignored, TRUE);  // `ov` must not go out of scope with the call still on
            result = stop ? Io::Cancelled : Io::TimedOut;
            break;
        }
        if (result != Io::Done) break;
        DWORD done = 0;
        if (!GetOverlappedResult(pipe, &ov, &done, FALSE) || done == 0) {
            result = Io::Closed;
            break;
        }
        at += done;
        size -= done;
    }
    CloseHandle(event);
    return result;
}

}  // namespace audio::worker
