// File: Plugins/AntiGatekeep/src/ExpeditionRecipes.h
//
// Which runes make which reward at a Remnant, from <root>/Resources/runeshape/expedition2_recipes.json
// of PoeFixer. The plugin interface names only the rune in the gold border.

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "ExpeditionPlanner.h"
#include "ExpeditionProfile.h"

namespace ExpRecipes {

struct Recipe {
    std::string      Name;      // of the reward, in small letters
    int              Count = 1;
    std::vector<int> Runes;     // by slot, rows of ExpPlan::kRunes; -1 = not known
    int              MinLevel = 1, MaxLevel = 100;   // of the area
};

inline std::string Lower(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

// Without the game's markup: "[Rarity|Unique] Jewellery" reads "Unique Jewellery".
inline std::string PlainText(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        const size_t end = text[i] == '[' ? text.find(']', i) : std::string::npos;
        if (end == std::string::npos) {
            out += text[i];
            continue;
        }
        const size_t bar = text.rfind('|', end);
        const size_t from = bar != std::string::npos && bar > i ? bar + 1 : i + 1;
        out += text.substr(from, end - from);
        i = end;
    }
    return out;
}

inline std::vector<Recipe> Parse(std::string_view json) {
    std::vector<Recipe> out;
    const std::string_view list = ExpProfile::Value(json, "recipes");
    for (size_t i = list.find('{'); i != std::string_view::npos; i = list.find('{', i)) {
        const std::string_view entry = ExpProfile::Block(list, i);
        if (entry.empty()) break;
        i += entry.size();
        Recipe recipe;
        const std::string_view reward = ExpProfile::Value(entry, "reward");
        const bool item = !reward.empty() && reward.front() == '{';
        recipe.Name = Lower(PlainText(std::string(ExpProfile::Value(item ? reward : entry, item ? "name" : "description"))));
        recipe.Count = (std::max)(1, static_cast<int>(ExpProfile::Number(entry, "rewardCount").value_or(1.f)));
        recipe.MinLevel = static_cast<int>(ExpProfile::Number(entry, "minLevel").value_or(1.f));
        recipe.MaxLevel = static_cast<int>(ExpProfile::Number(entry, "maxLevel").value_or(100.f));
        const std::string_view runes = ExpProfile::Value(entry, "runes");
        for (size_t at = runes.find('"'); at != std::string_view::npos; at = runes.find('"', at + 1)) {
            const size_t end = ExpProfile::StringEnd(runes, at);
            if (end == std::string_view::npos) break;
            recipe.Runes.push_back(ExpPlan::RuneIndex(runes.substr(at + 1, end - at - 1)));
            at = end;
        }
        if (!recipe.Name.empty() && !recipe.Runes.empty()) out.push_back(std::move(recipe));
    }
    return out;
}

// What is known of a reward at a Remnant.
struct Offer {
    std::string Name;
    int         Count = 1;
    int         Size = 0;          // rune slots, 0 = not known
    int         Anchor = -1;       // the Remnant's own rune
    int         AnchorPos = 0;
    uint64_t    Golden = 0;
};

// Whether a recipe gives this reward. "Uncut Skill Gem (Level 19)" is the recipe's "Uncut Skill Gem".
inline bool Gives(const Recipe& r, const std::string& lowerName, int count) {
    return r.Count == (std::max)(1, count) && lowerName.compare(0, r.Name.size(), r.Name) == 0 &&
           (lowerName.size() == r.Name.size() || lowerName.compare(r.Name.size(), 2, " (") == 0);
}

// The runes a Remnant surely has with that reward. Where more than one recipe fits, those they share.
inline uint64_t RunesOf(const std::vector<Recipe>& recipes, const Offer& offer, std::vector<int>* slots = nullptr) {
    const uint64_t known = offer.Golden | (offer.Anchor >= 0 && offer.Anchor < ExpPlan::kRuneCount ? uint64_t{1} << offer.Anchor : 0);
    const std::string name = Lower(offer.Name);
    const auto mask = [](const Recipe& r) {
        uint64_t runes = 0;
        for (const int rune : r.Runes) {
            if (rune >= 0) runes |= uint64_t{1} << rune;
        }
        return runes;
    };
    uint64_t shared = ~uint64_t{0};
    bool found = false;
    if (slots) slots->clear();
    for (const Recipe& r : recipes) {
        if (!Gives(r, name, offer.Count)) continue;
        if (offer.Size > 0 && static_cast<int>(r.Runes.size()) != offer.Size) continue;
        if (offer.Anchor >= 0 && (offer.AnchorPos < 0 || offer.AnchorPos >= static_cast<int>(r.Runes.size()) ||
                                  r.Runes[offer.AnchorPos] != offer.Anchor)) continue;
        const uint64_t runes = mask(r);
        if ((runes & offer.Golden) != offer.Golden) continue;
        shared &= runes;
        if (slots && !found) *slots = r.Runes;
        // More than one fits: only what they share is known.
        if (slots && found) {
            for (size_t i = 0; i < slots->size(); ++i) {
                if (i >= r.Runes.size() || r.Runes[i] != (*slots)[i]) (*slots)[i] = -1;
            }
        }
        found = true;
    }
    return found ? shared | known : known;
}

// The runes, in order, of the combination that was inscribed at a Remnant. The game holds it as a row of
// its table of combinations: somewhere in that row is a list of runes, a count and a pointer to pairs of
// a rune's row and the rune table. The rune the Remnant started with is known by number and row, which
// gives the numbers of the others. Empty when the row does not read like that.
// `read(address, to, size)` copies from the game and says whether it could.
inline constexpr uintptr_t kRuneRow = 0x7C;   // size of a row in the rune table

template <class Read>
std::vector<int> InscribedRunes(const Read& read, uintptr_t row, uintptr_t anchorRow, uintptr_t runeTable, int anchor, int anchorPos) {
    if (!row || !anchorRow || !runeTable || anchor < 0 || anchorPos < 0) return {};
    const uintptr_t first = anchorRow - static_cast<uintptr_t>(anchor) * kRuneRow;
    unsigned char raw[0x100]{};
    size_t size = sizeof(raw);
    while (size >= 0x20 && !read(row, raw, size)) size /= 2;   // the last rows of a table
    for (size_t at = 0; at + 16 <= size; ++at) {
        uint64_t count = 0, list = 0;
        std::memcpy(&count, raw + at, 8);
        std::memcpy(&list, raw + at + 8, 8);
        if (count <= static_cast<uint64_t>(anchorPos) || count > 12 || list < 0x10000) continue;
        uint64_t pairs[24]{};
        if (!read(static_cast<uintptr_t>(list), pairs, static_cast<size_t>(count) * 16)) continue;
        std::vector<int> runes;
        for (size_t i = 0; i < count; ++i) {
            const uint64_t from = pairs[i * 2] - first;
            if (pairs[i * 2 + 1] != runeTable || pairs[i * 2] < first || from % kRuneRow || from / kRuneRow >= static_cast<uint64_t>(ExpPlan::kRuneCount)) break;
            runes.push_back(static_cast<int>(from / kRuneRow));
        }
        if (runes.size() == count && runes[anchorPos] == anchor) return runes;
    }
    return {};
}

} // namespace ExpRecipes
