// Tests of src/cast/CastData. Included by core_tests.cpp, inside its anonymous namespace.

const char kRendererXml[] = R"xml(<?xml version="1.0"?>
<root xmlns="urn:schemas-upnp-org:device-1-0"><device>
<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>
<friendlyName>Телевизор &amp; Co</friendlyName><modelName>LG TV</modelName><UDN>uuid:1234</UDN>
<serviceList>
<service><serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType><controlURL>/rc/control</controlURL></service>
<service><serviceType>urn:schemas-upnp-org:service:ConnectionManager:1</serviceType><controlURL>/cm/control</controlURL></service>
<service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType><controlURL>av/control</controlURL></service>
</serviceList></device></root>)xml";

void TestCastDlna() {
    const std::string answer = "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nLocation:http://192.168.1.5:1400/d.xml\r\n"
                               "ST: urn:schemas-upnp-org:device:MediaRenderer:1\r\nUSN: x\r\n\r\n";
    CHECK(cast::SsdpLocation(answer) == "http://192.168.1.5:1400/d.xml");
    CHECK(cast::SsdpLocation("NOTIFY * HTTP/1.1\r\nLOCATION: http://a/\r\n\r\n").empty() &&
          cast::SsdpLocation("").empty());
    CHECK(cast::SsdpLocation("HTTP/1.1 200 OK\r\nST: urn:schemas-upnp-org:device:MediaRenderer:1\r\nLOCATION: https://a/\r\n\r\n").empty());

    cast::Device d;
    CHECK(cast::ReadDescription(kRendererXml, "http://192.168.1.5:1400/d.xml", &d));
    CHECK(d.name == L"Телевизор & Co" && d.model == L"LG TV" && d.id == "uuid:1234" && d.host == "192.168.1.5" &&
          d.port == 1400);
    CHECK(d.transport == "http://192.168.1.5:1400/av/control" && d.rendering == "http://192.168.1.5:1400/rc/control");
    std::string elsewhere = kRendererXml;
    elsewhere.replace(elsewhere.find("av/control"), 10, "http://10.0.0.9/av");
    CHECK(!cast::ReadDescription(elsewhere, "http://192.168.1.5:1400/d.xml", &d));  // points at another machine
    CHECK(!cast::ReadDescription("<root/>", "http://192.168.1.5/", &d));

    const std::string call = cast::SoapCall("AVTransport", "Seek", {{"Unit", L"REL_TIME"}, {"Target", L"a<b&c"}});
    CHECK(call.find("<u:Seek xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\"><InstanceID>0</InstanceID><Unit>REL_TIME</Unit><Target>a&lt;b&amp;c</Target></u:Seek>") !=
          std::string::npos);
    const auto values = cast::ReadSoap("<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"x\"><s:Body><u:R xmlns:u=\"y\"><RelTime>0:01:02</RelTime><Empty/>"
                                       "<TrackMetaData>&lt;a&gt;</TrackMetaData></u:R></s:Body></s:Envelope>");
    CHECK(values.at("RelTime") == L"0:01:02" && values.at("TrackMetaData") == L"<a>" && values.count("R") == 0);
    CHECK(cast::DlnaTime(3753.9) == L"1:02:33" && cast::ReadDlnaTime(L"1:02:33") == 3753 &&
          cast::ReadDlnaTime(L"0:00:05.500") == 5.5);
    CHECK(cast::ReadDlnaTime(L"NOT_IMPLEMENTED") == -1 && cast::ReadDlnaTime(L"") == -1);

    cast::Media m;
    m.url = "http://1.2.3.4:5/x/film.mkv?a=1&b=2", m.mime = "video/x-matroska", m.title = L"A & B", m.duration = 60;
    const std::wstring didl = cast::DidlOf(m);
    CHECK(didl.find(L"<dc:title>A &amp; B</dc:title>") != std::wstring::npos &&
          didl.find(L"duration=\"0:01:00.000\"") != std::wstring::npos);
    CHECK(didl.find(L"http-get:*:video/x-matroska:DLNA.ORG_OP=01") != std::wstring::npos &&
          didl.find(L"?a=1&amp;b=2</res>") != std::wstring::npos);
}

// A Chromecast's answer, made the way the devices send it: PTR, then SRV and TXT with names that point back.
std::string MdnsSample() {
    std::string p("\0\0\x84\0\0\0\0\1\0\0\0\2", 12);
    auto label = [](const std::string& s) { return static_cast<char>(s.size()) + s; };
    auto record = [&](const std::string& name, char type, const std::string& data) {
        return name + std::string(1, '\0') + type + std::string("\0\1\0\0\0\x78", 6) +
            static_cast<char>(data.size() >> 8) + static_cast<char>(data.size()) + data;
    };
    const size_t service = p.size();
    const std::string base = label("_googlecast") + label("_tcp") + label("local") + '\0';
    const std::string back = std::string{static_cast<char>(0xC0), static_cast<char>(service)};
    const std::string own = label("Chromecast-abc") + back;
    p += record(base, 12, own);
    const size_t at = p.size() - own.size();
    const std::string me = std::string{static_cast<char>(0xC0), static_cast<char>(at)};
    p += record(me, 33, std::string("\0\0\0\0\x1F\x49", 6) + label("abc") + '\0');
    p += record(me, 16, label("id=abc") + label("fn=Гостиная") + label("md=Chromecast Ultra") + label("ca=201221"));
    return p;
}

