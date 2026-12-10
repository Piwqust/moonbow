#pragma once
// The background worker, from the player's side. `Moonbow.exe --worker` (audio/WorkerMain.h) decodes sound
// for the loudness scan and the intro finder in a process of its own, at low priority, so that one damaged
// file cannot crash or hang the player and the decoding does not slow it down.
//
// - Lazy: there is no process until a job is asked for, and it leaves by itself after 30 s without one.
// - Every job has a time limit (WorkerProtocol.h DeadlineMs). When it runs out, or the worker dies, the
//   worker is ended, the song fails, and the next job gets a new one. A song that took two workers down
//   is not given to a third by this Client.
// - The workers are in a job object that ends them with the player, however the player ends.
// - Where no worker can be started (security software, a missing DLL) every call says so for the next ten
//   minutes (one line in the log), and the caller does the work in the player as it always did; after that a
//   worker is tried again.
//
// One thread at a time uses a Client. To stop a job in hand, `cancelled` returns true: the worker is ended
// within 25 ms.

#include "audio/LoudnessScanner.h"
#include "audio/WorkerProtocol.h"

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace audio::worker {

using Cancel = std::function<bool()>;  // may be empty

class Client {
public:
    Client() = default;
    ~Client();  // an idle worker is told to leave and given a second
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    // True when the worker took the job: `out->ok` then says whether the song could be measured (a crash, a
    // time-out and a cancel all come back as not ok; a time-out is also `out->transient`, because the song is
    // not at fault). False when no worker can run here: do it in the player. `seconds` is the song's length,
    // which sets the time limit.
    bool Loudness(const std::wstring& path, double seconds, const Cancel& cancelled, LoudnessResult* out);
    // The same for the fingerprint of an episode's opening, or of its last minutes when `credits`
    // (audio/IntroDecode.h).
    bool Print(const std::wstring& path, bool credits, const Cancel& cancelled, PrintDone* out);

private:
    enum class Outcome { Answered, Failed, TimedOut, Unavailable };
    enum class Started { Yes, No, Cancelled };
    enum class Got { Frame, TimedOut, Cancelled, Closed, Garbage };

    Outcome Run(Type ask, Type answer, const std::vector<uint8_t>& payload, const std::wstring& path, double seconds,
                const Cancel& cancelled, std::vector<uint8_t>* reply);
    Started Start(const Cancel& cancelled);
    Got ReadFrame(ULONGLONG deadline, const Cancel& cancelled, Header* head, std::vector<uint8_t>* payload);
    DWORD ExitCode();
    void Fail(const std::wstring& path, const char* what, DWORD code, bool transient = false);
    void Kill();
    void Close();

    HANDLE process_ = nullptr;
    HANDLE toWorker_ = nullptr;    // the player's ends of the two pipes: requests out, answers in
    HANDLE fromWorker_ = nullptr;
    ULONGLONG lastUse_ = 0;        // GetTickCount64() of the last answer
    uint32_t nextId_ = 1;
    Strikes strikes_;
};

}  // namespace audio::worker
