// What the Expedition planner goes for: every weight and priority. The settings hold the set in use,
// and named profiles hold others to switch to, in config/expedition_profiles.json.

#pragma once

#include "ExpeditionChests.h"
#include "ExpeditionPlanner.h"
#include "ExpeditionProfile.h"
#include "ExpeditionRewards.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <map>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct ExpeditionWeights {
    float ExpMinDivPriority      = 0.5f;
    bool  ExpPrioritizeExpensive = true;
    bool  ExpBiggestLast         = false;
    float ExpWeightRemnant       = 60.f;     // 0 ignores a target, 100 always goes for it
    float ExpWeightLogbook       = 40.f;
    float ExpWeightStrongbox     = 60.f;
    float ExpWeightElite         = 15.f;
    float ExpWeightMonster       = 5.f;
    float ExpWeightRelic         = 20.f;     // below 0 is avoided
    float ExpWeightOther         = 30.f;
    std::array<ExpChests::Setting, ExpChests::kTypes.size()> ExpChestTypes = ExpChests::Defaults();
    std::array<float, ExpPlan::kRuneCount> ExpRuneWeights     = DefaultRuneWeights();
    std::array<float, ExpPlan::kRuneCount> ExpTransferWeights = DefaultTransferWeights();  // -1 = as the rune weight
    std::map<std::string, float> ExpRelicMods;   // by the game's modifier id; -100 = never blast such a relic
    ExpRewards::Priorities ExpRewardPriorities;      // the highest one offered at a Remnant is taken
    bool  ExpRewardsLeadRoute    = true;             // and draws the route there
    bool  ExpRerollAdvice        = true;     // which Remnants are worth a Liquid Verisium
    float ExpRerollKeepDiv       = 1.f;      // a reward from this price on is kept, 0 = whatever its price
    int   ExpRerollKeepRunes     = 7;        // and one with this many runes, 0 = however many
    int   ExpRerollMost          = 0;        // for one map, 0 = no limit
    int   ExpRerollEager         = 1;        // careful, normal, eager

    static std::array<float, ExpPlan::kRuneCount> DefaultRuneWeights() {
        std::array<float, ExpPlan::kRuneCount> w{};
        w.fill(30.f);
        return w;
    }
    // A golden rune is worth more than anything else it could catch, the rare ones the most.
    static std::array<float, ExpPlan::kRuneCount> DefaultTransferWeights() {
        std::array<float, ExpPlan::kRuneCount> w{};
        w.fill(40.f);
        for (int r = ExpPlan::kFirstRareRune; r <= ExpPlan::kLastRareRune; ++r) w[r] = 70.f;
        w[ExpPlan::kOpulentRune] = 100.f;
        return w;
    }

    // As lines of a JSON object, each with a comma behind it.
    void Write(std::ostream& out) const {
        const auto flag = [&](const std::string& key, bool value) { out << "  \"" << key << "\": " << (value ? "true" : "false") << ",\n"; };
        const auto number = [&](const std::string& key, float value) { out << "  \"" << key << "\": " << value << ",\n"; };
        number("ExpMinDivPriority", ExpMinDivPriority);
        flag("ExpPrioritizeExpensive", ExpPrioritizeExpensive);
        flag("ExpBiggestLast", ExpBiggestLast);
        number("ExpWeightRemnant", ExpWeightRemnant);
        number("ExpWeightLogbook", ExpWeightLogbook);
        number("ExpWeightStrongbox", ExpWeightStrongbox);
        number("ExpWeightElite", ExpWeightElite);
        number("ExpWeightMonster", ExpWeightMonster);
        number("ExpWeightRelic", ExpWeightRelic);
        number("ExpWeightOther", ExpWeightOther);
        for (int i = 0; i < ExpChests::kCount; ++i) {
            const std::string key = std::string("ExpChest") + ExpChests::kTypes[i].Id;
            number(key + "Weight", ExpChestTypes[i].Weight);
            flag(key + "Highlight", ExpChestTypes[i].Highlight);
        }
        out << "  \"ExpRelicMods\": {";
        for (auto it = ExpRelicMods.begin(); it != ExpRelicMods.end(); ++it) {
            out << (it == ExpRelicMods.begin() ? "" : ", ") << "\"" << it->first << "\": " << it->second;
        }
        out << "},\n";
        out << "  \"ExpRewardPriorities\": {";
        bool first = true;
        for (const auto& [reward, priority] : ExpRewardPriorities) {
            if (priority <= 0.f || reward.find_first_of("\"\\") != std::string::npos) continue;
            out << (first ? "" : ", ") << "\"" << reward << "\": " << priority;
            first = false;
        }
        out << "},\n";
        flag("ExpRewardsLeadRoute", ExpRewardsLeadRoute);
        flag("ExpRerollAdvice", ExpRerollAdvice);
        number("ExpRerollKeepDiv", ExpRerollKeepDiv);
        number("ExpRerollKeepRunes", static_cast<float>(ExpRerollKeepRunes));
        number("ExpRerollMost", static_cast<float>(ExpRerollMost));
        number("ExpRerollEager", static_cast<float>(ExpRerollEager));
        for (const auto& [key, list] : { std::pair{ "ExpRuneWeights", &ExpRuneWeights },
                                         std::pair{ "ExpTransferWeights", &ExpTransferWeights } }) {
            out << "  \"" << key << "\": [";
            for (size_t i = 0; i < list->size(); ++i) out << (i ? ", " : "") << (*list)[i];
            out << "],\n";
        }
    }

    // What `object` does not have stays as it is.
    void Read(std::string_view object) {
        const auto flag = [&](const std::string& key, bool& value) {
            const std::string_view text = ExpProfile::Value(object, key);
            if (text == "true" || text == "false") value = text == "true";
        };
        const auto number = [&](const std::string& key, float lowest, float highest, float& value) {
            if (const auto v = ExpProfile::Number(object, key); v && *v >= lowest && *v <= highest) value = *v;
        };
        number("ExpMinDivPriority", 0.f, 50.f, ExpMinDivPriority);
        flag("ExpPrioritizeExpensive", ExpPrioritizeExpensive);
        flag("ExpBiggestLast", ExpBiggestLast);
        number("ExpWeightRemnant", 0.f, 100.f, ExpWeightRemnant);
        number("ExpWeightLogbook", 0.f, 100.f, ExpWeightLogbook);
        number("ExpWeightStrongbox", 0.f, 100.f, ExpWeightStrongbox);
        number("ExpWeightElite", 0.f, 100.f, ExpWeightElite);
        number("ExpWeightMonster", 0.f, 100.f, ExpWeightMonster);
        number("ExpWeightRelic", -100.f, 100.f, ExpWeightRelic);
        number("ExpWeightOther", 0.f, 100.f, ExpWeightOther);
        // Up to 1.9.5 there was one weight for all but currency chests, and the one for rare currency had no effect.
        number("ExpWeightChestCurrency", 0.f, 100.f, ExpChestTypes[ExpChests::kCurrency].Weight);
        for (int i = 0; i < ExpChests::kCount; ++i) {
            const std::string key = std::string("ExpChest") + ExpChests::kTypes[i].Id;
            number(key + "Weight", 0.f, 100.f, ExpChestTypes[i].Weight);
            flag(key + "Highlight", ExpChestTypes[i].Highlight);
        }
        if (const auto mods = ExpProfile::Value(object, "ExpRelicMods"); !mods.empty()) ExpRelicMods = ExpProfile::Numbers(mods);
        if (const auto rewards = ExpProfile::Value(object, "ExpRewardPriorities"); !rewards.empty()) {
            ExpRewardPriorities.clear();
            for (const auto& [reward, priority] : ExpProfile::Numbers(rewards)) {
                if (priority > 0.f) ExpRewardPriorities[reward] = (std::min)(priority, 100.f);
            }
        }
        flag("ExpRewardsLeadRoute", ExpRewardsLeadRoute);
        flag("ExpRerollAdvice", ExpRerollAdvice);
        number("ExpRerollKeepDiv", 0.f, 50.f, ExpRerollKeepDiv);
        const auto whole = [&](const char* key, float highest, int& value) {
            float v = static_cast<float>(value);
            number(key, 0.f, highest, v);
            value = static_cast<int>(v);
        };
        whole("ExpRerollKeepRunes", 10.f, ExpRerollKeepRunes);
        whole("ExpRerollMost", 20.f, ExpRerollMost);
        whole("ExpRerollEager", 2.f, ExpRerollEager);
        const auto runes = [&](const char* key, std::array<float, ExpPlan::kRuneCount>& list) {
            const std::string text(ExpProfile::Value(object, key));
            if (text.empty() || text[0] != '[') return;
            const char* p = text.c_str() + 1;
            for (float& weight : list) {
                char* end = nullptr;
                const float v = std::strtof(p, &end);
                if (end == p) return;
                weight = std::clamp(v, -1.f, 100.f);
                p = end;
                while (*p == ' ' || *p == ',') ++p;
            }
        };
        runes("ExpRuneWeights", ExpRuneWeights);
        runes("ExpTransferWeights", ExpTransferWeights);
    }
};