void TestCastChromecast() {
    const std::string packet = MdnsSample();
    const auto found = cast::ReadMdns(packet, "192.168.1.7");
    CHECK(found.size() == 1);
    if (found.size() == 1)
        CHECK(found[0].name == L"Гостиная" && found[0].model == L"Chromecast Ultra" && found[0].host == "192.168.1.7" &&
              found[0].port == 8009 && found[0].video && found[0].id == "abc");
    for (size_t n = 0; n < packet.size(); ++n) cast::ReadMdns(std::string_view(packet).substr(0, n), "x");  // cut off anywhere
    std::string loop = packet.substr(0, 12) + "\xC0\x0C";  // a name that points at itself
    CHECK(cast::ReadMdns(loop, "x").empty() && cast::ReadMdns(cast::MdnsQuery(), "x").empty());

    const cast::CastMessage m{"sender-0", "receiver-0", "urn:x-cast:com.google.cast.receiver",
                              "{\"type\":\"PING\",\"t\":\"" + std::string(300, 'x') + "\"}"};
    const std::string packed = cast::PackMessage(m);
    CHECK(static_cast<uint8_t>(packed[2]) == (packed.size() - 4) >> 8 && static_cast<uint8_t>(packed[3]) ==
          ((packed.size() - 4) & 0xFF));
    cast::CastMessage back;
    CHECK(cast::UnpackMessage(std::string_view(packed).substr(4), &back));
    CHECK(back.source == m.source && back.destination == m.destination && back.space == m.space && back.payload ==
          m.payload);
    for (size_t n = 4; n < packed.size(); ++n)  // cut off: damaged, or (between two fields) without its text
        CHECK(!cast::UnpackMessage(std::string_view(packed).substr(4, n - 4), &back) || back.payload.empty());

    cast::Media media;
    media.url = "http://a/b.mp4", media.mime = "video/mp4", media.title = L"Фильм", media.start = 12.5,
        media.duration = 100;
    const auto load = json::Parse(cast::LoadRequest(media, "S", 7));
    CHECK(load && load->GetNumber("currentTime") == 12.5 && load->Find("media")->GetString("streamType") ==
          "BUFFERED" &&
          load->Find("media")->Find("metadata")->GetWString("title") == L"Фильм");
    cast::Status s;
    int64_t session = 0;
    CHECK(cast::ReadMediaStatus(R"({"type":"MEDIA_STATUS","status":[{"mediaSessionId":3,"playerState":"PAUSED","currentTime":4.5}]})", &s, &session));
    CHECK(s.state == cast::Status::State::Paused && s.position == 4.5 && session == 3);
    CHECK(cast::ReadMediaStatus(R"({"status":[{"playerState":"IDLE","idleReason":"FINISHED"}]})", &s, &session) && s.state == cast::Status::State::Ended && session == 3);
    CHECK(cast::ReadMediaStatus(R"({"status":[{"playerState":"IDLE","idleReason":"ERROR"}]})", &s, &session) && s.state == cast::Status::State::Failed);
    CHECK(!cast::ReadMediaStatus(R"({"status":[]})", &s, &session) && !cast::ReadMediaStatus("x", &s, &session));
}

void TestCastFiles() {
    cast::Device tv, stick, modern;
    stick.kind = modern.kind = cast::Device::Kind::Chromecast;
    stick.model = L"Chromecast", modern.model = L"Google TV Streamer";
    const cast::Source plain{L"C:\\a.mp4", L"h264", L"High", L"aac", false};
    CHECK(!cast::NeedsConverting(plain, tv) && !cast::NeedsConverting(plain, stick));
    const cast::Source hevc{L"C:\\a.MKV", L"hevc", L"Main 10", L"eac3", false};
    CHECK(!cast::NeedsConverting(hevc, tv) && cast::NeedsConverting(hevc, stick) &&
          cast::NeedsConverting(hevc, modern));  // the sound
    CHECK(!cast::NeedsConverting({L"a.mkv", L"hevc", L"Main 10", L"aac", false}, modern) &&
          cast::NeedsConverting({L"a.mkv", L"hevc", L"Main 10", L"aac", false}, stick));
    CHECK(cast::NeedsConverting({L"a.mkv", L"h264", L"High 10", L"aac", false}, tv) &&
          cast::NeedsConverting({L"a.mkv", L"h264", L"High", L"dts", false}, tv));
    CHECK(cast::NeedsConverting({L"a.avi", L"mpeg4", L"", L"mp3", false}, stick) &&
          !cast::NeedsConverting({L"a.avi", L"mpeg4", L"", L"mp3", false}, tv));
    CHECK(cast::NeedsConverting({L"a.mp4", L"h264", L"High", L"aac", true}, tv) &&
          cast::NeedsConverting({L"dvd://1", L"mpeg2video", L"", L"ac3", false}, tv));
    CHECK(!cast::NeedsConverting({L"https://a.example/x.mp3?t=a/b.c", L"", L"", L"mp3", false}, stick) &&
          cast::MimeOf(L"https://a.example/x.mp3?t=a/b.c") == "audio/mpeg");
    CHECK(cast::NeedsConverting({L"a.m4a", L"", L"", L"alac", false}, stick) && cast::MimeOf(L"C:\\a.b\\c").empty());

    uint64_t a = 0, b = 0;
    CHECK(cast::ReadRange("bytes=0-", 100, &a, &b) && a == 0 && b == 99);
    CHECK(cast::ReadRange("bytes=10-19", 100, &a, &b) && a == 10 && b == 19);
    CHECK(cast::ReadRange("bytes=90-500", 100, &a, &b) && a == 90 && b == 99);
    CHECK(cast::ReadRange("bytes=-30", 100, &a, &b) && a == 70 && b == 99);
    for (const char* bad : {"", "bytes=", "bytes=100-", "bytes=5-2", "bytes=a-b", "bytes=0-1,5-6", "items=0-1",
                            "bytes=-0"}) CHECK(!cast::ReadRange(bad, 100, &a, &b));
}
