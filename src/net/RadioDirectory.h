#pragma once
// The station directory on the network (radio-browser.info): the requests behind Network › Radio ›
// Find stations (app/library/LibRadio.cpp). Off until privacy.radioDirectory is on; nothing is asked
// before the page opens, and a page that is closed asks for nothing.
//
// UI thread only. Each call asks one of the directory's servers (the next one when it does not
// answer, up to RadioServers::kTries) and calls `done` later on the UI thread, exactly once, never
// inside the call. `ok` is false when no server gave a usable answer; the lists are then empty.
#include "net/RadioData.h"

#include <functional>
#include <vector>

namespace net::radio {

bool On();  // privacy.radioDirectory

// `more`: the answer was a full page, so asking again with the next offset may bring more stations
// (the stations the list drops as unplayable still count towards a full page).
void Search(const RadioQuery& query, std::function<void(bool ok, std::vector<RadioStation> stations, bool more)> done);
void Countries(std::function<void(bool ok, std::vector<RadioCountry> countries)> done);
void Tags(std::function<void(bool ok, std::vector<RadioTag> tags)> done);

}  // namespace net::radio
