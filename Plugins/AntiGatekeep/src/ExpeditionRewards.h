// File: Plugins/AntiGatekeep/src/ExpeditionRewards.h
//
// Every reward a Verisium Remnant can offer, for the priority the player gives to each. The names are
// those of PoeFixer's expedition2_recipes.json; poe2db.tw/us/Runeshape_Combinations lists the same.

#pragma once

#include "ExpeditionRecipes.h"

#include <algorithm>
#include <array>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ExpRewards {

struct Reward {
    std::string Name;
    std::string Key;   // what a priority is kept under
};

struct Group {
    const char*         NameKey;
    std::vector<Reward> Rewards;
};

// The higher recipe of a Verisium skill gem has five or six runes and gives it at level 20, under the same name.
inline constexpr int              kLevel20Runes = 5;
inline constexpr std::string_view kLevel20 = " (level 20)";

inline const std::vector<Group>& All() {
    static const std::vector<Group> groups = [] {
        std::vector<Group> out;
        const auto group = [&](const char* nameKey) { out.push_back({ nameKey, {} }); };
        const auto add = [&](const std::string& name) { out.back().Rewards.push_back({ name, ExpRecipes::Lower(name) }); };
        const auto all = [&](std::initializer_list<const char*> names, const std::string& before = {}, const std::string& behind = {}) {
            for (const char* name : names) add(before + name + behind);
        };

        group("exp_reward_currency");
        all({ "Mirror of Kalandra", "Hinekora's Lock", "Divine Orb", "Orb of Annulment", "Orb of Chance", "Orb of Alchemy",
              "Perfect Chaos Orb", "Greater Chaos Orb", "Chaos Orb", "Perfect Exalted Orb", "Greater Exalted Orb", "Exalted Orb",
              "Perfect Regal Orb", "Greater Regal Orb", "Regal Orb",
              "Perfect Orb of Augmentation", "Greater Orb of Augmentation", "Orb of Augmentation",
              "Perfect Orb of Transmutation", "Greater Orb of Transmutation", "Orb of Transmutation",
              "Perfect Jeweller's Orb", "Greater Jeweller's Orb", "Lesser Jeweller's Orb", "Artificer's Orb",
              "Gemcutter's Prism", "Glassblower's Bauble", "Blacksmith's Whetstone", "Armourer's Scrap", "Arcanist's Etcher",
              "5x Random Currency", "Verisium Pile" });

        group("exp_reward_flux");
        all({ "Perfect Flux", "Void Flux", "Blazing Flux", "Chilling Flux", "Crackling Flux",
              "Thaumaturgic Flux (Level 20)", "Thaumaturgic Flux (Level 19)" });
        out.back().Rewards.push_back({ "Thaumaturgic Flux (Level 5-18)", "thaumaturgic flux" });
        all({ "Aldur's Saga", "Medved's Saga", "Olroth's Saga", "Uhtred's Saga", "Vorana's Saga", "Krillson's Bay Key" });

        group("exp_reward_alloys");
        all({ "The Runefather's Alloy", "The Runebinder's Alloy", "Transcendent Alloy", "Celestial Alloy", "Sovereign Alloy",
              "Mystic Alloy", "Prismatic Alloy", "Cyclonic Alloy", "Swift Alloy", "Expansive Alloy", "Protective Alloy",
              "Adaptive Alloy", "Runic Alloy" });

        group("exp_reward_uniques");
        all({ "Very Rare Unique Item", "Rare Unique Item" });
        all({ "Amulet", "Belt", "Body Armour", "Boots", "Bow", "Crossbow", "Focus", "Gloves", "Helmet", "Jewellery",
              "One Hand Mace", "Quarterstaff", "Quiver", "Ring", "Sceptre", "Shield", "Spear", "Staff", "Sword", "Talisman",
              "Two Hand Mace", "Wand" }, "Unique ");

        group("exp_reward_gems");
        for (const char* gem : { "Uncut Skill Gem", "Uncut Spirit Gem" }) all({ " (Level 20)", " (Level 19)", "" }, gem);
        add("Uncut Support Gem");
        for (const char* gem : { "Animus Exchange", "Animus Splinters", "Bitter Dead", "Conductive Runes", "Detonate Living", "Eternal March",
                                 "Explosive Transmutation", "Fragments Of The Past", "Frostflame Nova", "Grim Pillars", "Hollow Shell",
                                 "Leylines", "Powered by Verisium", "Rain of Blades", "Remnants of Kalguur", "Repulsion", "Runic Reprieve",
                                 "Skyfall", "Triskelion Cascade", "Verisium Manifestations", "Voltaic Barrier", "Wardbound Minions" }) {
            all({ " (Level 20)", "" }, gem);
        }
        all({ "Concussive Runes", "Fist Of Kalguur", "Healing Runes", "Runeforged Blades", "Runic Extraction", "Runic Infusion", "Scouring Flame" });

        group("exp_reward_special_runes");
        all({ "Aldur's Legacy", "Medved's Boon", "Olroth's Boon", "Uhtred's Boon", "Vorana's Boon",
              "Katla's Gloom", "Kolr's Hunt", "Medved's Tending", "Serle's Triumph", "Thrud's Might", "Uhtred's Sidereus", "Vorana's Carnage",
              "Astrid's Creativity", "Betrayal of Aldur", "Breath of Aldur", "Cadigan's Epiphany", "Ire of Aldur", "Passion of Aldur",
              "Masterwork Rune", "Countess Seske's Rune of Archery", "Courtesan Mannan's Rune of Cruelty",
              "Craiceann's Rune of Recovery", "Craiceann's Rune of Warding",
              "Farrul's Rune of Grace", "Farrul's Rune of the Chase", "Farrul's Rune of the Hunt",
              "Fenumus' Rune of Agony", "Fenumus' Rune of Draining", "Fenumus' Rune of Spinning",
              "Hedgewitch Assandra's Rune of Wisdom", "Lady Hestra's Rune of Winter",
              "Saqawal's Rune of Erosion", "Saqawal's Rune of Memory", "Saqawal's Rune of the Sky",
              "Thane Girt's Rune of Wildness", "Thane Grannell's Rune of Mastery", "Thane Leld's Rune of Spring", "Thane Myrk's Rune of Summer",
              "The Greatwolf's Rune of Claws", "The Greatwolf's Rune of Willpower" });
        all({ "Animosity", "Blades", "Control", "Decay", "Detonation", "Discovery", "Dueling", "Extraction", "the Horde", "Mechanism",
              "Prowess", "Retaliation", "Shattering", "Splinters", "the Titan", "Witchcraft" }, "Ancient Rune of ");
        all({ "Accumulation", "the Blossom", "Confrontation", "Consistency", "Culmination", "Foundations", "the Hunt", "Liberation",
              "the Prism", "Reach", "Renown", "Vital Flame", "Vitality" }, "Rune of ");

        group("exp_reward_warding_runes");
        all({ "Annihilation", "Armature", "Bodyguards", "Courage", "Desperation", "Disintegration", "Equinox", "Glancing", "Heart",
              "Hollowing", "Nourishment", "Obsession", "Protection", "Reinforcement", "Salvaging", "Stability", "Symbiosis" }, "Warding Rune of ");

        group("exp_reward_basic_runes");
        for (const char* rune : { "Adept", "Body", "Charging", "Desert", "Glacial", "Inspiration", "Iron", "Mind", "Rebirth", "Resolve",
                                  "Robust", "Stone", "Storm", "Vision", "Ward" }) {
            for (const char* tier : { "Greater ", "", "Lesser " }) add(std::string(tier) + rune + " Rune");
        }
        return out;
    }();
    return groups;
}

