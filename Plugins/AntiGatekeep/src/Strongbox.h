#pragma once
// Names of strongboxes from their metadata paths, and the Azmeri spirit named by a mod or buff id.

#include "WispInfo.h"

#include <string>
#include <string_view>

namespace Strongbox {

inline bool IsStrongbox(std::wstring_view path) {
    return path.find(L"/StrongBoxes/") != std::wstring_view::npos;
}

// ".../StrongBoxes/ResearchStrongboxHigh" -> "Researcher's Strongbox" (the game's English names).
inline const char* NameOf(std::wstring_view path) {
    struct Kind { std::wstring_view Key; const char* Name; };
    static constexpr Kind kKinds[] = {
        { L"/Martial",   "Blacksmith's Strongbox" },
        { L"/Caster",    "Arcane Strongbox" },
        { L"/Armourer",  "Armourer's Strongbox" },
        { L"/Jeweller",  "Jeweller's Strongbox" },
        { L"/Research",  "Researcher's Strongbox" },
        { L"/Map",       "Cartographer's Strongbox" },
        { L"/Large",     "Large Strongbox" },
        { L"/Ornate",    "Ornate Strongbox" },
        { L"/Gem",       "Solidified Corruption" },
        { L"/Unique",    "Unique Strongbox" },
        { L"/Ventor",    "Unique Strongbox" },
    };
    const size_t at = path.find(L"/StrongBoxes/");
    if (at == std::wstring_view::npos) return "Strongbox";
    const std::wstring_view rest = path.substr(at + 12);   // from the slash before the box's own name
    for (const auto& k : kKinds) {
        if (rest.substr(0, k.Key.size()) == k.Key) return k.Name;
    }
    return "Strongbox";
}

// A mod or buff id that says a spirit is inside, e.g. "SpiritOfOwlTouched"; IsWisp is false for others.
inline Wisp::Info SpiritFromId(std::string_view id) {
    Wisp::Info info;
    const bool possessed = id.find("SpiritPossess") != std::string_view::npos ||
                           id.find("tormented_spirit") != std::string_view::npos ||
                           id.find("TormentedSpirit") != std::string_view::npos;
    if (!possessed && id.find("SpiritOf") == std::string_view::npos) return info;
    struct Animal { std::string_view Key; const char* Name; Wisp::Type Kind; };
    static constexpr Animal kAnimals[] = {
        { "Bear", "Bear Spirit", Wisp::Type::Wild },        { "Boar", "Boar Spirit", Wisp::Type::Wild },
        { "Ox", "Ox Spirit", Wisp::Type::Wild },            { "Owl", "Owl Spirit", Wisp::Type::Primal },
        { "Serpent", "Serpent Spirit", Wisp::Type::Primal },{ "Primate", "Primate Spirit", Wisp::Type::Primal },
        { "Stag", "Stag Spirit", Wisp::Type::Vivid },       { "Wolf", "Wolf Spirit", Wisp::Type::Vivid },
        { "Cat", "Cat Spirit", Wisp::Type::Vivid },         { "Rabbit", "Rabbit Spirit", Wisp::Type::Sacred },
        { "Hare", "Rabbit Spirit", Wisp::Type::Sacred },    { "Fox", "Fox Spirit", Wisp::Type::Sacred },
    };
    for (const auto& a : kAnimals) {
        if (id.find(a.Key) == std::string_view::npos) continue;
        info.IsWisp = true;
        info.Kind = a.Kind;
        info.Name = a.Name;
        return info;
    }
    if (possessed) {
        info.IsWisp = true;
        info.Name = "Azmeri Spirit";
    }
    return info;
}

}  // namespace Strongbox
