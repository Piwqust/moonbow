// End-to-end check of torrent streaming without the internet: a seeder on 127.0.0.1 shares a made-up
// two-file torrent, and the engine streams it the way mpv does, with a cache far smaller than the
// content. Also a hand-run seeder for testing the player itself:
//   torrent_test.exe <scratch dir>                        the checks
//   torrent_test.exe <scratch dir> --seed <file>...       seeds the files, prints the magnet, waits
//   torrent_test.exe <scratch dir> --probe <.torrent> <file index> <MB/s> <seconds> [cache MB]
//                                                         plays a file of a real swarm, prints stalls
// Build and run: tests\torrent\build-torrent-test.bat
#include "torrent/TorrentEngine.h"

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_flags.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace lt = libtorrent;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

int failures = 0;

void Check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "  ok  " : " FAIL ", what);
    std::fflush(stdout);
    if (!ok) ++failures;
}

std::vector<char> RandomBytes(size_t size, unsigned seed) {
    std::vector<char> data(size);
    std::mt19937 random(seed);
    for (size_t i = 0; i + 4 <= size; i += 4) {
        const unsigned v = random();
        std::memcpy(data.data() + i, &v, 4);
    }
    return data;
}

void WriteFile(const fs::path& path, const std::vector<char>& data) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write(data.data(), static_cast<std::streamsize>(data.size()));
}

struct Seeder {
    std::unique_ptr<lt::session> session;
    lt::torrent_handle handle;
    std::string torrentFile;  // bencoded
    std::string magnet;       // with this seeder as a peer

    bool Open(const std::vector<char>& encoded, const fs::path& content) {
        lt::settings_pack s;
        s.set_str(lt::settings_pack::listen_interfaces, "127.0.0.1:0");
        s.set_bool(lt::settings_pack::enable_dht, false);
        s.set_bool(lt::settings_pack::enable_lsd, false);
        s.set_bool(lt::settings_pack::enable_upnp, false);
        s.set_bool(lt::settings_pack::enable_natpmp, false);
        s.set_bool(lt::settings_pack::allow_multiple_connections_per_ip, true);
        s.set_int(lt::settings_pack::unchoke_slots_limit, -1);
        session = std::make_unique<lt::session>(lt::session_params(s));
        lt::add_torrent_params p = lt::load_torrent_buffer(encoded);
        p.save_path = content.parent_path().string();
        p.flags |= lt::torrent_flags::seed_mode;
        p.flags &= ~(lt::torrent_flags::paused | lt::torrent_flags::auto_managed);
        lt::error_code ec;
        handle = session->add_torrent(std::move(p), ec);
        if (ec) std::printf("seeding: %s\n", ec.message().c_str());
        return !ec;
    }

    // `content` is a folder; its files make the torrent.
    bool Start(const fs::path& content, int pieceSize) {
        lt::file_storage files;
        lt::add_files(files, content.string());
        lt::create_torrent create(files, pieceSize, lt::create_torrent::v1_only);
        lt::error_code ec;
        lt::set_piece_hashes(create, content.parent_path().string(), ec);
        if (ec) {
            std::printf("hashing: %s\n", ec.message().c_str());
            return false;
        }
        const std::vector<char> encoded = create.generate_buf();
        torrentFile.assign(encoded.begin(), encoded.end());

        // The random TCP port libtorrent takes can fall in a UDP range Windows reserves (Hyper-V),
        // and then it opens no socket: a new session tries another port.
        for (int attempt = 0; attempt < 8; ++attempt) {
            if (!Open(encoded, content)) return false;
            for (int i = 0; i < 40 && session->listen_port() == 0; ++i) std::this_thread::sleep_for(50ms);
            if (session->listen_port() != 0) break;
        }
        if (session->listen_port() == 0) {
            std::printf("the seeder got no listening port\n");
            return false;
        }
        magnet = lt::make_magnet_uri(handle) + "&x.pe=127.0.0.1:" + std::to_string(session->listen_port());
        return true;
    }
};

template <typename F>
bool WaitFor(F done, std::chrono::seconds limit) {
    const auto end = std::chrono::steady_clock::now() + limit;
    while (!done()) {
        if (std::chrono::steady_clock::now() > end) return false;
        std::this_thread::sleep_for(20ms);
    }
    return true;
}

