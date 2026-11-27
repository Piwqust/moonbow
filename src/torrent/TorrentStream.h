#pragma once
// "torrent://" for libmpv: a custom stream that reads from the torrent engine's memory.
#include <windows.h>

#include <mpv/client.h>

namespace torrent {

// Registers the protocol on a player instance. Call between mpv_create and the first loadfile.
bool RegisterMpvProtocol(HMODULE libmpv, mpv_handle* mpv);

}  // namespace torrent
