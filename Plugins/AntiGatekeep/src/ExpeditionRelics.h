// File: Plugins/AntiGatekeep/src/ExpeditionRelics.h
//
// The modifiers an Expedition relic can have, by the game's id, so that each has its weight
// slider before it was ever seen. One that is missing here still gets a slider once it is seen.

#pragma once

#include <string_view>

namespace ExpRelics {

struct Mod {
    const char* Id;
    const char* Name;
};

inline constexpr Mod kUpsides[] = {
    { "ExpeditionRelicUpsideItemQuantityMonster", "Monsters: item quantity" },
    { "ExpeditionRelicUpsideItemQuantityChest", "Chests: item quantity" },
    { "ExpeditionRelicUpsideItemRarityMonster", "Monsters: item rarity" },
    { "ExpeditionRelicUpsideItemRarityChest", "Chests: item rarity" },
    { "ExpeditionRelicUpsideItemRarityMonsterEzomyte", "Monsters: item rarity (Ezomyte)" },
    { "ExpeditionRelicUpsideIncreasedArtifactsMonster", "Monsters: artifacts" },
    { "ExpeditionRelicUpsideIncreasedArtifactsChest", "Chests: artifacts" },
    { "ExpeditionRelicUpsideExpeditionLogbookQuantityMonster", "Monsters: logbooks" },
    { "ExpeditionRelicUpsidePackSize", "Pack size" },
    { "ExpeditionRelicUpsideMagicMonsterChance", "Magic monsters" },
    { "ExpeditionRelicUpsideRareMonsterChance", "Rare monsters" },
    { "ExpeditionRelicUpsideMagicRareMonsterChanceGoblin", "Magic and rare monsters (Goblin)" },
    { "ExpeditionRelicUpsideElitesDuplicated", "Elites duplicated" },
    { "ExpeditionRelicUpsideExperience", "Experience" },
    { "ExpeditionRelicUpsideExperienceKarui", "Experience (Karui)" },
    { "ExpeditionRelicUpsideCorruptedDropChanceVaal", "Corrupted drops (Vaal)" },
    { "ExpeditionRelicUpsideMissingLife", "Bonus by missing life" },
    { "ExpeditionRelicUpsidePreventWeaponDrops", "No weapon drops" },
    { "ExpeditionRelicUpsidePreventArmourDrops", "No armour drops" },
    { "ExpeditionRelicUpsidePreventJewelleryDrops", "No jewellery drops" },
    { "ExpeditionRelicUpsideSpecialDevourerTail", "Special: Devourer tail" },
    { "ExpeditionRelicUpsideSpecialRunicHenge", "Special: Runic henge" },
    { "ExpeditionRelicUpsideSpecialAzmeriWisp", "Special: Azmeri wisp" },
    { "ExpeditionRelicUpsideSpecialGoblinTotem", "Special: Goblin totem" },
    { "ExpeditionRelicUpsideSpecialSulphite", "Special: Sulphite" },
    { "ExpeditionRelicUpsideSpecialKaruiTotem", "Special: Karui totem" },
};

inline constexpr Mod kDownsides[] = {
    { "ExpeditionRelicDownsideImmunePhysicalDamage", "Immune to physical damage" },
    { "ExpeditionRelicDownsideImmuneFireDamage", "Immune to fire damage" },
    { "ExpeditionRelicDownsideImmuneColdDamage", "Immune to cold damage" },
    { "ExpeditionRelicDownsideImmuneLightningDamage", "Immune to lightning damage" },
    { "ExpeditionRelicDownsideImmuneChaosDamage", "Immune to chaos damage" },
    { "ExpeditionRelicDownsideImmuneElementalAilments", "Immune to elemental ailments" },
    { "ExpeditionRelicDownsideImmuneToCurses", "Immune to curses" },
    { "ExpeditionRelicDownsideFirePenetration", "Penetrates fire resistance" },
    { "ExpeditionRelicDownsideColdPenetration", "Penetrates cold resistance" },
    { "ExpeditionRelicDownsideLightningPenetration", "Penetrates lightning resistance" },
    { "ExpeditionRelicDownsideChaosPenetration", "Penetrates chaos resistance" },
    { "ExpeditionRelicDownsideDamageAsFire", "Extra fire damage" },
    { "ExpeditionRelicDownsideDamageAsCold", "Extra cold damage" },
    { "ExpeditionRelicDownsideDamageAsLightning", "Extra lightning damage" },
    { "ExpeditionRelicDownsideDamageAsChaos", "Extra chaos damage" },
    { "ExpeditionRelicDownsideAlwaysCrit", "Always crits" },
    { "ExpeditionRelicDownsideCriticalAgainstFullLife", "Crits against full life" },
    { "ExpeditionRelicDownsideCannotBeCrit", "Cannot be crit" },
    { "ExpeditionRelicDownsideAvoidDamage", "Avoids damage" },
    { "ExpeditionRelicDownsideHitsCannotBeEvaded", "Hits cannot be evaded" },
    { "ExpeditionRelicDownsideCannotBeLeechedFrom", "Cannot be leeched from" },
    { "ExpeditionRelicDownsideResistancesAndMaxResistances", "Resistances and maximum resistances" },
    { "ExpeditionRelicDownsideArmourBreak", "Breaks armour" },
    { "ExpeditionRelicDownsideGrantNoFlaskCharges", "No flask charges" },
    { "ExpeditionRelicDownsideElementalAilmentChance", "Inflicts elemental ailments" },
    { "ExpeditionRelicDownsideBleedOnHitBleedDuration", "Inflicts bleeding" },
    { "ExpeditionRelicDownsideAllDamagePoisonsPoisonDuration", "Damage poisons" },
    { "ExpeditionRelicDownsideElitesRandomCurseOnHit", "Elites curse on hit" },
    { "ExpeditionRelicDownsideIncreasedLife", "More life" },
    { "ExpeditionRelicDownsideIncreasedDamage", "More damage" },
    { "ExpeditionRelicDownsideIncreasedSpeed", "Faster" },
    { "ExpeditionRelicDownsideDamageAttackCastMovementSpeedLowLife", "Faster and stronger at low life" },
    { "ExpeditionRelicDownsideRegenerateLifeEveryFourSeconds", "Regenerates life" },
};

inline bool Known(std::string_view id) {
    for (const Mod& m : kUpsides)   if (id == m.Id) return true;
    for (const Mod& m : kDownsides) if (id == m.Id) return true;
    return false;
}

} // namespace ExpRelics
