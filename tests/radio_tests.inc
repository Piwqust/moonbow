// Tests of src/net/RadioData: the station directory's answers, request paths and server fallback.
// Included by core_tests.cpp, inside its anonymous namespace.
//
// The samples are answers of radio-browser.info (de1.api.radio-browser.info, 2026-12-10) with the
// fields Moonbow never reads dropped or shortened; the odd ones below them are made up.

const char kRadioSearchSample[] = R"json([
{"changeuuid":"d39709a9-5970-4889-b6c8-48868be94d88","stationuuid":"63688c44-e90b-11e8-a471-52543be04c81","serveruuid":null,"name":"РАДИО ВАНЯ","url":"https://icecast-radiovanya.cdnvideo.ru/radiovanya","url_resolved":"https://icecast-radiovanya.cdnvideo.ru/radiovanya","homepage":"http://www.radiovanya.ru/","favicon":"","tags":"pop","country":"The Russian Federation","countrycode":"RU","iso_3166_2":"","state":"","language":"russian","languagecodes":"ru","votes":59314,"codec":"AAC+","bitrate":64,"hls":0,"lastcheckok":1,"clickcount":291,"clicktrend":291,"ssl_error":0,"geo_lat":null,"geo_long":null,"geo_distance":null,"has_extended_info":false},
{"changeuuid":"c1317023-ac44-47c3-8386-a9a25156e3d2","stationuuid":"964da270-0601-11e8-ae97-52543be04c81","serveruuid":null,"name":"Радио Русские Песни","url":"http://listen.rusongs.ru/ru-mp3-128","url_resolved":"http://listen.rusongs.ru/ru-mp3-128","homepage":"http://rusongs.ru/","favicon":"","tags":"russian pop","country":"The Russian Federation","countrycode":"RU","votes":55997,"codec":"MP3","bitrate":128,"hls":0,"lastcheckok":1,"has_extended_info":false}
])json";

const char kRadioOddSample[] = R"json([
{"name":"  Spaced Name \n","url":"https://a.example/live","url_resolved":"","codec":"UNKNOWN","bitrate":-1,"votes":3},
{"name":"No address","url":"rtmp://a.example/live","url_resolved":""},
{"name":"","url":"https://b.example/x","url_resolved":"https://b.example/x"},
{"name":"Spaces in the address","url":"https://c.example/a b","url_resolved":""},
{"name":"Playlist resolved","url":"https://d.example/list.pls","url_resolved":"HTTPS://d.example/stream"},
17, null, "text"
])json";

const char kRadioCountriesSample[] = R"json([
{"name":"Andorra","iso_3166_1":"AD","stationcount":8},
{"name":"The United Arab Emirates","iso_3166_1":"AE","stationcount":654},
{"name":"Afghanistan","iso_3166_1":"AF","stationcount":98},
{"name":"Zimbabwe","iso_3166_1":"ZW","stationcount":27},
{"name":"","iso_3166_1":"XX","stationcount":3},
{"name":"No code","iso_3166_1":"","stationcount":3},
{"name":"Empty","iso_3166_1":"EE","stationcount":0}
])json";

const char kRadioTagsSample[] = R"json([
{"name":"pop","stationcount":5357},{"name":"usa","stationcount":4962},{"name":"united states","stationcount":4482},
{"name":"music","stationcount":3604},{"name":"south-america","stationcount":3068},{"name":"rock","stationcount":2855}
])json";

// What /json/servers answers: one record per address, so a name comes twice (IPv4 and IPv6).
const char kRadioServersSample[] = R"json([
{"ip":"91.98.4.78","name":"de1.api.radio-browser.info"},
{"ip":"2a01:4f8:1c1d:699::1","name":"de1.api.radio-browser.info"},
{"ip":"10.0.0.1","name":"FI1.api.radio-browser.info"},
{"ip":"10.0.0.2","name":"radio-browser.info.example.com"},
{"ip":"10.0.0.3","name":"de2.api.radio-browser.info/path"},
{"ip":"10.0.0.4","name":".radio-browser.info"},
{"ip":"10.0.0.5"}
])json";

std::vector<net::RadioStation> RadioStations(const char* text) {
    const auto doc = json::Parse(text);
    CHECK(doc.has_value());
    return doc ? net::ParseRadioStations(*doc) : std::vector<net::RadioStation>{};
}

