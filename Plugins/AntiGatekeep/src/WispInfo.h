#pragma once
// Azmeri wisp identification from entity metadata paths, e.g.
//   Metadata/Monsters/TormentedSpirits/TormentedSpiritoftheOwlPrimal  -> "Owl Spirit", Primal
// The wisp's type (not a monster rarity) decides its color; the colors are in ZonePathSettings.

#include <string>
#include <string_view>

namespace Wisp {

enum class Type { Wild, Primal, Vivid, Sacred, Blood, Unknown };

struct Info {
    bool        IsWisp = false;
    Type        Kind   = Type::Unknown;
    std::string Name;   // English, read from the path ("Owl Spirit"), "Wisp" when it names no animal
};

inline bool Contains(std::wstring_view s, std::wstring_view part) {
    return s.find(part) != std::wstring_view::npos;
}

// isWispEntityType: the host itself classified the entity as an Azmeri wisp.
inline Info Identify(std::wstring_view path, bool isWispEntityType) {
    constexpr std::wstring_view kStem = L"TormentedSpiritofthe";
    Info info;
    const size_t at = path.rfind(kStem);
    if (at == std::wstring_view::npos) {
        if (!isWispEntityType) return info;
        // Wildwood deposits: only the last path part, so a "Wildwood" folder is not read as Wild.
        info.IsWisp = true;
        info.Name = "Wisp";
        const size_t slash = path.rfind(L'/');
        const std::wstring_view leaf = slash == std::wstring_view::npos ? path : path.substr(slash + 1);
        if (Contains(leaf, L"Primal"))      info.Kind = Type::Primal;
        else if (Contains(leaf, L"Vivid"))  info.Kind = Type::Vivid;
        else if (Contains(leaf, L"Sacred")) info.Kind = Type::Sacred;
        else if (Contains(leaf, L"Blood"))  info.Kind = Type::Blood;
        else if (Contains(leaf, L"Wild") && !Contains(leaf, L"Wildwood")) info.Kind = Type::Wild;
        return info;
    }

    const std::wstring_view rest = path.substr(at + kStem.size());
    // Not wisps on the ground: the daemon inside a possessed monster, the player's own spirits,
    // the bear's attacks and the copies used in the Viper boss fight.
    for (std::wstring_view skip : { L"PossesedDaemon", L"PossessedDaemon", L"Player", L"BearSlam", L"BearSunder", L"Viper" }) {
        if (Contains(rest, skip)) return info;
    }

    struct Animal { std::wstring_view Key; const char* Name; Type Kind; };
    static constexpr Animal kAnimals[] = {
        { L"Bear",    "Bear Spirit",    Type::Wild },
        { L"Boar",    "Boar Spirit",    Type::Wild },
        { L"Ox",      "Ox Spirit",      Type::Wild },
        { L"Owl",     "Owl Spirit",     Type::Primal },
        { L"Serpent", "Serpent Spirit", Type::Primal },
        { L"Primate", "Primate Spirit", Type::Primal },
        { L"Stag",    "Stag Spirit",    Type::Vivid },
        { L"Wolf",    "Wolf Spirit",    Type::Vivid },
        { L"Cat",     "Cat Spirit",     Type::Vivid },
        { L"Rabbit",  "Rabbit Spirit",  Type::Sacred },
        { L"Fox",     "Fox Spirit",     Type::Sacred },
        { L"Abyss",   "Abyss Spirit",   Type::Sacred },
        { L"Vampire", "Blood Wisp",     Type::Blood },
    };
    info.IsWisp = true;
    info.Name = "Wisp";
    for (const auto& a : kAnimals) {
        if (rest.substr(0, a.Key.size()) == a.Key) {
            info.Name = a.Name;
            info.Kind = a.Kind;
            break;
        }
    }
    return info;
}

}  // namespace Wisp
