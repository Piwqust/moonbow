#pragma once
// Line-delimited JSON protocol for external IPC control (Named Pipe / local automation).

#include "core/Json.h"

#include <optional>
#include <string>
#include <string_view>

namespace net {

struct IpcRequest {
    std::string cmd;
    double num = 0;
    bool hasNum = false;
    bool flag = false;
    bool hasFlag = false;
    bool relative = false;
    std::wstring path;
};

inline std::optional<IpcRequest> ParseIpcLine(std::string_view line) {
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t' || line.front() == '\r' || line.front() == '\n'))
        line.remove_prefix(1);
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r' || line.back() == '\n'))
        line.remove_suffix(1);
    if (line.empty()) return std::nullopt;

    const std::optional<json::Value> doc = json::Parse(line);
    if (!doc || !doc->IsObject()) return std::nullopt;
    const std::string cmd = doc->GetString("cmd");
    if (cmd.empty()) return std::nullopt;

    IpcRequest req;
    req.cmd = cmd;
    if (const json::Value* sec = doc->Find("seconds"); sec && sec->IsNumber()) {
        req.num = sec->AsNumber();
        req.hasNum = true;
    } else if (const json::Value* val = doc->Find("value"); val && val->IsNumber()) {
        req.num = val->AsNumber();
        req.hasNum = true;
    }
    if (const json::Value* val = doc->Find("value"); val && val->IsBool()) {
        req.flag = val->AsBool();
        req.hasFlag = true;
    } else if (const json::Value* fl = doc->Find("flag"); fl && fl->IsBool()) {
        req.flag = fl->AsBool();
        req.hasFlag = true;
    }
    req.relative = doc->GetBool("relative", false);
    if (const json::Value* p = doc->Find("path"); p && p->IsString()) req.path = p->AsWString();
    return req;
}

inline std::string FormatIpcReply(bool ok, const json::Value& data = {}, std::string_view error = {}) {
    json::Value doc = json::Value::MakeObject();
    doc.Set("ok", ok);
    if (!error.empty()) doc.Set("error", std::string(error));
    if (!data.IsNull()) doc.Set("data", data);
    return json::Serialize(doc, false) + "\n";
}

}  // namespace net
