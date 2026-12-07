// File: Plugins/ZonePathRadar/src/ZonePathSettings.h
//
// Settings + target rule persistence for ZonePathRadar (SDK v6).
// Persists to <PluginDirectory>/config/settings.json and config/targets.json.

#pragma once

#include <imgui.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

struct TargetRule {
    std::string Area;     // "*" or wildcard matched against Game.GetAreaId()
    std::string Kind;     // "room" (GetAreaRooms) or "tgt" (EnumerateTgtLocations)
    std::string Pattern;  // wildcard pattern, e.g. "*Exit*"
    std::string Label;    // display label on the map
};

struct ZonePathSettings {
    bool  DrawPathLines      = true;
    bool  DrawTargetLabels   = true;
    bool  UseAutoHeuristic   = true;
    bool  DrawTransitions    = true;
    bool  DrawWalkable       = false;
    float LineThickness      = 2.5f;

    bool  ShowLevelingHud    = true;
    bool  LockLevelingHud    = true;
    bool  ShowOptionalSteps  = true;
    bool  HideCompletedSteps = false;
    float LevelingHudAlpha   = 0.78f;

    ImVec4 PathLineColor    { 0.10f, 0.95f, 0.45f, 0.95f };
    ImVec4 TargetDotColor   { 1.00f, 0.85f, 0.15f, 1.00f };
    ImVec4 TransitionColor  { 0.80f, 0.40f, 1.00f, 1.00f };
    ImVec4 WalkableColor    { 1.00f, 1.00f, 1.00f, 0.55f };

    std::vector<TargetRule> Rules;

    void Save(const std::filesystem::path& directory) const;
    void Load(const std::filesystem::path& directory);
    void LoadRules(const std::filesystem::path& directory);
    void WriteDefaultRules(const std::filesystem::path& path) const;
};

inline void ZonePathSettings::Save(const std::filesystem::path& directory) const {
    const std::filesystem::path p = directory / "config" / "settings.json";
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(p);
    if (!out.is_open()) return;
    out << "{\n";
    out << "  \"DrawPathLines\": "    << (DrawPathLines    ? "true" : "false") << ",\n";
    out << "  \"DrawTargetLabels\": " << (DrawTargetLabels ? "true" : "false") << ",\n";
    out << "  \"UseAutoHeuristic\": " << (UseAutoHeuristic ? "true" : "false") << ",\n";
    out << "  \"DrawTransitions\": "  << (DrawTransitions  ? "true" : "false") << ",\n";
    out << "  \"DrawWalkable\": "       << (DrawWalkable       ? "true" : "false") << ",\n";
    out << "  \"LineThickness\": "      << LineThickness << ",\n";
    out << "  \"ShowLevelingHud\": "    << (ShowLevelingHud    ? "true" : "false") << ",\n";
    out << "  \"LockLevelingHud\": "    << (LockLevelingHud    ? "true" : "false") << ",\n";
    out << "  \"ShowOptionalSteps\": "  << (ShowOptionalSteps  ? "true" : "false") << ",\n";
    out << "  \"HideCompletedSteps\": " << (HideCompletedSteps ? "true" : "false") << ",\n";
    out << "  \"LevelingHudAlpha\": "   << LevelingHudAlpha << "\n";
    out << "}\n";
}

inline void ZonePathSettings::Load(const std::filesystem::path& directory) {
    const std::filesystem::path p = directory / "config" / "settings.json";
    if (std::filesystem::exists(p)) {
        std::ifstream in(p);
        if (in.is_open()) {
            const std::string content((std::istreambuf_iterator<char>(in)),
                                      std::istreambuf_iterator<char>());
            auto readBool = [&](const char* key, bool fallback) -> bool {
                const std::string k = std::string("\"") + key + "\"";
                const size_t pos = content.find(k);
                if (pos == std::string::npos) return fallback;
                const size_t colon = content.find(':', pos + k.size());
                if (colon == std::string::npos) return fallback;
                const size_t t = content.find("true", colon);
                const size_t f = content.find("false", colon);
                if (t != std::string::npos && (f == std::string::npos || t < f)) return true;
                if (f != std::string::npos) return false;
                return fallback;
            };
            DrawPathLines    = readBool("DrawPathLines", DrawPathLines);
            DrawTargetLabels = readBool("DrawTargetLabels", DrawTargetLabels);
            UseAutoHeuristic = readBool("UseAutoHeuristic", UseAutoHeuristic);
            DrawTransitions    = readBool("DrawTransitions", DrawTransitions);
            DrawWalkable       = readBool("DrawWalkable", DrawWalkable);
            ShowLevelingHud    = readBool("ShowLevelingHud", ShowLevelingHud);
            LockLevelingHud    = readBool("LockLevelingHud", LockLevelingHud);
            ShowOptionalSteps  = readBool("ShowOptionalSteps", ShowOptionalSteps);
            HideCompletedSteps = readBool("HideCompletedSteps", HideCompletedSteps);

            auto readFloat = [&](const char* key, float lo, float hi, float& dst) {
                const size_t fpos = content.find(std::string("\"") + key + "\"");
                if (fpos == std::string::npos) return;
                const size_t colon = content.find(':', fpos);
                if (colon == std::string::npos) return;
                const float v = std::strtof(content.c_str() + colon + 1, nullptr);
                if (v >= lo && v <= hi) dst = v;
            };
            readFloat("LineThickness", 1.0f, 10.0f, LineThickness);
            readFloat("LevelingHudAlpha", 0.2f, 1.0f, LevelingHudAlpha);
        }
    }
    LoadRules(directory);
}

