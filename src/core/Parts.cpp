#include "Parts.h"

namespace parts {

const char* const kKeys[kCount] = {"general.partVideos", "general.partMusic",    "general.partPlaylists", "general.partTv",
                                   "general.partOnline", "general.partTorrents", "general.partMeters",    "colorist.enabled"};

Set Get(const Config& c) {
    Set s;
    for (int i = 0; i < kCount; ++i) s[i] = c.GetBool(kKeys[i]);
    return s;
}

void Apply(Config& c, const Set& s) {
    for (int i = 0; i < kCount; ++i) c.SetBool(kKeys[i], s[i]);
}

Set Preset(int level) {
    Set s;
    if (level >= 3) return s.set();
    if (level == 2)
        for (Part p : {Videos, Music, Playlists, Tv}) s.set(p);
    return s;
}

int Level(const Set& s) {
    for (int level = 1; level <= 3; ++level)
        if (s == Preset(level)) return level;
    return 0;
}

bool Library(const Set& s) {
    return s[Videos] || s[Music] || s[Playlists] || s[Online] || s[Torrents];
}

}  // namespace parts
