#pragma once
// A named pipe for mpv's ao=pcm to write its sound into (ao-pcm-file=\\.\pipe\...). The decoded sound
// goes straight to this process's memory and never to a file: 190 KB for every second of sound, 46 MB
// for a four-minute song, over 100 MB for the intro finder's windows. A thread of its own reads the pipe
// and hands each chunk to `sink` as it comes, so a song is never held whole either.

#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>
#include <thread>

namespace audio {

class PcmPipe {
public:
    using Sink = std::function<void(const uint8_t* data, size_t size)>;  // runs on the pipe's thread

    explicit PcmPipe(Sink sink);
    ~PcmPipe();
    PcmPipe(const PcmPipe&) = delete;
    PcmPipe& operator=(const PcmPipe&) = delete;

    bool Ok() const { return pipe_ != INVALID_HANDLE_VALUE; }
    const std::wstring& Path() const { return path_; }  // for ao-pcm-file
    // After mpv_terminate_destroy (which closes mpv's end): waits until all that mpv wrote has reached the
    // sink. Also ends the wait of a pipe mpv never opened.
    void Finish();

private:
    void Read();

    HANDLE pipe_ = INVALID_HANDLE_VALUE;
    HANDLE stop_ = nullptr;
    std::wstring path_;
    Sink sink_;
    std::thread thread_;
};

}  // namespace audio
