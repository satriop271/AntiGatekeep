// File: Plugins/ZonePathRadar/src/LevelingGuide.h
//
// Loads Acts 1-4 leveling steps from resources/leveling_guide.tsv (parsed from
// domistae/poe2-leveling) and persists checked steps in config/leveling_progress.txt.

#pragma once

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

struct LevelingStep {
    std::string Id;
    bool        Optional = false;
    std::string Reward;
    std::string Text;
};

struct LevelingZone {
    int                       Act = 0;
    std::string               Name;
    std::string               NormName;
    std::vector<LevelingStep> Steps;
};

class LevelingGuide {
public:
    static std::string NormalizeName(const std::string& raw) {
        std::string s;
        s.reserve(raw.size());
        for (unsigned char c : raw) {
            if (c >= 'A' && c <= 'Z') s.push_back(static_cast<char>(c + ('a' - 'A')));
            else if (std::isalnum(c) || c == ' ') s.push_back(static_cast<char>(c));
        }
        // Trim leading/trailing spaces.
        const size_t a = s.find_first_not_of(' ');
        if (a == std::string::npos) return {};
        const size_t b = s.find_last_not_of(' ');
        s = s.substr(a, b - a + 1);
        // Strip leading "the " so "The Grelwood" and "Grelwood" both match.
        if (s.rfind("the ", 0) == 0) s.erase(0, 4);
        return s;
    }

    bool Load(const std::filesystem::path& pluginDir) {
        m_zones.clear();
        m_completed.clear();
        m_loaded = false;

        const std::filesystem::path tsvPath = pluginDir / "resources" / "leveling_guide.tsv";
        std::ifstream in(tsvPath);
        if (!in.is_open()) return false;

        std::string line;
        while (std::getline(in, line)) {
            if (line.empty()) continue;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::vector<std::string> cols;
            size_t start = 0;
            for (int c = 0; c < 5; ++c) {
                const size_t tab = line.find('\t', start);
                if (tab == std::string::npos) break;
                cols.push_back(line.substr(start, tab - start));
                start = tab + 1;
            }
            cols.push_back(line.substr(start));
            if (cols.size() < 6) continue;

            const int act = std::atoi(cols[0].c_str());
            const std::string& zoneName = cols[1];
            LevelingStep step;
            step.Id       = cols[2];
            step.Optional = (cols[3] == "1");
            step.Reward   = cols[4];
            step.Text     = cols[5];

            if (m_zones.empty() || m_zones.back().Act != act || m_zones.back().Name != zoneName) {
                LevelingZone z;
                z.Act      = act;
                z.Name     = zoneName;
                z.NormName = NormalizeName(zoneName);
                m_zones.push_back(std::move(z));
            }
            m_zones.back().Steps.push_back(std::move(step));
        }

        LoadProgress(pluginDir);
        m_loaded = !m_zones.empty();
        return m_loaded;
    }

    void LoadProgress(const std::filesystem::path& pluginDir) {
        m_completed.clear();
        const std::filesystem::path p = pluginDir / "config" / "leveling_progress.txt";
        std::ifstream in(p);
        if (!in.is_open()) return;
        std::string id;
        while (std::getline(in, id)) {
            if (!id.empty() && id.back() == '\r') id.pop_back();
            if (!id.empty()) m_completed.insert(id);
        }
    }

    void SaveProgress(const std::filesystem::path& pluginDir) const {
        const std::filesystem::path p = pluginDir / "config" / "leveling_progress.txt";
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
        std::ofstream out(p);
        if (!out.is_open()) return;
        for (const auto& id : m_completed) {
            out << id << "\n";
        }
    }

    bool IsCompleted(const std::string& stepId) const {
        return m_completed.find(stepId) != m_completed.end();
    }

    void SetCompleted(const std::string& stepId, bool done) {
        if (done) m_completed.insert(stepId);
        else m_completed.erase(stepId);
    }

    void ResetProgress() {
        m_completed.clear();
    }

    bool IsZoneCompleted(const LevelingZone& z) const {
        for (const auto& s : z.Steps) {
            if (!s.Optional && !IsCompleted(s.Id)) return false;
        }
        return true;
    }

    // Returns index into Zones() for the player's current area name, or -1 if
    // not a campaign Act 1-4 zone. When a town appears multiple times, picks the
    // first visit that still has unchecked required steps.
    int FindZoneForArea(const std::string& areaName) const {
        const std::string norm = NormalizeName(areaName);
        if (norm.empty()) return -1;
        // Pass 1: exact normalized match.
        int lastMatch = -1;
        for (size_t i = 0; i < m_zones.size(); ++i) {
            if (m_zones[i].NormName == norm) {
                lastMatch = static_cast<int>(i);
                if (!IsZoneCompleted(m_zones[i])) return lastMatch;
            }
        }
        if (lastMatch >= 0) return lastMatch;
        // Pass 2: prefix/substring match (e.g. "Clearfell (Cruel)" -> "clearfell").
        for (size_t i = 0; i < m_zones.size(); ++i) {
            if (m_zones[i].NormName.size() < 4) continue;
            if (norm.find(m_zones[i].NormName) != std::string::npos ||
                m_zones[i].NormName.find(norm) != std::string::npos) {
                lastMatch = static_cast<int>(i);
                if (!IsZoneCompleted(m_zones[i])) return lastMatch;
            }
        }
        return lastMatch;
    }

    bool Loaded() const { return m_loaded; }
    const std::vector<LevelingZone>& Zones() const { return m_zones; }

private:
    std::vector<LevelingZone>       m_zones;
    std::unordered_set<std::string> m_completed;
    bool                            m_loaded = false;
};
