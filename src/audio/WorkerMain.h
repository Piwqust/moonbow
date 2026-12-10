#pragma once
// `Moonbow.exe --worker`: the background worker's side of audio/WorkerClient.h. No window, no settings, no
// single-instance logic and no crash dialog; src/main.cpp hands over before anything else starts. It reads
// framed requests (audio/WorkerProtocol.h) from stdin, answers on stdout, and leaves when stdin closes or
// after 30 s without a job. Test-only: --test-crash=<text> and --test-hang=<text> make it crash or hang on a
// song whose file name has that text in it (the player passes them to automation instances only).

#include <string>
#include <vector>

namespace audio::worker {

int RunWorker(const std::vector<std::wstring>& args);

}  // namespace audio::worker
