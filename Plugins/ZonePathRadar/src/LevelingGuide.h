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

enum class CampaignCategory {
    NextZone,
    RequiredObjective,
    OptionalSide,
    Completed,
};

struct LevelingStep {
    std::string Id;
    bool        Optional = false;
    std::string Reward;
    std::string Text;
};

struct LevelingZone {
    int                       Act = 0;
    std::vector<std::string>  AreaIds;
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

    static std::vector<std::string> ListGuides(const std::filesystem::path& pluginDir) {
        std::vector<std::string> files;
        std::error_code ec;
        const std::filesystem::path resDir = pluginDir / "resources";
        if (!std::filesystem::exists(resDir, ec)) return files;
        for (const auto& entry : std::filesystem::directory_iterator(resDir, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".tsv") {
                files.push_back(entry.path().filename().string());
            }
        }
        std::sort(files.begin(), files.end());
        return files;
    }

    static std::string DisplayNameForFile(const std::string& filename) {
        std::string name = std::filesystem::path(filename).stem().string();
        if (name == "leveling_guide") return "Exile-UI Default (Acts 1-4)";
        if (name == "leveling_guide_angormus") return "Angormus Speedrun (Acts 1-4)";
        const std::string prefix = "leveling_guide_";
        if (name.rfind(prefix, 0) == 0) name.erase(0, prefix.size());
        for (char& c : name) if (c == '_') c = ' ';
        return name.empty() ? filename : name;
    }

    bool Load(const std::filesystem::path& pluginDir,
              const std::string& guideFile = "leveling_guide_angormus.tsv") {
        m_zones.clear();
        m_completed.clear();
        m_loaded = false;

        const std::filesystem::path resDir = pluginDir / "resources";
        std::string chosen = guideFile;
        std::filesystem::path tsvPath = resDir / chosen;
        if (chosen.empty() || !std::filesystem::exists(tsvPath)) {
            chosen = "leveling_guide.tsv";
            tsvPath = resDir / chosen;
            if (!std::filesystem::exists(tsvPath)) {
                const auto all = ListGuides(pluginDir);
                if (all.empty()) return false;
                chosen = all.front();
                tsvPath = resDir / chosen;
            }
        }
        m_guideFile = chosen;

        std::ifstream in(tsvPath);
        if (!in.is_open()) return false;

        std::string line;
        while (std::getline(in, line)) {
            if (line.empty()) continue;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::vector<std::string> cols;
            size_t start = 0;
            for (int c = 0; c < 6; ++c) {
                const size_t tab = line.find('\t', start);
                if (tab == std::string::npos) break;
                cols.push_back(line.substr(start, tab - start));
                start = tab + 1;
            }
            cols.push_back(line.substr(start));
            if (cols.size() < 7) continue;

            const int act = std::atoi(cols[0].c_str());
            const std::string& areaIdsRaw = cols[1];
            const std::string& zoneName   = cols[2];
            LevelingStep step;
            step.Id       = cols[3];
            step.Optional = (cols[4] == "1");
            step.Reward   = cols[5];
            step.Text     = cols[6];

            if (m_zones.empty() || m_zones.back().Act != act || m_zones.back().Name != zoneName) {
                LevelingZone z;
                z.Act      = act;
                z.Name     = zoneName;
                z.NormName = NormalizeName(zoneName);
                size_t p = 0;
                while (p < areaIdsRaw.size()) {
                    const size_t bar = areaIdsRaw.find('|', p);
                    const std::string tok = (bar == std::string::npos)
                        ? areaIdsRaw.substr(p)
                        : areaIdsRaw.substr(p, bar - p);
                    if (!tok.empty()) z.AreaIds.push_back(tok);
                    if (bar == std::string::npos) break;
                    p = bar + 1;
                }
                m_zones.push_back(std::move(z));
            }
            m_zones.back().Steps.push_back(std::move(step));
        }

        LoadProgress(pluginDir);
        m_loaded = !m_zones.empty();
        return m_loaded;
    }

    static std::string SanitizeCharKey(const std::string& raw) {
        std::string out;
        out.reserve(raw.size());
        for (unsigned char c : raw) {
            if (std::isalnum(c) || c == '_' || c == '-') out.push_back(static_cast<char>(c));
            else if (c == ' ') out.push_back('_');
        }
        if (out.size() > 48) out.resize(48);
        return out;
    }

