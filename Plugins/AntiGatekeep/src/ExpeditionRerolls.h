// File: Plugins/AntiGatekeep/src/ExpeditionRerolls.h
//
// Whether a Remnant is worth a Liquid Verisium. The game then inscribes a combination of its own choice
// at once, so what counts is how that compares with the best reward that can be chosen there now.

#pragma once

#include <algorithm>
#include <array>
#include <vector>

#include "ExpeditionRecipes.h"

namespace ExpRerolls {

// Rerolls by the number of runes they gave, 0 to 10: 154 from a player's log, without those on maps that
// keep a number of slots. In all 35 whose reward is known the combination filled every slot. Nothing
// in the game's data tells how likely each combination is: those of one size count alike.
inline constexpr std::array<float, 11> kSeen{ 0, 0, 0, 31, 44, 30, 31, 10, 7, 1, 0 };

// How likely a reroll gives each recipe, on a Remnant that keeps `least` slots or more.
inline std::vector<float> Chances(const std::vector<ExpRecipes::Recipe>& recipes, int least, int areaLevel) {
    const auto fits = [&](const ExpRecipes::Recipe& r) {
        return areaLevel <= 0 || (areaLevel >= r.MinLevel && areaLevel <= r.MaxLevel);
    };
    std::array<int, 11> count{};
    for (const auto& r : recipes) {
        if (r.Runes.size() < count.size() && fits(r)) ++count[r.Runes.size()];
    }
    std::array<float, 11> share{};
    float sum = 0.f;
    for (size_t n = 0; n < share.size(); ++n) {
        if (static_cast<int>(n) >= least && count[n]) sum += share[n] = kSeen[n];
    }
    for (size_t n = 0; n < share.size() && sum <= 0.f; ++n) {   // more than was ever seen
        if (static_cast<int>(n) >= least && count[n]) sum = share[n] = 1.f;
    }
    std::vector<float> out;
    for (const auto& r : recipes) {
        const size_t n = r.Runes.size();
        out.push_back(sum > 0.f && n < share.size() && fits(r) ? share[n] / sum / static_cast<float>(count[n]) : 0.f);
    }
    return out;
}

enum class Verdict { None, Keep, Optional, Reroll, Done };   // Done: rerolled already, which works once

struct Rating {
    Verdict Is = Verdict::None;
    float   Chance = 0.f;    // that the result is better
    float   Gain = 0.f;      // on average
    bool    OnRoute = false;
    bool    Safe = false;    // the Remnant keeps its many slots, so a cheap reward is always worth a try
};

// `worth`: of each recipe there, `now`: what it has to beat.
inline Rating Rate(const std::vector<float>& chances, const std::vector<float>& worth, float now) {
    Rating out;
    for (size_t i = 0; i < chances.size() && i < worth.size(); ++i) {
        if (worth[i] > now) out.Chance += chances[i];
        out.Gain += chances[i] * (worth[i] - now);
    }
    return out;
}

inline constexpr int kEagerness = 3;   // careful, normal, eager

inline Verdict Judge(const Rating& rating, bool keep, int eager) {
    static constexpr float kReroll[kEagerness]{ 0.70f, 0.55f, 0.40f }, kOptional[kEagerness]{ 0.55f, 0.40f, 0.25f };
    eager = std::clamp(eager, 0, kEagerness - 1);
    if (keep) return Verdict::Keep;
    if (rating.Safe) return Verdict::Reroll;
    if (rating.Chance < kOptional[eager]) return Verdict::Keep;
    return rating.Chance >= kReroll[eager] && rating.Gain > 0.f ? Verdict::Reroll : Verdict::Optional;
}

// Leaves `most` recommended: the safe ones, then those that gain the most; one off the route counts half. The others
// become optional. Returns the recommended ones, best first.
inline std::vector<size_t> Limit(std::vector<Rating>& ratings, int most) {
    std::vector<size_t> best;
    for (size_t i = 0; i < ratings.size(); ++i) {
        if (ratings[i].Is == Verdict::Reroll) best.push_back(i);
    }
    const auto rank = [&](size_t i) { return ratings[i].Gain * (ratings[i].OnRoute ? 1.f : 0.5f); };
    std::stable_sort(best.begin(), best.end(), [&](size_t a, size_t b) {
        return ratings[a].Safe != ratings[b].Safe ? ratings[a].Safe : rank(a) > rank(b);
    });
    for (size_t i = static_cast<size_t>((std::max)(0, most)); i < best.size(); ++i) ratings[best[i]].Is = Verdict::Optional;
    if (best.size() > static_cast<size_t>((std::max)(0, most))) best.resize(static_cast<size_t>((std::max)(0, most)));
    return best;
}

} // namespace ExpRerolls
