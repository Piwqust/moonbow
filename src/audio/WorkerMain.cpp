#include "audio/WorkerMain.h"

#include "MpvApi.h"
#include "Util.h"
#include "audio/IntroDecode.h"
#include "audio/IntroPrint.h"
#include "audio/LoudnessScanner.h"
#include "audio/WorkerPipe.h"
#include "audio/WorkerProtocol.h"
#include "core/Paths.h"

#include <dbghelp.h>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <vector>

namespace audio::worker {

namespace {

constexpr DWORD kAbort = 0xE04C0002;  // ours: std::terminate, abort, invalid parameter
constexpr size_t kKeepDumps = 5;

wchar_t g_dumpDir[MAX_PATH * 2];  // set before anything can fail: the handler must not allocate

// A quiet minidump, no dialog: <data>\crash\worker-<time>-<pid>.dmp. The player says nothing of it (the
// song just counts as unreadable) but a tester can open it.
LONG WINAPI OnCrash(EXCEPTION_POINTERS* ep) {
    if (g_dumpDir[0]) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        wchar_t path[MAX_PATH * 2 + 64];
        swprintf_s(path, L"%s\\worker-%04u%02u%02u-%02u%02u%02u-%lu.dmp", g_dumpDir, t.wYear, t.wMonth, t.wDay, t.wHour,
                   t.wMinute, t.wSecond, GetCurrentProcessId());
        HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            MINIDUMP_EXCEPTION_INFORMATION info{GetCurrentThreadId(), ep, FALSE};
            MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpNormal, ep ? &info : nullptr, nullptr,
                              nullptr);
            CloseHandle(f);
        }
    }
    TerminateProcess(GetCurrentProcess(), ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : kAbort);
    return EXCEPTION_EXECUTE_HANDLER;
}

// At start, so that the dump of this run makes five at most.
void PrepareDumps() {
    const std::wstring data = DataDir();
    if (data.empty()) return;
    const std::wstring dir = data + L"\\crash";
    CreateDirectoryW(dir.c_str(), nullptr);
    wcsncpy_s(g_dumpDir, dir.c_str(), _TRUNCATE);
    std::vector<std::wstring> dumps;  // "worker-YYYYMMDD-HHMMSS-pid": sorting by name is sorting by time
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW((dir + L"\\worker-*.dmp").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) return;
    do dumps.emplace_back(fd.cFileName);
    while (FindNextFileW(find, &fd));
    FindClose(find);
    std::sort(dumps.begin(), dumps.end());
    for (size_t i = 0; i + (kKeepDumps - 1) < dumps.size(); ++i) DeleteFileW((dir + L"\\" + dumps[i]).c_str());
}

void RaiseAbort() {
    RaiseException(kAbort, EXCEPTION_NONCONTINUABLE, 0, nullptr);
}

std::wstring FlagValue(const std::vector<std::wstring>& args, std::wstring_view flag) {
    for (const std::wstring& a : args)
        if (a.size() > flag.size() && a.compare(0, flag.size(), flag) == 0) return a.substr(flag.size());
    return {};
}

bool Send(HANDLE out, Type type, uint32_t id, const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> frame = Frame(type, id, payload);
    return !frame.empty() && PipeTransfer(out, true, frame.data(), static_cast<DWORD>(frame.size()), 0, {}) == Io::Done;
}

std::vector<uint8_t> Measure(const MpvApi& api, const LoudnessJob& job) {
    // No limit of its own: the player's client sets the one that fits the song and ends the worker when it passes
    // (a slow song is then a time-out on the player's side, which is not kept as "cannot be measured").
    const LoudnessResult r = ScanFileLoudness(api, Utf8ToWide(job.path), nullptr, 0);
    return Encode(LoudnessDone{r.ok, r.integratedLufs, r.rangeLu, r.peakDbfs, r.seconds});
}

std::vector<uint8_t> Fingerprint(const MpvApi& api, const PrintJob& job) {
    PrintDone done;
    double offset = 0;
    const std::vector<int16_t> pcm = intro::DecodeWindow(api, Utf8ToWide(job.path), job.credits, {}, &offset);
    if (!pcm.empty()) {
        done.words = intro::Fingerprint(pcm.data(), pcm.size()).words;
        done.ok = done.words.size() <= kMaxPrintWords;
        if (done.ok) done.offset = offset;
        else done.words.clear();
    }
    return Encode(done);
}

}  // namespace

int RunWorker(const std::vector<std::wstring>& args) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    // The whole process in background mode: low disk and memory priority for mpv's own threads too, which a
    // thread's mode would not give them. Windows sets the CPU class back to Normal on the way in, so the
    // lowest one is set after it (the disk and memory priority stay).
    SetPriorityClass(GetCurrentProcess(), PROCESS_MODE_BACKGROUND_BEGIN);
    SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS);
    PrepareDumps();
    SetUnhandledExceptionFilter(OnCrash);
    std::set_terminate(RaiseAbort);
    _set_invalid_parameter_handler([](const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) { RaiseAbort(); });
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    signal(SIGABRT, [](int) { RaiseAbort(); });

    const HANDLE in = GetStdHandle(STD_INPUT_HANDLE), out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!in || in == INVALID_HANDLE_VALUE || !out || out == INVALID_HANDLE_VALUE) return 3;
    // Whatever prints from now on goes where stderr goes (NUL), never into the answers.
    SetStdHandle(STD_OUTPUT_HANDLE, GetStdHandle(STD_ERROR_HANDLE));

    const std::wstring crashOn = FlagValue(args, L"--test-crash="), hangOn = FlagValue(args, L"--test-hang=");
    MpvApi api;
    std::wstring error;
    if (!api.Load(ExeDir() + L"libmpv-2.dll", &error)) return 2;
    if (!Send(out, Type::Ready, 0, Encode(Ready{GetCurrentProcessId()}))) return 5;

    for (;;) {
        uint8_t raw[kHeaderSize];
        if (PipeTransfer(in, false, raw, kHeaderSize, GetTickCount64() + kIdleExitMs, {}) != Io::Done) return 0;  // closed, or idle
        Header head;
        if (ParseHeader(raw, &head) != HeaderError::None) return 4;
        std::vector<uint8_t> payload(head.size);
        if (head.size && PipeTransfer(in, false, payload.data(), head.size, GetTickCount64() + 10000, {}) != Io::Done) return 4;

        LoudnessJob loud;
        PrintJob print;
        const bool measure = head.type == Type::Loudness;
        if (!(measure ? Decode(payload, &loud) : head.type == Type::Print && Decode(payload, &print))) return 4;
        const std::wstring path = Utf8ToWide(measure ? loud.path : print.path);
        if (NameHas(path, crashOn)) *static_cast<volatile int*>(nullptr) = 1;
        if (NameHas(path, hangOn)) Sleep(INFINITE);
        const bool sent = measure ? Send(out, Type::LoudnessDone, head.id, Measure(api, loud))
                                  : Send(out, Type::PrintDone, head.id, Fingerprint(api, print));
        if (!sent) return 5;  // the player is gone
    }
}

}  // namespace audio::worker