// The first profile is the default one: it is always there and keeps its name.
class ExpeditionProfiles {
public:
    static constexpr const char* kDefault = "Default";
    static constexpr size_t      kNameLength = 32;   // bytes

    struct Entry {
        std::string       Name;
        ExpeditionWeights Weights;   // of the profile in use: as of the last switch
    };

    const std::vector<Entry>& All() const { return m_all; }
    size_t Active() const { return m_active; }
    const std::string& Name() const { return m_all[m_active].Name; }

    // A name that a file and the list can hold; "" when nothing is left of it.
    static std::string Clean(std::string_view name) {
        std::string out;
        for (const char c : name) {
            if (static_cast<unsigned char>(c) >= 32 && c != '"' && c != '\\' && c != 127) out += c;
        }
        const size_t from = out.find_first_not_of(' ');
        if (from == std::string::npos) return {};
        return out.substr(from, out.find_last_not_of(' ') - from + 1);
    }

    bool Has(std::string_view name) const {
        return std::any_of(m_all.begin(), m_all.end(), [&](const Entry& e) { return e.Name == name; });
    }

    void Select(size_t index, ExpeditionWeights& inUse) {
        if (index >= m_all.size() || index == m_active) return;
        m_all[m_active].Weights = inUse;
        m_active = index;
        inUse = m_all[index].Weights;
    }

