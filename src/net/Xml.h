#pragma once
// Reads XML front to back with the system's XmlLite: podcast feeds (PodcastData.cpp) and what TVs answer
// (DlnaData.cpp). No tree and no copy of the text: a feed can be 20 MB of descriptions nobody asked for.
#include <functional>
#include <string>
#include <string_view>

namespace net {

class XmlSink {
public:
    virtual ~XmlSink() = default;
    using Attribute = std::function<std::wstring(const wchar_t* name)>;  // empty when missing
    // `name` with its prefix as written ("itunes:image"); the root is at depth 0. True when Close should
    // bring the element's own text.
    virtual bool Open(int depth, std::wstring_view name, const Attribute& attribute) = 0;
    virtual void Close(int depth, std::wstring_view name, std::wstring& text) = 0;
    bool stop = false;  // set: enough was read
};

// False when the text isn't well-formed to its end; what came before the fault was delivered. A DTD is a
// fault: none of the sources needs one, and entities in it could grow without end.
bool ReadXml(std::string_view bytes, XmlSink& sink);

// Text put inside an element or an attribute.
std::wstring XmlEscape(std::wstring_view text);

}  // namespace net