// Reads [from, from + length) and compares it with the original.
bool ReadMatches(torrent::Stream& stream, const std::vector<char>& original, int64_t from, int64_t length) {
    if (stream.Seek(from) != from) return false;
    std::vector<char> buffer(128 * 1024);
    int64_t at = from;
    const int64_t end = std::min<int64_t>(from + length, static_cast<int64_t>(original.size()));
    while (at < end) {
        const int64_t n = stream.Read(buffer.data(), std::min<int64_t>(static_cast<int64_t>(buffer.size()), end - at));
        if (n <= 0 || std::memcmp(buffer.data(), original.data() + at, static_cast<size_t>(n)) != 0) {
            std::printf("        read %lld at %lld\n", static_cast<long long>(n), static_cast<long long>(at));
            return false;
        }
        at += n;
    }
    return true;
}

// A real swarm, played the way mpv plays it: a reader fills a buffer of up to `cacheMb` as fast as
// the engine allows, and playback drains it at `rate` bytes a second. Prints one line a second and
// how many times and how long playback would have stopped. Goes online without a listening port.
int Probe(const fs::path& root, const std::wstring& torrentFile, int fileIndex, double rateMb, int seconds,
          int cacheMb) {
    torrent::Options options;
    options.dir = (root / "probe").wstring();
    fs::remove_all(options.dir);
    fs::create_directories(options.dir);
    options.uploadLimit = 2 << 20;
    // MOONBOW_PROBE_FULL=1: a listening port as in the player (a firewall may ask about it).
    options.network = GetEnvironmentVariableW(L"MOONBOW_PROBE_FULL", nullptr, 0) ? torrent::Network::Full
                                                                                : torrent::Network::Outgoing;
    char proxy[256] = {};  // MOONBOW_PROBE_PROXY=host:port: a SOCKS5 proxy, as Settings › Network sets it
    if (GetEnvironmentVariableA("MOONBOW_PROBE_PROXY", proxy, sizeof proxy)) options.proxy = proxy;
    torrent::Engine& engine = torrent::Engine::Get();
    engine.Start(options);
    std::string hash;
    std::wstring error;
    if (!engine.Add(torrentFile, &hash, &error)) {
        std::printf("not added: %ls\n", error.c_str());
        return 1;
    }
    const auto opened = std::chrono::steady_clock::now();
    std::unique_ptr<torrent::Stream> stream = engine.OpenStream(hash, fileIndex);
    if (!stream) {
        std::printf("no stream for file %d\n", fileIndex);
        return 1;
    }
    const int64_t rate = static_cast<int64_t>(rateMb * 1048576);
    const int64_t cache = static_cast<int64_t>(cacheMb) << 20;
    std::atomic<int64_t> readTo{0};
    std::atomic<int64_t> played{0};
    std::atomic<bool> stop{false};
    std::atomic<double> firstByte{-1};
    std::thread reader([&] {
        std::vector<char> buffer(256 << 10);
        while (!stop) {
            if (readTo - played > cache) {
                std::this_thread::sleep_for(20ms);
                continue;
            }
            const int64_t n = stream->Read(buffer.data(), buffer.size());
            if (n <= 0) return;
            if (firstByte < 0)
                firstByte = std::chrono::duration<double>(std::chrono::steady_clock::now() - opened).count();
            readTo += n;
        }
    });
    // mpv's cache-pause: playback stops on an empty buffer and goes on once `wait` seconds are in.
    const double wait = 1.0;
    bool stalled = true;
    int stalls = 0;
    double stalledFor = 0, playedFor = 0;
    const auto tick = 100ms;
    for (int t = 0; t < seconds * 10; ++t) {
        std::this_thread::sleep_for(tick);
        const int64_t buffered = readTo - played;
        if (stalled) {
            if (firstByte >= 0) stalledFor += 0.1;
            if (buffered >= static_cast<int64_t>(wait * rate)) stalled = false;
        } else if (buffered < rate / 10) {
            stalled = true;
            ++stalls;
        } else {
            played += rate / 10;
            playedFor += 0.1;
        }
        if (t % 10 == 9) {
            const torrent::Status s = engine.StatusOf(hash);
            std::printf("%3ds  down %5.2f MB/s  peers %3d (seeds %3d, known %4d)  buffer %6.1f MB  engine ahead %6.1f "
                        "MB  mem %5.0f MB  %s\n",
                        t / 10 + 1, s.downRate / 1048576.0, s.peers, s.seeds, s.known, buffered / 1048576.0,
                        s.ahead / 1048576.0, s.memory / 1048576.0, stalled ? "STALLED" : "");
            std::fflush(stdout);
        }
        if (fs::exists(root / "stop")) break;
    }
    stop = true;
    stream->Cancel();
    reader.join();
    std::printf("\nfirst byte after %.1f s; played %.0f s, stalled %d times for %.0f s (excluding the start)\n",
                firstByte.load(), playedFor, stalls, stalledFor);
    stream.reset();
    engine.Shutdown();
    fs::remove_all(options.dir);
    return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::printf("usage: torrent_test <scratch dir> [--seed <file>... | --probe <.torrent> <file> <MB/s> <s> [cache MB]]\n");
        return 2;
    }
    const fs::path root = fs::absolute(argv[1]);
    if (argc >= 7 && std::wstring(argv[2]) == L"--probe")
        return Probe(root, argv[3], _wtoi(argv[4]), _wtof(argv[5]), _wtoi(argv[6]), argc > 7 ? _wtoi(argv[7]) : 150);
    const fs::path content = root / "seed" / "Moonbow Test Show";
    fs::remove_all(root / "seed");
    fs::remove_all(root / "engine");
    fs::create_directories(content);

    if (argc > 2 && std::wstring(argv[2]) == L"--seed") {
        for (int i = 3; i < argc; ++i) fs::copy_file(argv[i], content / fs::path(argv[i]).filename());
        Seeder seeder;
        if (!seeder.Start(content, 256 * 1024)) return 1;
        std::ofstream(root / "magnet.txt") << seeder.magnet;
        std::ofstream(root / "test.torrent", std::ios::binary) << seeder.torrentFile;
        std::printf("%s\n", seeder.magnet.c_str());
        std::fflush(stdout);
        // Until <scratch>\stop appears, or ten minutes.
        for (int i = 0; i < 6000 && !fs::exists(root / "stop"); ++i) std::this_thread::sleep_for(100ms);
        return 0;
    }

    constexpr int kPiece = 256 * 1024;
    constexpr int64_t kBudget = 24 << 20;
    const std::vector<char> video = RandomBytes(160 << 20, 1);
    const std::vector<char> subtitle = RandomBytes(60000, 2);
    WriteFile(content / "Show.S01E01.mkv", video);
    WriteFile(content / "Show.S01E01.rus.srt", subtitle);
    Seeder seeder;
    Check(seeder.Start(content, kPiece), "the seeder shares the test torrent on 127.0.0.1");
    if (failures) return 1;

    torrent::Options options;
    options.dir = (root / "engine").wstring();
    options.memoryBytes = kBudget;
    options.network = torrent::Network::Loopback;
    torrent::Engine& engine = torrent::Engine::Get();
    engine.Start(options);

    std::string hash;
    std::wstring error;
    Check(engine.Add(std::wstring(seeder.magnet.begin(), seeder.magnet.end()), &hash, &error), "a magnet link is added");
    engine.Hold(hash, true);
    Check(WaitFor([&] { return engine.Find(hash)->HasMetadata(); }, 30s), "the metadata arrives from the peer");
    if (failures) return 1;
    const torrent::Entry entry = *engine.Find(hash);
    const std::vector<torrent::File> playable = torrent::PlayableFiles(entry);
    Check(playable.size() == 1 && playable[0].size == static_cast<int64_t>(video.size()), "one playable file");
    const std::vector<torrent::File> subs = torrent::CompanionFiles(entry, playable[0], true);
    Check(subs.size() == 1, "its subtitle file is found");

    std::unique_ptr<torrent::Stream> stream = engine.OpenStream(hash, playable[0].index);
    engine.Hold(hash, false);
    Check(stream != nullptr && stream->Size() == static_cast<int64_t>(video.size()), "the stream opens");
    if (!stream) return 1;

    // The whole file in order, watching the cache.
    std::atomic<bool> reading{true};
    std::atomic<int64_t> peak{0};
    std::thread watch([&] {
        while (reading) {
            peak = std::max(peak.load(), engine.StatusOf(hash).memory);
            std::this_thread::sleep_for(20ms);
        }
    });
    const auto started = std::chrono::steady_clock::now();
    const bool all = ReadMatches(*stream, video, 0, static_cast<int64_t>(video.size()));
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    reading = false;
    watch.join();
    Check(all, "all 160 MB read in order match the original");
    std::printf("        %.1f s, %.0f MB/s, cache peak %.1f MB of %d MB allowed\n", seconds, 160 / seconds,
                peak.load() / 1048576.0, static_cast<int>(kBudget >> 20));
    Check(peak.load() > 0 && peak.load() <= kBudget + 24 * kPiece, "the cache stays within its budget");

    // A paused film: the window fills and nothing is wanted. The seed must stay connected, or the
    // next seek would wait for it to come back (libtorrent retries a peer after a minute).
    Check(ReadMatches(*stream, video, 10 << 20, 1 << 20), "a read before the pause");
    std::this_thread::sleep_for(6s);
    std::printf("        after 6 s idle: %d peers\n", engine.StatusOf(hash).peers);
    Check(engine.StatusOf(hash).peers == 1, "the seed stays connected while nothing is wanted");
    const auto sought = std::chrono::steady_clock::now();
    Check(ReadMatches(*stream, video, 120 << 20, 1 << 20) && std::chrono::steady_clock::now() - sought < 5s,
          "a far seek after the pause is served at once");

    // The start has left the cache by now: it must be fetched again.
    Check(ReadMatches(*stream, video, 0, 4 << 20), "seeking back to the start downloads it again");
    std::mt19937 random(7);
    bool seeks = true;
    for (int i = 0; i < 40 && seeks; ++i) {
        const int64_t from = static_cast<int64_t>(random() % (video.size() - 600000));
        seeks = ReadMatches(*stream, video, from, 1 + static_cast<int64_t>(random() % 500000));
    }
    Check(seeks, "40 random seeks read the right bytes");
    Check(ReadMatches(*stream, video, static_cast<int64_t>(video.size()) - 1000, 5000), "the end of the file");
    char one = 0;
    Check(stream->Read(&one, 1) == 0, "reading past the end returns 0");

    // Seek after seek over a slow seeder leaves half-downloaded pieces behind: they must go with the window,
    // or memory grows past the budget with every one (C02).
    seeder.handle.set_upload_limit(4 << 20);
    bool hopped = true;
    for (int i = 0; i < 30 && hopped; ++i)
        hopped = ReadMatches(*stream, video, (static_cast<int64_t>(i * 37 % 80) << 21) + 1, 1);
    seeder.handle.set_upload_limit(0);
    std::this_thread::sleep_for(3s);
    const torrent::Status settled = engine.StatusOf(hash);
    std::printf("        after 30 seeks and 3 s: %.1f MB in memory, %.1f MB of it in unfinished pieces\n",
                settled.memory / 1048576.0, settled.unfinished / 1048576.0);
    Check(hopped, "30 seeks over a slow seeder read the right bytes");
    Check(settled.unfinished == 0 && settled.memory <= kBudget + 2 * kPiece,
          "half-downloaded pieces don't pile up past the budget");

    // A second stream (the subtitles) next to the first.
    std::unique_ptr<torrent::Stream> second = engine.OpenStream(hash, subs[0].index);
    Check(second && ReadMatches(*second, subtitle, 0, static_cast<int64_t>(subtitle.size())),
          "a second file streams beside the first");
    second.reset();

    // A broken proxy: nothing goes on without it, and no new stream opens.
    Check(engine.SetProxy("127.0.0.1"), "a proxy without a port takes the running torrent offline");
    char none = 0;
    Check(stream->Read(&none, 1) == -1 && !engine.StatusOf(hash).online && !engine.OpenStream(hash, playable[0].index),
          "nothing streams while the proxy is broken");
    stream.reset();
    Check(!engine.SetProxy(""), "no proxy again");
    stream = engine.OpenStream(hash, playable[0].index);
    Check(stream && ReadMatches(*stream, video, 0, 1 << 20), "and it streams again");
    if (!stream) return 1;

    // Cancel: with the seeder gone a read waits, and Cancel() ends it.
    seeder.session->pause();
    std::atomic<int64_t> result{12345};
    stream->Seek(80 << 20);
    std::thread blocked([&] {
        std::vector<char> buffer(1 << 20);
        for (int i = 0; i < 64; ++i) {
            const int64_t n = stream->Read(buffer.data(), buffer.size());
            if (n <= 0) {
                result = n;
                return;
            }
        }
    });
    std::this_thread::sleep_for(1500ms);
    const auto cancelledAt = std::chrono::steady_clock::now();
    stream->Cancel();
    blocked.join();
    Check(result == -1 && std::chrono::steady_clock::now() - cancelledAt < 2s, "Cancel() ends a waiting read");
    stream.reset();

    // The list survives a restart, and nothing of the content is on the drive.
    engine.Shutdown();
    int64_t written = 0;
    for (const auto& f : fs::recursive_directory_iterator(root / "engine"))
        if (f.is_regular_file()) written += static_cast<int64_t>(f.file_size());
    std::printf("        the engine's folder holds %lld bytes\n", static_cast<long long>(written));
    Check(written < 200000, "only the list and the .torrent file are on the drive");
    engine.Start(options);
    Check(engine.Find(hash) && engine.Find(hash)->HasMetadata(), "the list loads again with its files");
    engine.Remove(hash);
    Check(!engine.Find(hash), "a torrent can be removed");

    // C05: a list that can't be read is never overwritten; a damaged one is copied first.
    engine.Shutdown();
    const fs::path list = root / "engine" / "list.json";
    const auto contents = [&list] {
        std::ifstream in(list, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    WriteFile(list, std::vector<char>{'{', '"'});
    engine.Start(options);
    bool copied = false;
    for (const auto& f : fs::directory_iterator(root / "engine"))
        copied = copied || f.path().filename().wstring().starts_with(L"list.corrupt-");
    Check(engine.Entries().empty() && copied, "a damaged list is kept as a copy");
    engine.Shutdown();
    const std::string saved = R"({"torrents":[]})";
    WriteFile(list, std::vector<char>(saved.begin(), saved.end()));
    HANDLE locked = CreateFileW(list.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    engine.Start(options);
    CloseHandle(locked);
    std::string added;
    Check(engine.Add(std::wstring(seeder.magnet.begin(), seeder.magnet.end()), &added, &error) && contents() == saved,
          "a list that was locked is not overwritten");
    engine.Shutdown();
    engine.Start(options);
    engine.Reload();
    Check(engine.Entries().empty(), "and is read again next time");

    // A magnet link still waiting for peers, then its .torrent file: the file's metadata is used.
    seeder.session->resume();
    const std::wstring magnet(seeder.magnet.begin(), seeder.magnet.end());
    const std::wstring deadMagnet = magnet.substr(0, magnet.find(L"&x.pe=")) + L"&x.pe=127.0.0.1:1";
    const fs::path torrentFile = root / "seed" / "test.torrent";
    WriteFile(torrentFile, std::vector<char>(seeder.torrentFile.begin(), seeder.torrentFile.end()));
    std::string again;
    Check(engine.Add(deadMagnet, &again, &error) && !engine.Find(again)->HasMetadata(), "a magnet with no peers waits");
    Check(engine.Add(torrentFile.wstring(), &again, &error) && engine.Find(again)->HasMetadata(),
          "its .torrent file brings the file list");
    Check(engine.Add(magnet, &again, &error), "a link with a live peer is added to it");
    stream = engine.OpenStream(again, torrent::PlayableFiles(*engine.Find(again))[0].index);
    Check(stream && ReadMatches(*stream, video, 0, 1 << 20), "and it streams");
    stream.reset();
    engine.Shutdown();

    std::printf(failures ? "\n%d FAILED\n" : "\nall torrent checks passed\n", failures);
    return failures ? 1 : 0;
}
