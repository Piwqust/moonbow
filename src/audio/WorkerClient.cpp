#include "audio/WorkerClient.h"

#include "Util.h"
#include "audio/WorkerPipe.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "ui/Host.h"

#include <atomic>
#include <cstdio>

namespace audio::worker {

namespace {

constexpr DWORD kStartMs = 30000;  // for a worker to load libmpv and say it is ready, on a busy machine too
// A worker that could not be started leaves the work in the player for this long, then one is tried again: the cause
// (a busy machine, security software looking at the new process) may have passed, and a damaged file should not
// get at the player for the rest of the session because of one bad minute.
constexpr ULONGLONG kRetryStartMs = 10 * 60 * 1000;
std::atomic<ULONGLONG> g_unavailableUntil{0};  // GetTickCount64() until which no worker is tried

std::wstring EnvText(const wchar_t* name) {
    wchar_t v[260];
    const DWORD n = GetEnvironmentVariableW(name, v, static_cast<DWORD>(std::size(v)));
    return n > 0 && n < std::size(v) ? std::wstring(v, n) : std::wstring();
}

// Test-only (automation instances): MOONBOW_TEST_WORKER_CRASH / _HANG make the worker crash or hang on a
// song whose file name has that text in it, MOONBOW_TEST_WORKER_DEADLINE (seconds) shortens the time limit,
// MOONBOW_TEST_WORKER_BROKEN makes starting a worker fail, as security software might (the in-player fallback).
bool Testing() {
    return ui::Host::Automation();
}

unsigned Deadline(double seconds) {
    if (Testing())
        if (const int s = _wtoi(EnvText(L"MOONBOW_TEST_WORKER_DEADLINE").c_str()); s > 0) return static_cast<unsigned>(s) * 1000;
    return DeadlineMs(seconds);
}

// One job object for every worker of this process: it ends them when its last handle closes, which is when
// the player ends, killed or not.
HANDLE WorkerJob() {
    static const HANDLE job = [] {
        HANDLE j = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (j && !SetInformationJobObject(j, JobObjectExtendedLimitInformation, &info, sizeof info)) {
            CloseHandle(j);
            j = nullptr;
        }
        return j;
    }();
    return job;
}

// A named pipe of which this process keeps the server end, for overlapped I/O (audio/WorkerPipe.h), and
// whose other end is opened at once for the worker to inherit as its stdin or stdout.
bool MakePipe(bool weWrite, HANDLE* ours, HANDLE* theirs) {
    static LONG counter = 0;
    wchar_t name[96];
    swprintf_s(name, L"\\\\.\\pipe\\moonbow-worker-%lu-%ld", GetCurrentProcessId(), InterlockedIncrement(&counter));
    *ours = CreateNamedPipeW(name,
                             (weWrite ? PIPE_ACCESS_OUTBOUND : PIPE_ACCESS_INBOUND) | FILE_FLAG_OVERLAPPED |
                                 FILE_FLAG_FIRST_PIPE_INSTANCE,
                             PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 1 << 16,
                             1 << 16, 0, nullptr);
    if (*ours == INVALID_HANDLE_VALUE) return false;
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    *theirs = CreateFileW(name, weWrite ? GENERIC_READ : GENERIC_WRITE, 0, &inherit, OPEN_EXISTING, FILE_FLAG_OVERLAPPED,
                          nullptr);
    if (*theirs == INVALID_HANDLE_VALUE) {
        CloseHandle(*ours);
        *ours = INVALID_HANDLE_VALUE;
        return false;
    }
    return true;
}

std::wstring CommandLine() {
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    std::wstring cmd = std::wstring(L"\"") + exe + L"\" --worker";
    if (const std::wstring dir = DataDir(); !dir.empty()) cmd += L" --data-dir \"" + dir + L"\"";  // for its crash dumps
    if (Testing())
        for (const auto& [env, flag] : {std::pair{L"MOONBOW_TEST_WORKER_CRASH", L"--test-crash="},
                                        std::pair{L"MOONBOW_TEST_WORKER_HANG", L"--test-hang="}})
            if (const std::wstring v = EnvText(env); !v.empty()) cmd += std::wstring(L" \"") + flag + v + L"\"";
    return cmd;
}

}  // namespace

Client::~Client() {
    if (!process_) return;
    if (toWorker_) CloseHandle(toWorker_);  // no more jobs: an idle worker leaves
    toWorker_ = nullptr;
    if (WaitForSingleObject(process_, 1000) != WAIT_OBJECT_0) TerminateProcess(process_, 1);
    Close();
}

void Client::Close() {
    for (HANDLE* h : {&process_, &toWorker_, &fromWorker_}) {
        if (*h) CloseHandle(*h);
        *h = nullptr;
    }
}

void Client::Kill() {
    // Not waited for: the process takes a tenth of a second to go (a libmpv's memory), and neither a Stop nor
    // the next job needs it gone.
    if (process_) TerminateProcess(process_, 1);
    Close();
}

DWORD Client::ExitCode() {
    DWORD code = STILL_ACTIVE;
    if (process_ && WaitForSingleObject(process_, 1000) == WAIT_OBJECT_0) GetExitCodeProcess(process_, &code);
    return code;
}

void Client::Fail(const std::wstring& path, const char* what, DWORD code, bool transient) {
    const char* fate = transient ? "skipped for now, tried again at the next scan" : "the song counts as unreadable";
    char line[360];
    if (code != 0)
        snprintf(line, sizeof line, "worker: %s on \"%s\" (code 0x%08lX), %s", what, WideToUtf8(FileNameOf(path)).c_str(), code, fate);
    else
        snprintf(line, sizeof line, "worker: %s on \"%s\", %s", what, WideToUtf8(FileNameOf(path)).c_str(), fate);
    Log(line);
    Kill();
    if (strikes_.Add(path) >= Strikes::kLimit)
        Log("worker: \"" + WideToUtf8(FileNameOf(path)) + "\" took the worker down twice, not tried again in this run");
}

Client::Started Client::Start(const Cancel& cancelled) {
    // A worker that has sat idle nearly as long as it waits for a job may be on its way out: a new one costs
    // less than a job lost in that race.
    if (process_) {
        if (GetTickCount64() - lastUse_ < kIdleExitMs - 5000 && WaitForSingleObject(process_, 0) == WAIT_TIMEOUT)
            return Started::Yes;
        Kill();
    }
    auto unavailable = [](const char* why, DWORD code) {
        const ULONGLONG now = GetTickCount64();
        if (now >= g_unavailableUntil) {  // not again for every job that finds it so
            char line[220];
            snprintf(line, sizeof line, "worker: could not be started (%s, code %lu), the work stays in the player for %llu min",
                     why, code, kRetryStartMs / 60000);
            Log(line);
        }
        g_unavailableUntil = now + kRetryStartMs;
        return Started::No;
    };
    if (Testing() && !EnvText(L"MOONBOW_TEST_WORKER_BROKEN").empty()) return unavailable("broken on purpose", 0);
    HANDLE job = WorkerJob();
    if (!job) return unavailable("no job object", GetLastError());

    HANDLE in[2] = {}, out[2] = {};  // [0] ours, [1] the worker's
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
    if (!MakePipe(true, &in[0], &in[1]) || !MakePipe(false, &out[0], &out[1]) || nul == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        for (HANDLE h : {in[0], in[1], out[0], out[1], nul})
            if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
        return unavailable("no pipes", error);
    }

    // Only these three handles go to the worker, whatever else the player has open for inheritance.
    SIZE_T listSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &listSize);
    std::vector<uint8_t> list(listSize);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(list.data());
    InitializeProcThreadAttributeList(attributes, 1, 0, &listSize);
    HANDLE inherited[] = {in[1], out[1], nul};
    UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof inherited, nullptr, nullptr);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_FORCEOFFFEEDBACK;  // no busy cursor for the person at the PC
    si.StartupInfo.hStdInput = in[1];
    si.StartupInfo.hStdOutput = out[1];
    si.StartupInfo.hStdError = nul;
    si.lpAttributeList = attributes;
    std::wstring command = CommandLine();
    const std::wstring dir = ExeDir();
    PROCESS_INFORMATION pi{};
    // Suspended until it is in the job object, so that no moment exists in which it would outlive the player.
    const BOOL created = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                                        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED |
                                            BELOW_NORMAL_PRIORITY_CLASS,
                                        nullptr, dir.c_str(), &si.StartupInfo, &pi);
    const DWORD error = GetLastError();
    DeleteProcThreadAttributeList(attributes);
    for (HANDLE h : {in[1], out[1], nul}) CloseHandle(h);  // the worker has them now; EOF must reach us when it dies
    if (!created || !AssignProcessToJobObject(job, pi.hProcess)) {
        const DWORD why = created ? GetLastError() : error;
        if (created) {
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }
        CloseHandle(in[0]);
        CloseHandle(out[0]);
        return unavailable(created ? "not in the job object" : "CreateProcess failed", why);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    process_ = pi.hProcess;
    toWorker_ = in[0];
    fromWorker_ = out[0];

    Header head;
    std::vector<uint8_t> payload;
    Ready ready;
    const Got got = ReadFrame(GetTickCount64() + kStartMs, cancelled, &head, &payload);
    if (got == Got::Frame && head.type == Type::Ready && Decode(payload, &ready) && ready.pid == GetProcessId(process_)) {
        lastUse_ = GetTickCount64();
        Log("worker: started, process " + std::to_string(ready.pid));
        return Started::Yes;
    }
    const DWORD code = got == Got::Closed ? ExitCode() : 0;
    Kill();
    return got == Got::Cancelled ? Started::Cancelled : unavailable("no greeting", code);
}