    void SetCharacterKey(const std::string& charKey) {
        m_charKey = SanitizeCharKey(charKey);
    }

    std::filesystem::path ProgressPath(const std::filesystem::path& pluginDir) const {
        const std::string stem = std::filesystem::path(m_guideFile).stem().string();
        if (!m_charKey.empty()) {
            const std::string fname = stem.empty() ? "progress.txt" : ("progress_" + stem + ".txt");
            return pluginDir / "config" / "chars" / m_charKey / fname;
        }
        if (stem.empty() || stem == "leveling_guide") {
            return pluginDir / "config" / "leveling_progress.txt";
        }
        return pluginDir / "config" / ("progress_" + stem + ".txt");
    }

    void LoadProgress(const std::filesystem::path& pluginDir) {
        m_completed.clear();
        m_progressIdx = 0;
        const std::filesystem::path p = ProgressPath(pluginDir);
        std::ifstream in(p);
        if (!in.is_open()) return;
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            if (line.rfind("CURSOR=", 0) == 0) {
                const int idx = std::atoi(line.c_str() + 7);
                if (idx >= 0 && idx < static_cast<int>(m_zones.size())) {
                    m_progressIdx = idx;
                }
            } else {
                m_completed.insert(line);
            }
        }
    }

    void SaveProgress(const std::filesystem::path& pluginDir) const {
        const std::filesystem::path p = ProgressPath(pluginDir);
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
        std::ofstream out(p);
        if (!out.is_open()) return;
        out << "CURSOR=" << m_progressIdx << "\n";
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
        m_progressIdx = 0;
    }

    int ProgressIndex() const { return m_progressIdx; }

    void SetProgressIndex(int idx) {
        if (m_zones.empty()) { m_progressIdx = 0; return; }
        m_progressIdx = std::clamp(idx, 0, static_cast<int>(m_zones.size()) - 1);
    }

    bool IsZoneCompleted(const LevelingZone& z) const {
        for (const auto& s : z.Steps) {
            if (!s.Optional && !IsCompleted(s.Id)) return false;
        }
        return true;
    }

    CampaignCategory ClassifyStep(const LevelingStep& s) const {
        if (IsCompleted(s.Id)) return CampaignCategory::Completed;
        if (s.Optional) return CampaignCategory::OptionalSide;
        std::string lower;
        lower.reserve(s.Text.size());
        for (unsigned char c : s.Text) {
            lower.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : static_cast<char>(c));
        }
        if (lower.rfind("enter ", 0) == 0 || lower.find("-> enter ") != std::string::npos ||
            lower.find("proceed to ") != std::string::npos) {
            return CampaignCategory::NextZone;
        }
        return CampaignCategory::RequiredObjective;
    }

    // Links a radar target (label + room/tgt name) to a step in zoneIdx, if any.
    const LevelingStep* MatchStepForTarget(int zoneIdx, const std::string& label,
                                           const std::string& rawName) const {
        if (zoneIdx < 0 || zoneIdx >= static_cast<int>(m_zones.size())) return nullptr;
        auto tokenize = [](const std::string& src) {
            std::vector<std::string> toks;
            std::string cur;
            for (unsigned char c : src) {
                if (std::isalnum(c)) {
                    cur.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : static_cast<char>(c));
                } else if (!cur.empty()) {
                    if (cur.size() >= 4 && cur != "next" && cur != "boss" && cur != "exit" &&
                        cur != "room" && cur != "rooms" && cur != "unique" && cur != "slash" &&
                        cur != "entrance" && cur != "metadata" && cur != "terrain" && cur != "gallows") {
                        toks.push_back(cur);
                    }
                    cur.clear();
                }
            }
            if (cur.size() >= 4 && cur != "next" && cur != "boss" && cur != "exit" &&
                cur != "room" && cur != "rooms" && cur != "unique" && cur != "slash" &&
                cur != "entrance" && cur != "metadata" && cur != "terrain" && cur != "gallows") {
                toks.push_back(cur);
            }
            return toks;
        };

        std::vector<std::string> tokens = tokenize(label);
        auto rawToks = tokenize(rawName);
        tokens.insert(tokens.end(), rawToks.begin(), rawToks.end());
        if (tokens.empty()) return nullptr;

        const LevelingZone& z = m_zones[static_cast<size_t>(zoneIdx)];
        const LevelingStep* best = nullptr;
        int bestScore = 0;

        auto stripSpaces = [](const std::string& in) {
            std::string out;
            out.reserve(in.size());
            for (char c : in) if (c != ' ') out.push_back(c);
            return out;
        };

        for (const auto& step : z.Steps) {
            const std::string normStep = NormalizeName(step.Text);
            const std::string compactStep = stripSpaces(normStep);
            int score = 0;
            for (const auto& tok : tokens) {
                if (normStep.find(tok) != std::string::npos ||
                    compactStep.find(tok) != std::string::npos) {
                    ++score;
                }
            }
            if (score > bestScore) {
                bestScore = score;
                best = &step;
            }
        }
        return best;
    }

    const LevelingStep* FindStepById(int zoneIdx, const std::string& stepId) const {
        if (stepId.empty() || zoneIdx < 0 || zoneIdx >= static_cast<int>(m_zones.size())) return nullptr;
        for (const auto& step : m_zones[static_cast<size_t>(zoneIdx)].Steps) {
            if (step.Id == stepId) return &step;
        }
        return nullptr;
    }

    // Returns index into Zones() for the player's current area name, or -1 if
    // not a campaign Act 1-4 zone. When a town appears multiple times, picks the
    // first visit that still has unchecked required steps.
    // Forward-progress tracker (Exile-UI Act-Tracker model):
    // 1. Search forward from m_progressIdx first (so TP'ing back to town from Red Vale
    //    lands on the post-Red-Vale town visit, never Visit #1) and advance m_progressIdx.
    // 2. If no future match exists (backtracking to an older zone), pick the nearest
    //    match <= m_progressIdx without rewinding m_progressIdx.
    int AdvanceToArea(const std::string& areaKey) {
        if (areaKey.empty() || m_zones.empty()) return -1;
        const std::string norm = NormalizeName(areaKey);

        auto matches = [&](const LevelingZone& z) -> bool {
            for (const auto& id : z.AreaIds) {
                if (id == areaKey) return true;
            }
            return !norm.empty() && z.NormName == norm;
        };

        const int total = static_cast<int>(m_zones.size());
        const int start = std::clamp(m_progressIdx, 0, total - 1);
        const int curAct = m_zones[static_cast<size_t>(start)].Act;

        // Detect town areas (e.g. G1_town..G4_town) so unplanned loot TPs never
        // fast-forward the cursor across multiple future zones.
        const bool isTown = (areaKey.find("town") != std::string::npos) ||
                            (norm.find("encampment") != std::string::npos) ||
                            (norm.find("caravan") != std::string::npos) ||
                            (norm == "kingsmarch");

        // Pass 1: bounded forward lookahead from cursor.
        // - Towns only advance within +2 visits (expected town turn-in).
        // - Normal zones advance within +3 visits (handles skipping 1-2 optional zones)
        //   or when entering the next Act.
        const int maxStep = isTown ? 2 : 3;
        const int limit = (std::min)(total - 1, start + maxStep);
        for (int i = start; i <= limit; ++i) {
            if (matches(m_zones[static_cast<size_t>(i)])) {
                m_progressIdx = i;
                return i;
            }
        }
        if (!isTown) {
            for (int i = limit + 1; i < total; ++i) {
                const auto& z = m_zones[static_cast<size_t>(i)];
                if (z.Act > curAct && matches(z)) {
                    m_progressIdx = i;
                    return i;
                }
            }
        }

        // Pass 2: nearest backward match (do not rewind m_progressIdx).
        for (int i = start - 1; i >= 0; --i) {
            if (matches(m_zones[static_cast<size_t>(i)])) {
                return i;
            }
        }
        return -1;
    }

    bool Loaded() const { return m_loaded; }
    const std::string& ActiveGuideFile() const { return m_guideFile; }
    const std::vector<LevelingZone>& Zones() const { return m_zones; }

private:
    std::string                     m_guideFile = "leveling_guide.tsv";
    std::string                     m_charKey;
    std::vector<LevelingZone>       m_zones;
    std::unordered_set<std::string> m_completed;
    int                             m_progressIdx = 0;
    bool                            m_loaded = false;
};