inline void ZonePathSettings::WriteDefaultRules(const std::filesystem::path& path) const {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path);
    if (!out.is_open()) return;
    out << "[\n";
    out << "  { \"area\": \"G1_2\", \"kind\": \"room\", \"pattern\": \"*exit_woods*\", \"label\": \"Grelwood (Next)\" },\n";
    out << "  { \"area\": \"G1_2\", \"kind\": \"room\", \"pattern\": \"*mud_entrance*\", \"label\": \"Mud Burrow\" },\n";
    out << "  { \"area\": \"G1_2\", \"kind\": \"room\", \"pattern\": \"*boss_hagwitch*\", \"label\": \"Beira (Boss)\" },\n";
    out << "  { \"area\": \"*\", \"kind\": \"room\", \"pattern\": \"*exit*\", \"label\": \"Exit\" },\n";
    out << "  { \"area\": \"*\", \"kind\": \"room\", \"pattern\": \"*entrance*\", \"label\": \"Entrance\" },\n";
    out << "  { \"area\": \"*\", \"kind\": \"room\", \"pattern\": \"*boss*\", \"label\": \"Boss\" },\n";
    out << "  { \"area\": \"*\", \"kind\": \"room\", \"pattern\": \"*arena*\", \"label\": \"Arena\" },\n";
    out << "  { \"area\": \"*\", \"kind\": \"room\", \"pattern\": \"*waypoint*\", \"label\": \"Waypoint\" }\n";
    out << "]\n";
}

// Minimal JSON array-of-objects reader for config/targets.json.
// shortcut: flat string fields only; upgrade to nlohmann/json if nested schemas are added.
inline void ZonePathSettings::LoadRules(const std::filesystem::path& directory) {
    Rules.clear();
    const std::filesystem::path p = directory / "config" / "targets.json";
    if (!std::filesystem::exists(p)) {
        WriteDefaultRules(p);
    }
    std::ifstream in(p);
    if (!in.is_open()) return;
    const std::string text((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());

    auto extractField = [](const std::string& obj, const char* key) -> std::string {
        const std::string needle = std::string("\"") + key + "\"";
        size_t pos = obj.find(needle);
        if (pos == std::string::npos) return {};
        pos = obj.find(':', pos + needle.size());
        if (pos == std::string::npos) return {};
        pos = obj.find('"', pos + 1);
        if (pos == std::string::npos) return {};
        ++pos;
        std::string out;
        while (pos < obj.size() && obj[pos] != '"') {
            if (obj[pos] == '\\' && pos + 1 < obj.size()) {
                ++pos;
            }
            out.push_back(obj[pos++]);
        }
        return out;
    };

    size_t cur = 0;
    while (cur < text.size()) {
        const size_t open = text.find('{', cur);
        if (open == std::string::npos) break;
        const size_t close = text.find('}', open + 1);
        if (close == std::string::npos) break;
        const std::string obj = text.substr(open + 1, close - open - 1);
        TargetRule r;
        r.Area    = extractField(obj, "area");
        r.Kind    = extractField(obj, "kind");
        r.Pattern = extractField(obj, "pattern");
        r.Label   = extractField(obj, "label");
        if (r.Area.empty()) r.Area = "*";
        if (!r.Kind.empty() && !r.Pattern.empty()) {
            if (r.Label.empty()) r.Label = r.Pattern;
            Rules.push_back(std::move(r));
        }
        cur = close + 1;
    }
}