Client::Got Client::ReadFrame(ULONGLONG deadline, const Cancel& cancelled, Header* head, std::vector<uint8_t>* payload) {
    uint8_t raw[kHeaderSize];
    Io io = PipeTransfer(fromWorker_, false, raw, kHeaderSize, deadline, cancelled);
    if (io == Io::Done) {
        if (ParseHeader(raw, head) != HeaderError::None) return Got::Garbage;
        payload->assign(head->size, 0);
        if (head->size) io = PipeTransfer(fromWorker_, false, payload->data(), head->size, deadline, cancelled);
    }
    switch (io) {
        case Io::Done: return Got::Frame;
        case Io::TimedOut: return Got::TimedOut;
        case Io::Cancelled: return Got::Cancelled;
        default: return Got::Closed;
    }
}

Client::Outcome Client::Run(Type ask, Type answer, const std::vector<uint8_t>& payload, const std::wstring& path,
                            double seconds, const Cancel& cancelled, std::vector<uint8_t>* reply) {
    if (GetTickCount64() < g_unavailableUntil) return Outcome::Unavailable;
    if (strikes_.Banned(path)) return Outcome::Failed;
    for (int attempt = 0;; ++attempt) {
        if (cancelled && cancelled()) return Outcome::Failed;
        const Started started = Start(cancelled);
        if (started != Started::Yes) return started == Started::Cancelled ? Outcome::Failed : Outcome::Unavailable;
        const uint32_t id = nextId_++;
        const unsigned limit = Deadline(seconds);
        const ULONGLONG deadline = GetTickCount64() + limit;
        std::vector<uint8_t> frame = Frame(ask, id, payload);
        Header head;
        const Io sent = PipeTransfer(toWorker_, true, frame.data(), static_cast<DWORD>(frame.size()), deadline, cancelled);
        Got got = Got::Closed;
        if (sent == Io::Done) got = ReadFrame(deadline, cancelled, &head, reply);
        else if (sent == Io::TimedOut) got = Got::TimedOut;
        else if (sent == Io::Cancelled) got = Got::Cancelled;
        lastUse_ = GetTickCount64();
        if (got == Got::Frame && head.type == answer && head.id == id) return Outcome::Answered;
        if (got == Got::Cancelled) {
            Kill();
            return Outcome::Failed;
        }
        if (got == Got::TimedOut) {
            char what[64];
            snprintf(what, sizeof what, "no answer in %u s", limit / 1000);
            Fail(path, what, 0, true);
            return Outcome::TimedOut;  // slow, not necessarily bad: the caller does not keep it against the song
        } else if (got == Got::Closed) {
            const DWORD code = ExitCode();
            if (code == 0 && attempt == 0) {  // it had left by itself, as the job came: not this song's doing
                Kill();
                continue;
            }
            Fail(path, "lost", code);
        } else {
            Fail(path, "garbled answer", 0);
        }
        return Outcome::Failed;
    }
}

