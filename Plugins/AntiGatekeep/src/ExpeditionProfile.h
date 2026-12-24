// File: Plugins/AntiGatekeep/src/ExpeditionProfile.h
//
// Reads the weights of PoeFixer's own Expedition planner from <root>/Configs/radar/expedition.json,
// so that both plan alike. Only the profile in use is read, and the file is never written.

#pragma once

#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace ExpProfile {

struct Profile {
    std::string                  Name;
    std::map<std::string, float> RuneWeights;
    std::map<std::string, float> TransferWeights;   // those a rune has of its own
    std::map<std::string, float> TypeWeights;       // only those changed from PoeFixer's defaults
    std::map<std::string, float> RelicMods;
    std::optional<bool>          PriceBoost;
    std::optional<float>         PriceBoostMinDiv;
    std::optional<float>         FinaleBias;
    std::optional<float>         NormalTargetRadius;
};

// The end of the JSON string that opens at `at`, npos when it does not close.
inline size_t StringEnd(std::string_view s, size_t at) {
    for (size_t i = at + 1; i < s.size(); ++i) {
        if (s[i] == '\\') ++i;
        else if (s[i] == '"') return i;
    }
    return std::string_view::npos;
}

// The object or array that opens at `at`, with its brackets; "" when it does not close.
inline std::string_view Block(std::string_view s, size_t at) {
    int depth = 0;
    for (size_t i = at; i < s.size(); ++i) {
        if (s[i] == '"') {
            i = StringEnd(s, i);
            if (i == std::string_view::npos) return {};
        } else if (s[i] == '{' || s[i] == '[') {
            ++depth;
        } else if ((s[i] == '}' || s[i] == ']') && --depth == 0) {
            return s.substr(at, i - at + 1);
        }
    }
    return {};
}

// The raw value of `key` directly in `object`; "" when it has none.
inline std::string_view Value(std::string_view object, std::string_view key) {
    int depth = 0;
    for (size_t i = 0; i < object.size(); ++i) {
        const char c = object[i];
        if (c == '{' || c == '[') { ++depth; continue; }
        if (c == '}' || c == ']') { --depth; continue; }
        if (c != '"') continue;
        const size_t end = StringEnd(object, i);
        if (end == std::string_view::npos) return {};
        const std::string_view text = object.substr(i + 1, end - i - 1);
        i = end;
        size_t next = object.find_first_not_of(" \t\r\n", end + 1);
        if (depth != 1 || text != key || next == std::string_view::npos || object[next] != ':') continue;
        next = object.find_first_not_of(" \t\r\n", next + 1);
        if (next == std::string_view::npos) return {};
        if (object[next] == '{' || object[next] == '[') return Block(object, next);
        if (object[next] == '"') {
            const size_t close = StringEnd(object, next);
            return close == std::string_view::npos ? std::string_view{} : object.substr(next + 1, close - next - 1);
        }
        return object.substr(next, object.find_first_of(",}] \t\r\n", next) - next);
    }
    return {};
}

inline std::optional<float> Number(std::string_view object, std::string_view key) {
    const std::string text(Value(object, key));
    char* end = nullptr;
    const float v = std::strtof(text.c_str(), &end);
    if (text.empty() || end == text.c_str()) return std::nullopt;
    return v;
}

// { "name": number, ... }
inline std::map<std::string, float> Numbers(std::string_view object) {
    std::map<std::string, float> out;
    for (size_t i = object.find('"'); i != std::string_view::npos; i = object.find('"', i)) {
        const size_t end = StringEnd(object, i);
        if (end == std::string_view::npos) break;
        const std::string name(object.substr(i + 1, end - i - 1));
        if (const auto v = Number(object, name)) out[name] = *v;
        i = end + 1;
    }
    return out;
}

inline std::optional<Profile> Parse(std::string_view json) {
    const std::string_view active = Value(json, "ActiveProfile");
    const std::string_view list = Value(json, "Profiles");
    for (size_t i = list.find('{'); i != std::string_view::npos; i = list.find('{', i)) {
        const std::string_view p = Block(list, i);
        if (p.empty()) break;
        i += p.size();
        if (Value(p, "Name") != active) continue;
        Profile out;
        out.Name = active;
        out.RuneWeights = Numbers(Value(p, "RuneWeights"));
        out.TransferWeights = Numbers(Value(p, "RuneTransferWeights"));
        out.TypeWeights = Numbers(Value(p, "TypeWeights"));
        out.RelicMods = Numbers(Value(p, "RelicUp"));
        for (const auto& [mod, weight] : Numbers(Value(p, "RelicDown"))) out.RelicMods[mod] = weight;
        const std::string_view boost = Value(p, "PriceBoost");
        if (boost == "true" || boost == "false") out.PriceBoost = boost == "true";
        out.PriceBoostMinDiv = Number(p, "PriceBoostMinDiv");
        out.FinaleBias = Number(p, "FinaleBias");
        out.NormalTargetRadius = Number(p, "NormalTargetRadius");
        return out;
    }
    return std::nullopt;
}

} // namespace ExpProfile
