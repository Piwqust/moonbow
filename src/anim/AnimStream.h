#pragma once
// "anim://" for libmpv: a vector animation (anim/Animation.h) as a raw video (YUV4MPEG2) that is drawn while it is read.
// Every frame has the same size, so a seek is only another offset, and all the player does with a video works.
#include <windows.h>

#include <mpv/client.h>

#include <cstdint>
#include <string>

struct mpv_stream_cb_info;

namespace anim {

// Registers the protocol on a player instance. Call between mpv_create and the first loadfile.
bool RegisterMpvProtocol(HMODULE libmpv, mpv_handle* mpv);
// What mpv calls for a name of the protocol (mpv/stream_cb.h); for the tests.
int OpenStream(void*, char* uri, mpv_stream_cb_info* info);

// The name mpv takes for a local file: "anim://|<path>" for an animation, else library::LongPath.
// `flat`: on white, for what can't show transparency (a saved clip, the preview over the seek bar).
// `side`: the short side in pixels, 0 = the full size.
std::wstring MpvPath(const std::wstring& path, bool flat = false, int side = 0);
// The file's own path back from mpv's name for it.
std::wstring PlainPath(const std::wstring& mpvPath);

// A frame of w * h premultiplied BGRA pixels as the planes of 4:4:4 full-range video: Y, U, V and, unless `flat`
// puts it on white, the transparency. In the colours mpv expects of this size.
void ToPlanes(const uint32_t* px, int w, int h, bool flat, uint8_t* out);

}  // namespace anim
