// File: Plugins/AntiGatekeep/src/ExpeditionRunes.h
//
// What the runes of a Remnant are called in the game and what they do to its monsters.
// Sources: poe2db.tw/us/Runeshape_Combinations, pathofexile2.th.gl/guides/all-expedition-runes-and-remnants.

#pragma once

#include <iterator>
#include <string_view>

#include "ExpeditionPlanner.h"

namespace ExpRunes {

// By row of ExpPlan::kRunes.
inline constexpr const char* kEffects[] = {
    "Monsters deal extra Fire damage.",
    "Monsters deal extra Cold damage.",
    "Monsters deal extra Lightning damage.",
    "Monsters can't be Shocked or Chilled, and all their damage can Shock and Chill.",
    "Monsters move faster and can't be slowed below their base speed.",
    "Monsters leech Life, can't be leeched from, and inflict Corrupted Blood on hit.",
    "Monsters have armour and are harder to stun. They can use Earthly Prison.",
    "Monsters adapt to the damage they take.",
    "Monsters have extra Energy Shield and stun those nearby when it breaks.",
    "Monsters poison on hit and may release toxic volatiles on death.",
    "Monsters deal extra Lightning damage that Electrocutes, and leave shocked ground behind.",
    "Monsters get a Verisium proximity shield from time to time.",
    "Monsters can inflict Exposure, Armour Break and Wither on hit.",
    "Monsters reflect Curses and may reflect Shock and Chill.",
    "The Remnant conjures tidal waves.",
    "Monsters may be reborn when they die.",
    "All damage of the monsters can Shock, Chill and Ignite. They have more elemental resistance.",
    "Monsters deal extra Fire damage, all their damage can Ignite, and they leave burning ground behind.",
    "The Remnant conjures moon beams.",
    "Monsters may explode with fire, cold or lightning when they die.",
    "Monsters have increased rarity.",
    "Monsters enrage from time to time.",
    "Monsters give more experience.",
    "The Remnant conjures elemental tornadoes.",
    "The Remnant conjures spires of earth.",
    "Monsters share their life with each other.",
    "More rare monsters with more modifiers. They may pass a modifier on when they die.",
    "Monsters are protected by a runic ward.",
    "Monsters have Union of Souls.",
    "Slain monsters may merge into stronger ones.",
    "Monsters may bring one that summons allies.",
    "Slain monsters may come back with a higher rarity.",
    "Makes the other runes of the Remnant stronger and more rewarding.",
    "Not known yet.",
};
static_assert(std::size(kEffects) == ExpPlan::kRuneCount);

// "Gasp" is only the name in the game's files.
constexpr const char* Name(int row) {
    return ExpPlan::kRunes[row] == std::string_view("Gasp") ? "Volcanic" : ExpPlan::kRunes[row];
}

constexpr const char* Effect(int row) { return kEffects[row]; }

}  // namespace ExpRunes
