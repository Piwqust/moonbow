// Tests of src/net/Xml and src/net/PodcastData. Included by core_tests.cpp, inside its anonymous namespace.

const char kFeedSample[] = R"xml(
<?xml version="1.0" encoding="UTF-8"?>
<rss version="2.0" xmlns:itunes="http://www.itunes.com/dtds/podcast-1.0.dtd" xmlns:content="http://purl.org/rss/1.0/modules/content/">
<channel>
  <title>Пример &amp;
     подкаст</title>
  <link>https://a.example</link>
  <itunes:author>Автор</itunes:author>
  <image><url>http://a.example/small.jpg</url><title>not this one</title></image>
  <itunes:image href="http://a.example/cover.jpg"/>
  <item>
    <title>Old one</title><itunes:title>Other</itunes:title>
    <pubDate>Mon, 02 Nov 2026 06:00:00 GMT</pubDate>
    <enclosure url="http://a.example/1.mp3?x=1&amp;y=2" length="1" type="audio/mpeg"/>
    <itunes:duration>1:02:33</itunes:duration>
    <content:encoded><![CDATA[<p>long <b>text</b></p>]]></content:encoded>
  </item>
  <item>
    <title><![CDATA[New <one> & more]]></title>
    <pubDate>Tue, 10 Nov 2026 09:30:00 +0300</pubDate>
    <enclosure url="https://a.example/2.mp4" type="video/mp4"/>
    <itunes:duration>3753</itunes:duration>
  </item>
  <item><title>A page, not an episode</title><pubDate>Tue, 10 Nov 2026 09:30:00 GMT</pubDate></item>
  <item><title>A booklet</title><enclosure url="https://a.example/3.pdf" type="application/pdf"/></item>
</channel></rss>)xml";

void TestPodcastFeed() {
    const auto p = net::ParsePodcast(kFeedSample);
    CHECK(p.has_value());
    if (!p) return;
    CHECK(p->title == L"Пример & подкаст" && p->author == L"Автор" && p->image == L"https://a.example/cover.jpg");
    CHECK(p->episodes.size() == 2);
    if (p->episodes.size() != 2) return;
    CHECK(p->episodes[0].title == L"New <one> & more" && p->episodes[0].duration == 3753);
    CHECK(p->episodes[0].date == 1794292200000LL);  // 2026-11-10 06:30 UTC
    CHECK(p->episodes[1].title == L"Old one" && p->episodes[1].url == L"http://a.example/1.mp3?x=1&y=2" && p->episodes[1].duration == 3753);

    net::Podcast saved = *p;
    saved.etag = "\"abc\"";
    saved.fetched = 1800000000;
    const auto back = net::PodcastFromJson(net::PodcastToJson(saved));
    CHECK(back && back->title == p->title && back->image == p->image && back->etag == saved.etag && back->fetched == saved.fetched);
    CHECK(back && back->episodes.size() == 2 && back->episodes[1].url == p->episodes[1].url && back->episodes[0].date == p->episodes[0].date);
    const auto one = net::PodcastFromJson(net::PodcastToJson(saved), 1);
    CHECK(one && one->episodes.size() == 1);

    // Cut off in the middle: what came before. Not a feed, a DTD, nothing at all: no podcast.
    const std::string feed = kFeedSample;
    const auto cut = net::ParsePodcast(std::string_view(feed).substr(0, feed.find("<item>", feed.find("<item>") + 1) + 20));
    CHECK(cut && cut->episodes.size() == 1);
    CHECK(!net::ParsePodcast("<html><title>Not found</title></html>") && !net::ParsePodcast("") && !net::ParsePodcast("{\"a\":1}"));
    CHECK(!net::ParsePodcast("<!DOCTYPE rss [<!ENTITY a \"aaaa\">]><rss><channel><title>&a;</title></channel></rss>"));
    // An old encoding.
    const auto old = net::ParsePodcast("<?xml version=\"1.0\" encoding=\"Windows-1251\"?><rss><channel><title>\xCA\xE8\xED\xEE</title></channel></rss>");
    CHECK(old && old->title == L"Кино");
    for (size_t n = 0; n < feed.size(); n += 7) net::ParsePodcast(std::string_view(feed).substr(0, n));
}

void TestPodcastParts() {
    CHECK(net::ParseFeedDate(L"Thu, 01 Jan 2026 00:00:00 GMT") == 1767225600000LL);
    CHECK(net::ParseFeedDate(L"1 Jan 2026 00:00 EST") == 1767225600000LL + 5 * 3600000LL);
    CHECK(net::ParseFeedDate(L"Wed, 31 December 2025 21:00:00 -0300") == 1767225600000LL);
    CHECK(net::ParseFeedDate(L"2026-01-01") == 0 && net::ParseFeedDate(L"") == 0 && net::ParseFeedDate(L"Thu, 45 Foo 2026 00:00:00 GMT") == 0);
    CHECK(net::ParseFeedDuration(L"62:33") == 3753 && net::ParseFeedDuration(L" 01:02:33 ") == 3753 && net::ParseFeedDuration(L"") == 0);
    CHECK(net::ParseFeedDuration(L"99999999999999999999") == 0 && net::ParseFeedDuration(L"x") == 0 && net::ParseFeedDuration(L"12.5") == 12);

    CHECK(net::ReadPodcastAddress(L" feed://a.example/rss ").feed == L"https://a.example/rss");
    CHECK(net::ReadPodcastAddress(L"feed:https://a.example/rss").feed == L"https://a.example/rss");
    CHECK(net::ReadPodcastAddress(L"HTTP://a.example/rss?x=1").feed == L"https://a.example/rss?x=1");
    CHECK(net::ReadPodcastAddress(L"https://podcasts.apple.com/ru/podcast/the-daily/id1200361736?i=1").appleId == L"1200361736");
    CHECK(net::ReadPodcastAddress(L"https://podcasts.apple.com/ru/browse").appleId.empty() && net::ReadPodcastAddress(L"https://podcasts.apple.com/ru/browse").feed.empty());
    CHECK(net::ReadPodcastAddress(L"the daily").feed.empty() && net::ReadPodcastAddress(L"https://a b").feed.empty());

    CHECK(net::PodcastSearchUrl(L"  a & б ", L"RU") == L"https://itunes.apple.com/search?media=podcast&limit=40&term=a%20%26%20%D0%B1&country=RU");
    const auto doc = json::Parse(R"({"resultCount":4,"results":[
        {"collectionName":"One","artistName":"A","feedUrl":"http://a.example/1","artworkUrl600":"https://a.example/1.jpg"},
        {"collectionName":"Again","artistName":"A","feedUrl":"https://a.example/1"},
        {"collectionName":"No feed","artistName":"A"}, 5]})");
    const auto found = net::ParsePodcastSearch(*doc);
    CHECK(found.size() == 1 && found[0].title == L"One" && found[0].feed == L"https://a.example/1" && found[0].image == L"https://a.example/1.jpg");
    CHECK(net::XmlEscape(L"a<b>&\"c\"\x01") == L"a&lt;b&gt;&amp;&quot;c&quot;");
}
