#include "Xml.h"  // relative: the unit tests build it without /I src

#include <windows.h>
#include <objbase.h>  // before xmllite.h, which counts on it
#include <xmllite.h>

#include <algorithm>
#include <vector>

namespace net {

namespace {

// The bytes as a stream, without a copy. Lives on the stack of ReadXml, longer than the reader.
class Bytes final : public ISequentialStream {
public:
    explicit Bytes(std::string_view s) : s_(s) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        *out = iid == __uuidof(IUnknown) || iid == __uuidof(ISequentialStream) ? this : nullptr;
        return *out ? S_OK : E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE Read(void* buf, ULONG n, ULONG* read) override {
        const size_t take = std::min<size_t>(n, s_.size());
        memcpy(buf, s_.data(), take);
        s_.remove_prefix(take);
        if (read) *read = static_cast<ULONG>(take);
        return take == n ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Write(const void*, ULONG, ULONG*) override { return E_NOTIMPL; }

private:
    std::string_view s_;
};

// XmlLite itself knows UTF-8 and UTF-16. The code page of an older declaration, 0 when none is needed.
UINT DeclaredCodePage(std::string_view bytes) {
    std::string head(bytes.substr(0, 120));
    std::transform(head.begin(), head.end(), head.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    const size_t end = head.find("?>");
    if (end == std::string::npos) return 0;
    head.resize(end);
    for (const auto& [name, page] : {std::pair{"windows-1251", 1251u}, {"windows-1252", 1252u}, {"windows-1250", 1250u},
                                     {"iso-8859-1", 1252u}, {"koi8-r", 20866u}, {"us-ascii", 1252u}})
        if (head.find(name) != std::string::npos) return page;
    return 0;
}

struct ReaderHolder {
    IXmlReader* p = nullptr;
    ~ReaderHolder() {
        if (p) p->Release();
    }
};

}  // namespace

bool ReadXml(std::string_view bytes, XmlSink& sink) {
    // Some feeds begin with an empty line, which no XML may.
    const size_t first = bytes.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return false;
    bytes.remove_prefix(first);
    std::string converted;
    if (const UINT page = DeclaredCodePage(bytes)) {
        std::wstring wide(bytes.size(), L'\0');
        wide.resize(static_cast<size_t>(MultiByteToWideChar(page, 0, bytes.data(), static_cast<int>(bytes.size()), wide.data(), static_cast<int>(wide.size()))));
        wide.erase(0, wide.find(L"?>") + 2);  // the declaration names the old encoding
        converted = "\xEF\xBB\xBF";
        converted.resize(3 + static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr)));
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), converted.data() + 3, static_cast<int>(converted.size() - 3), nullptr, nullptr);
        bytes = converted;
    }
    ReaderHolder r;
    Bytes stream(bytes);
    if (FAILED(CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<void**>(&r.p), nullptr)) || FAILED(r.p->SetInput(&stream))) return false;

    struct Level {
        std::wstring name, text;
        bool wanted = false;
    };
    std::vector<Level> open;
    const XmlSink::Attribute attribute = [&](const wchar_t* name) -> std::wstring {
        const wchar_t* value = nullptr;
        UINT n = 0;
        std::wstring out;
        // By the name as written ("sec:ex"); attributes here have no prefix, but a walk is as short.
        for (HRESULT hr = r.p->MoveToFirstAttribute(); hr == S_OK; hr = r.p->MoveToNextAttribute()) {
            const wchar_t* at = nullptr;
            if (SUCCEEDED(r.p->GetQualifiedName(&at, nullptr)) && wcscmp(at, name) == 0 && SUCCEEDED(r.p->GetValue(&value, &n))) {
                out.assign(value, n);
                break;
            }
        }
        r.p->MoveToElement();
        return out;
    };
    auto close = [&] {
        Level level = std::move(open.back());
        open.pop_back();
        if (level.wanted) sink.Close(static_cast<int>(open.size()), level.name, level.text);
    };
    XmlNodeType type = XmlNodeType_None;
    HRESULT hr = S_OK;
    while (!sink.stop && (hr = r.p->Read(&type)) == S_OK) {
        if (type == XmlNodeType_Element) {
            const wchar_t* name = nullptr;
            UINT n = 0;
            r.p->GetQualifiedName(&name, &n);
            const bool empty = r.p->IsEmptyElement() != FALSE;
            open.push_back({std::wstring(name, n), {}, false});
            open.back().wanted = sink.Open(static_cast<int>(open.size()) - 1, open.back().name, attribute);
            if (empty) close();
        } else if (type == XmlNodeType_EndElement && !open.empty()) {
            close();
        } else if ((type == XmlNodeType_Text || type == XmlNodeType_CDATA) && !open.empty() && open.back().wanted) {
            const wchar_t* text = nullptr;
            UINT n = 0;
            if (SUCCEEDED(r.p->GetValue(&text, &n))) open.back().text.append(text, n);
        }
    }
    return sink.stop || hr == S_FALSE;
}

std::wstring XmlEscape(std::wstring_view text) {
    std::wstring out;
    out.reserve(text.size() + 16);
    for (wchar_t c : text) {
        if (c == L'&') out += L"&amp;";
        else if (c == L'<') out += L"&lt;";
        else if (c == L'>') out += L"&gt;";
        else if (c == L'"') out += L"&quot;";
        else if (c >= 0x20 || c == L'\t' || c == L'\n') out += c;
    }
    return out;
}

}  // namespace net