    // A copy of the weights in use under a new name, and in use from then on.
    bool Add(std::string_view name, const ExpeditionWeights& inUse) {
        const std::string clean = Clean(name);
        if (clean.empty() || Has(clean)) return false;
        m_all[m_active].Weights = inUse;
        m_all.push_back({ clean, inUse });
        m_active = m_all.size() - 1;
        return true;
    }

    bool Rename(std::string_view name) {
        const std::string clean = Clean(name);
        if (m_active == 0 || clean.empty() || Has(clean)) return false;
        m_all[m_active].Name = clean;
        return true;
    }

    // Removes the profile in use, and goes back to the default one.
    void Remove(ExpeditionWeights& inUse) {
        if (m_active == 0) return;
        m_all.erase(m_all.begin() + static_cast<std::ptrdiff_t>(m_active));
        m_active = 0;
        inUse = m_all[0].Weights;
    }

    void Write(std::ostream& out, const ExpeditionWeights& inUse) const {
        out << "{\n\"Active\": \"" << Name() << "\",\n\"Profiles\": [";
        for (size_t i = 0; i < m_all.size(); ++i) {
            out << (i ? ",\n{\n" : "\n{\n");
            (i == m_active ? inUse : m_all[i].Weights).Write(out);
            out << "  \"Name\": \"" << m_all[i].Name << "\"\n}";
        }
        out << "\n]\n}\n";
    }

    // The weights in use come from the settings; without a file they are the default profile.
    void Read(std::string_view json, const ExpeditionWeights& inUse) {
        m_all = { { kDefault, inUse } };
        m_active = 0;
        const std::string active(ExpProfile::Value(json, "Active"));
        const std::string_view list = ExpProfile::Value(json, "Profiles");
        for (size_t i = list.find('{'); i != std::string_view::npos; i = list.find('{', i)) {
            const std::string_view object = ExpProfile::Block(list, i);
            if (object.empty()) break;
            i += object.size();
            Entry entry{ Clean(ExpProfile::Value(object, "Name")), {} };
            entry.Weights.Read(object);
            if (entry.Name == kDefault) {
                m_all[0] = std::move(entry);
            } else if (!entry.Name.empty() && !Has(entry.Name)) {
                m_all.push_back(std::move(entry));
            }
        }
        for (size_t i = 0; i < m_all.size(); ++i) {
            if (m_all[i].Name == active) m_active = i;
        }
        m_all[m_active].Weights = inUse;
    }

private:
    std::vector<Entry> m_all{ { kDefault, {} } };
    size_t             m_active = 0;
};