// The names in the list, by key.
inline const std::unordered_map<std::string, const Reward*>& ByKey() {
    static const std::unordered_map<std::string, const Reward*> rewards = [] {
        std::unordered_map<std::string, const Reward*> out;
        for (const Group& group : All()) {
            for (const Reward& reward : group.Rewards) out[reward.Key] = &reward;
        }
        return out;
    }();
    return rewards;
}

// The key of a reward as a Remnant offers it. One that is not in the list is kept under its own name.
inline std::string KeyOf(const std::string& name, int runes) {
    std::string key = ExpRecipes::Lower(ExpRecipes::PlainText(name));
    const auto& known = ByKey();
    if (!known.count(key)) {
        const size_t level = key.rfind(" (level ");
        if (level == std::string::npos || !known.count(key.substr(0, level))) return key;
        key.resize(level);
    }
    // The uncut gems name their level themselves.
    if (runes >= kLevel20Runes && key.rfind("uncut ", 0) != 0 && key != "thaumaturgic flux") {
        if (const std::string high = key + std::string(kLevel20); known.count(high)) return high;
    }
    return key;
}

using Priorities = std::map<std::string, float>;   // by key, 0 to 100; one that is missing has none

inline float PriorityOf(const Priorities& priorities, const std::string& name, int runes) {
    if (priorities.empty()) return 0.f;
    const auto found = priorities.find(KeyOf(name, runes));
    return found == priorities.end() ? 0.f : found->second;
}

} // namespace ExpRewards