bool Client::Loudness(const std::wstring& path, double seconds, const Cancel& cancelled, LoudnessResult* out) {
    *out = {};
    const LoudnessJob job{WideToUtf8(path)};
    if (!GoodPath(job.path) || job.path.size() > kMaxPathBytes) return false;
    std::vector<uint8_t> reply;
    const Outcome outcome = Run(Type::Loudness, Type::LoudnessDone, Encode(job), path, seconds, cancelled, &reply);
    if (outcome == Outcome::Unavailable) return false;
    out->transient = outcome == Outcome::TimedOut;
    if (outcome != Outcome::Answered) return true;
    LoudnessDone done;
    if (!Decode(reply, &done)) {
        Fail(path, "invalid answer", 0);
        return true;
    }
    *out = {done.ok, done.lufs, done.range, done.peak, done.seconds};
    return true;
}

bool Client::Print(const std::wstring& path, bool credits, const Cancel& cancelled, PrintDone* out) {
    *out = {};
    const PrintJob job{credits, WideToUtf8(path)};
    if (!GoodPath(job.path) || job.path.size() > kMaxPathBytes) return false;
    std::vector<uint8_t> reply;
    const Outcome outcome = Run(Type::Print, Type::PrintDone, Encode(job), path, 600, cancelled, &reply);
    if (outcome == Outcome::Unavailable) return false;
    if (outcome != Outcome::Answered) return true;
    if (!Decode(reply, out)) {
        *out = {};
        Fail(path, "invalid answer", 0);
    }
    return true;
}

}  // namespace audio::worker