void TestRadioParse() {
    const auto s = RadioStations(kRadioSearchSample);
    CHECK(s.size() == 2);
    if (s.size() == 2) {
        CHECK(s[0].name == L"РАДИО ВАНЯ");
        CHECK(s[0].url == L"https://icecast-radiovanya.cdnvideo.ru/radiovanya");
        CHECK(s[0].codec == L"AAC+" && s[0].bitrate == 64 && s[0].votes == 59314);
        CHECK(s[0].country == L"Russian Federation" && s[0].countryCode == L"RU" && s[0].tags == L"pop");  // "The" left off
        CHECK(s[0].uuid == L"63688c44-e90b-11e8-a471-52543be04c81");
        CHECK(s[1].name == L"Радио Русские Песни" && s[1].url == L"http://listen.rusongs.ru/ru-mp3-128");
        CHECK(s[1].codec == L"MP3" && s[1].bitrate == 128);
    }

    // Stray spaces go; no playable address (another scheme, none, a space in it) or no name drops
    // the record; the resolved address wins over the given one; unknown codec and bitrate stay empty.
    const auto odd = RadioStations(kRadioOddSample);
    CHECK(odd.size() == 2);
    if (odd.size() == 2) {
        CHECK(odd[0].name == L"Spaced Name" && odd[0].url == L"https://a.example/live");
        CHECK(odd[0].codec.empty() && odd[0].bitrate == 0 && odd[0].votes == 3);
        CHECK(odd[1].name == L"Playlist resolved" && odd[1].url == L"HTTPS://d.example/stream");
    }
    CHECK(net::ParseRadioStations(json::Value::MakeObject()).empty());  // an error answer is an object

    const auto countries = json::Parse(kRadioCountriesSample);
    CHECK(countries.has_value());
    if (countries) {
        const auto c = net::ParseRadioCountries(*countries);
        CHECK(c.size() == 4);  // no name, no code or no station: dropped; by name, "The" left off
        if (c.size() == 4) {
            CHECK(c[0].code == L"AF" && c[0].name == L"Afghanistan" && c[0].stations == 98);
            CHECK(c[1].name == L"Andorra" && c[2].name == L"United Arab Emirates" && c[3].code == L"ZW");
        }
    }
    const auto tags = json::Parse(kRadioTagsSample);
    CHECK(tags.has_value());
    if (tags) {
        const auto t = net::ParseRadioTags(*tags);
        CHECK(t.size() == 6 && t[0].name == L"pop" && t[0].stations == 5357 && t[2].name == L"united states");
    }

    const auto servers = json::Parse(kRadioServersSample);
    CHECK(servers.has_value());
    if (servers) {
        const auto v = net::ParseRadioServers(*servers);
        CHECK(v.size() == 2);  // once each, lower case; a name outside radio-browser.info or with a path is refused
        if (v.size() == 2) CHECK(v[0] == L"https://de1.api.radio-browser.info" && v[1] == L"https://fi1.api.radio-browser.info");
    }
}

void TestRadioPath() {
    CHECK(net::RadioSearchPath({}) == L"/json/stations/search?hidebroken=true&order=votes&reverse=true&limit=50&offset=0");

    // Cyrillic, a space, "&" and "/" in the text go through as UTF-8 percent escapes, never as separators.
    net::RadioQuery q;
    q.text = L"Кино & AC/DC";
    CHECK(net::RadioSearchPath(q) ==
          L"/json/stations/search?name=%D0%9A%D0%B8%D0%BD%D0%BE%20%26%20AC%2FDC&hidebroken=true&order=votes&reverse=true&limit=50&offset=0");

    q = {L"jazz", L"DE", L"smooth jazz", 100};
    CHECK(net::RadioSearchPath(q) ==
          L"/json/stations/search?name=jazz&countrycode=DE&tag=smooth%20jazz&tagExact=true&hidebroken=true&order=votes&reverse=true&limit=50&offset=100");

    // Only a two-letter code, a text of blanks and a negative offset are not sent as they are.
    q = {L" \t ", L"Germany", {}, -50};
    CHECK(net::RadioSearchPath(q) == net::RadioSearchPath({}));
    q = {{}, L"ДЕ", {}, 0};
    CHECK(net::RadioSearchPath(q) == net::RadioSearchPath({}));
    q = {std::wstring(300, L'a'), {}, {}, 0};
    const std::wstring long300 = net::RadioSearchPath(q);
    CHECK(long300.find(L"name=" + std::wstring(100, L'a') + L"&") != std::wstring::npos && long300.find(std::wstring(101, L'a')) == std::wstring::npos);
}

void TestRadioServers() {
    net::RadioServers pool;
    CHECK(pool.Empty() && pool.Current().empty() && !pool.Failed());

    // A name twice counts once. Three tries at most, then the failure is reported; the next request
    // begins with a server nobody asked yet.
    pool.Set({L"A", L"B", L"A", L"C", L"D"});
    CHECK(!pool.Empty() && pool.Current() == L"A");
    CHECK(pool.Failed() && pool.Current() == L"B");
    CHECK(pool.Failed() && pool.Current() == L"C");
    CHECK(!pool.Failed() && pool.Current() == L"D");

    // The start is where `first` says (wrapping); two servers are two tries.
    pool.Set({L"A", L"B"}, 3);
    CHECK(pool.Current() == L"B");
    CHECK(pool.Failed() && pool.Current() == L"A");
    CHECK(!pool.Failed() && pool.Current() == L"B");

    // The one that answered stays; a failure later starts the count again.
    pool.Set({L"A", L"B", L"C"});
    CHECK(pool.Failed() && pool.Current() == L"B");
    pool.Worked();
    CHECK(pool.Current() == L"B");
    CHECK(pool.Failed() && pool.Failed() && !pool.Failed());

    // A single server has nobody to fall back to.
    pool.Set({L"A"});
    CHECK(!pool.Failed() && pool.Current() == L"A");
}

void TestRadioDirectory() {
    TestRadioParse();
    TestRadioPath();
    TestRadioServers();
}
