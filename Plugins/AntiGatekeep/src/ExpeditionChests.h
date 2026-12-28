// The chest types of an Expedition, told apart by the minimap icon of their marker. The marker's model
// is not enough: rare and normal currency chests have the same one.

#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace ExpChests {

struct Type {
    const char* Id;        // in the settings, and in the icon's name after "RewardChest"
    const char* NameKey;   // for I18n
    const char* Word;      // in the model or path of such a chest, in lower case; nullptr = not told by it
    int         Cell;      // in resources/expedition_chests.png
    float       Weight;    // by default
    bool        Highlight;
};

enum Index { kCurrency = 1, kOther = 5 };

// In the order of the settings page.
inline constexpr std::array<Type, 9> kTypes = { {
    { "CurrencyRare", "exp_chest_currency_rare", nullptr,    1, 90.f, true },
    { "Currency",     "exp_chest_currency",      "currency", 0, 40.f, false },
    { "Unique",       "exp_chest_unique",        "unique",   2, 60.f, true },
    { "Maps",         "exp_chest_maps",          "map",      4, 30.f, false },
    { "Trinkets",     "exp_chest_trinkets",      "trinket",  3, 25.f, false },
    { "Generic",      "exp_chest_other",         nullptr,    9, 0.f,  false },
    { "Gems",         "exp_chest_gems",          "gem",      5, 0.f,  false },
    { "Weapons",      "exp_chest_weapons",       "weapon",   6, 40.f, false },
    { "Armour",       "exp_chest_armour",        "armour",   7, 0.f,  false },
} };
inline constexpr int kCount = static_cast<int>(kTypes.size());

struct Setting {
    float Weight = 0.f;
    bool  Show = true;         // its icon on the maps
    bool  Highlight = false;   // a ring around it
};

inline std::array<Setting, kTypes.size()> Defaults() {
    std::array<Setting, kTypes.size()> all;
    for (size_t i = 0; i < all.size(); ++i) all[i] = { kTypes[i].Weight, true, kTypes[i].Highlight };
    return all;
}

// By the name of the minimap icon, such as "RewardChestCurrencyRare"; -1 where it is no chest's.
inline int FromIcon(std::string_view icon) {
    constexpr std::string_view kPrefix = "RewardChest";
    if (const size_t slash = icon.rfind('/'); slash != std::string_view::npos) icon.remove_prefix(slash + 1);
    if (icon.substr(0, kPrefix.size()) != kPrefix) return -1;
    icon.remove_prefix(kPrefix.size());
    for (int i = 0; i < kCount; ++i) {
        if (icon == kTypes[i].Id) return i;
    }
    return kOther;
}

// By the model or path of a chest, in lower case: the best guess while the icon is not known.
inline int FromModel(std::string_view model) {
    model.remove_prefix(model.rfind('/') == std::string_view::npos ? 0 : model.rfind('/') + 1);
    for (int i = 0; i < kCount; ++i) {
        if (kTypes[i].Word && model.find(kTypes[i].Word) != std::string_view::npos) return i;
    }
    return kOther;
}

}  // namespace ExpChests
