#pragma once
// The parts of Moonbow a person can do without, chosen at the first run and in Settings > General > What's in
// Moonbow. A part that is off is gone from the sidebar, the menus, the commands and Settings, and does no work;
// what it stored stays for when it is turned on again. Playing files needs none of them.

#include "Config.h"

#include <bitset>

namespace parts {

enum Part { Videos, Music, Playlists, Tv, Online, Torrents, Meters, Colorist, kCount };

// Their switches, in the order they are listed. Labels, icons and one-line summaries are the settings rows' own.
extern const char* const kKeys[kCount];

using Set = std::bitset<kCount>;

Set Get(const Config& c);
void Apply(Config& c, const Set& s);

// The three answers of the first run: 1 only the player, 2 with a library, 3 everything.
Set Preset(int level);
int Level(const Set& s);  // 0: a set of one's own

// Any part that has pages to browse. Without one there is no sidebar and no library, only the player.
bool Library(const Set& s);

}  // namespace parts
