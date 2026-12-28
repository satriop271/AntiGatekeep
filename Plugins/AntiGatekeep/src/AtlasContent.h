// What the maps on the atlas hold: Breach, Corruption, Grand Mirror and so on. The SDK does not tell,
// so it is read from the map's element. No game access here beyond the `read` that is passed in.
//
// Where it is since game version 1.0.1 (0.5.5 had it at +0x310, +0x350, +0x368 and +0x2E8; measured by
// github.com/imm0r/PoEformance2 and github.com/Gordin/GameHelper2):
//   map +0x348  its place on the atlas, x and y: tells whether the rest is still where it was
//   map +0x390  list of { stat, value }, four bytes each; a stat is its row in Stats plus one
//   map +0x3A8  list of bytes, each a row of EndgameMapContent; the content's id is the row plus 100
//   map > first child > first child > children: the icons on the map
//   icon +0x170 the content's id in the lower two bytes; above 1000 it is a stat as in the list above
//   icon +0x2C8 its name, now and then as [Code|Name]; up to seven letters stand right there
// Grand Mirror and Corruption do not fit into a byte: they are only on the icons and among the stats.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace Atlas {

struct Content {
    std::vector<std::string> Names;
    std::vector<uint32_t>    Unnamed;       // ids nothing is known about
    bool Right = false;                     // the map's place was where it is expected
    bool Drawn = false;                     // it has icons, so Names is all there is
};

class ContentReader {
public:
    // `read` is bool(uint64_t address, void* to, size_t size).
    template <class Reader>
    Content Read(uint64_t map, int x, int y, Reader&& read) {
        Content found;
        uint8_t block[0x70]{};                                  // from +0x348
        if (!read(map + 0x348, block, sizeof(block))) return found;
        if (At<int32_t>(block, 0) != x || At<int32_t>(block, 4) != y) return found;
        found.Right = true;

        const auto add = [&](const std::string& name) {
            if (std::find(found.Names.begin(), found.Names.end(), name) == found.Names.end()) found.Names.push_back(name);
        };
        for (const uint64_t icon : Icons(map, read)) {
            uint8_t part[0x178]{};                              // from +0x170
            if (!read(icon + 0x170, part, sizeof(part))) continue;
            const uint32_t id = At<uint32_t>(part, 0) & 0xFFFF;
            found.Drawn = true;
            std::string name = Shown(Text(part + 0x158, read));
            const auto known = m_names.find(id);
            if (name.empty() && known != m_names.end()) name = known->second;
            if (name.empty()) {
                if (id != 0 && (id < kFirstMarker || id > kLastMarker)) found.Unnamed.push_back(id);
                continue;
            }
            add(name);
            if (id == 0) continue;
            if (id > kLastMarker) {                             // so that a map without icons can be told by it too
                std::erase_if(m_stats, [&](const auto& stat) { return stat.second == name; });
                m_stats[id] = name;
            }
            else if (known == m_names.end()) m_names[id] = name;
        }

        const auto rows = List(At<uint64_t>(block, 0x60), At<uint64_t>(block, 0x68), 64, read);
        for (const uint8_t row : rows) {
            const auto known = m_names.find(row + 100u);
            if (known == m_names.end()) found.Unnamed.push_back(row + 100u);
            // The icon may use a better word for the same thing, as Deadly for Powerful Map Boss.
            else if (!found.Drawn) add(known->second);
        }
        const auto stats = List(At<uint64_t>(block, 0x48), At<uint64_t>(block, 0x50), 512, read);
        if (stats.size() % 8 == 0) {
            for (size_t i = 0; i < stats.size(); i += 8) {
                const auto known = m_stats.find(At<uint32_t>(stats.data(), i) & 0xFFFF);
                if (known != m_stats.end()) add(known->second);
            }
        }
        return found;
    }

private:
    static constexpr uint32_t kFirstMarker = 1001, kLastMarker = 1003;     // claimable, merchant, unique: about the map, not in it

    template <class T>
    static T At(const uint8_t* data, size_t at) {
        T value{};
        std::memcpy(&value, data + at, sizeof(T));
        return value;
    }

    static bool Pointer(uint64_t p) { return p > 0x10000ull && p < 0x7FFFFFFF0000ull; }

    template <class Reader>
    static std::vector<uint8_t> List(uint64_t from, uint64_t to, size_t most, Reader&& read) {
        if (!Pointer(from) || to <= from || to - from > most) return {};
        std::vector<uint8_t> data(static_cast<size_t>(to - from));
        if (!read(from, data.data(), data.size())) return {};
        return data;
    }

    template <class Reader>
    static std::vector<uint64_t> Children(uint64_t element, size_t most, Reader&& read) {
        uint64_t head[3]{};                                     // itself, first child, behind the last
        if (!Pointer(element) || !read(element + 8, head, sizeof(head)) || head[0] != element) return {};
        const auto data = List(head[1], head[2], most * 8, read);
        std::vector<uint64_t> children;
        for (size_t i = 0; i + 8 <= data.size(); i += 8) children.push_back(At<uint64_t>(data.data(), i));
        return children;
    }

    template <class Reader>
    static std::vector<uint64_t> Icons(uint64_t map, Reader&& read) {
        for (int step = 0; step < 2; ++step) {
            const auto children = Children(map, 64, read);
            if (children.empty()) return {};
            map = children.front();
        }
        auto icons = Children(map, 64, read);
        std::erase_if(icons, [](uint64_t p) { return !Pointer(p); });
        return icons;
    }

    // A std::wstring: the letters or where they are, how many, and how many there is room for.
    template <class Reader>
    static std::string Text(const uint8_t* string, Reader&& read) {
        const uint64_t length = At<uint64_t>(string, 0x10), room = At<uint64_t>(string, 0x18);
        uint16_t letters[96]{};
        if (length == 0 || length >= 96 || room < length) return {};
        if (room < 8) std::memcpy(letters, string, static_cast<size_t>(length) * 2);
        else if (const uint64_t from = At<uint64_t>(string, 0); !Pointer(from) || !read(from, letters, static_cast<size_t>(length) * 2)) return {};
        std::string text;
        for (const uint16_t c : letters) {
            if (c == 0) break;
            if (c < 0x20 || (c >= 0xD800 && c < 0xE000)) return {};
            if (c < 0x80) text += static_cast<char>(c);
            else if (c < 0x800) { text += static_cast<char>(0xC0 | c >> 6); text += static_cast<char>(0x80 | (c & 0x3F)); }
            else { text += static_cast<char>(0xE0 | c >> 12); text += static_cast<char>(0x80 | (c >> 6 & 0x3F)); text += static_cast<char>(0x80 | (c & 0x3F)); }
        }
        return text;
    }

    // "[DeadlyMapBoss|Deadly Map Boss]" is shown as "Deadly Map Boss".
    static std::string Shown(const std::string& text) {
        std::string shown;
        for (size_t at = 0; at < text.size();) {
            const size_t end = text[at] == '[' ? text.find(']', at) : std::string::npos;
            if (end == std::string::npos) { shown += text[at++]; continue; }
            const size_t bar = text.find('|', at);
            const size_t from = bar < end ? bar + 1 : at + 1;
            shown += text.substr(from, end - from);
            at = end + 1;
        }
        std::erase(shown, ';');                                 // stands between the names in the settings
        return shown;
    }

    // The game's words where an icon was seen, until then these.
    std::map<uint32_t, std::string> m_names{
        { 100, "Powerful Map Boss" }, { 101, "Breach" }, { 102, "Expedition" }, { 103, "Delirium" }, { 104, "Ritual" },
        { 105, "Irradiated" }, { 106, "Overrun by the Abyssal" }, { 107, "Vaal Beacons" }, { 108, "Abyss" }, { 109, "Notable Location" },
        { 111, "Great Beast" }, { 112, "Essence Trove" }, { 114, "Spirit Guide" }, { 115, "Arcane Hordes" }, { 116, "Hunting Grounds" },
        { 117, "Nature Shrines" }, { 118, "Crystalised Twinning" }, { 119, "Indomitable Essence" }, { 120, "Azmeri Energisation" },
        { 121, "Spirit Migration" }, { 122, "Sacred Spirit" }, { 123, "Ancient Trove" }, { 124, "Twice-Locked Boxes" }, { 125, "Power of Faith" },
        { 126, "Large Congregation" }, { 127, "Zealous Reverence" }, { 128, "Persistent Devotion" }, { 129, "Rites of the Rogues" },
        { 130, "Surprising Alliances" }, { 131, "Azmeri Bloodline" }, { 132, "Twinned Terrors" }, { 133, "Scattered Stones" },
        { 134, "Map Area Modified" }, { 135, "Fleeing Exile" }, { 136, "Breach Hive" }, { 137, "Simulacrum" }, { 138, "Chaotic Cacophony" },
        { 139, "Affluent Armies" }, { 140, "Monstrous Treasure" }, { 141, "Trialmaster's Trainee" }, { 142, "Sekhema's Student" },
        { 143, "Azmeri Champion" }, { 144, "Gigantic Uprising" }, { 145, "Glimmering Mutation" }, { 146, "Stolen Power" }, { 147, "Headhunters" },
        { 148, "Swarming Spirits" }, { 149, "Power Struggle" }, { 150, "Corrupted Mirage" }, { 151, "Energized Ley Lines" },
        { 152, "Exceptional Find" }, { 153, "Water Influence" }, { 154, "Mountain Influence" }, { 155, "Grass Influence" },
        { 156, "Forest Influence" }, { 157, "Swamp Influence" }, { 158, "Desert Influence" }, { 159, "Immured Fury" }, { 160, "Mirage of Riches" },
        { 161, "Wisdom's Teachings" }, { 162, "Tight Pockets" }, { 163, "Fragment of Immortality" }, { 164, "Prosperous Populous" },
        { 165, "Echoes of Power" }, { 166, "Grand Expedition" }, { 1000, "Corruption" },
        { 167, "Abyssal Depths" }, { 168, "Abyssal Fissure" }, { 169, "Viridian Wildwood" }, { 170, "Player Hideout" },
        { 171, "Player Hideout Modifier" }, { 172, "Merchant" }, { 173, "Unique Map" }, { 174, "Hideout" }, { 175, "Karui Militia" },
        { 176, "Ezomyte Militia" }, { 177, "Maraketh Militia" }, { 178, "Karui Scouts" }, { 179, "Ezomyte Scouts" }, { 180, "Maraketh Scouts" },
        { 181, "Karui Uprising" }, { 182, "Ezomyte Uprising" }, { 183, "Maraketh Uprising" }, { 184, "Karui Invasion" }, { 185, "Ezomyte Invasion" },
        { 186, "Maraketh Invasion" }, { 187, "Bloodbound Scouts" }, { 188, "Bloodbound Invasion" }, { 189, "Well Provisioned Army" },
        { 190, "Envigorating Combat" }, { 191, "Advanced Tutelage" }, { 192, "Expert Armies" }, { 193, "Energized Military" },
        { 194, "Battle Buddies" }, { 195, "Extra Technique" }, { 196, "Fortified Field" }, { 197, "Risen Sanguar" }, { 198, "Bloodbound Rogues" },
        { 199, "Romira's Devoted" }, { 200, "Bloodbound Feeder" }, { 201, "Lattices of Blood" }, { 202, "Blood Soaked Stones" },
        { 203, "Sanguine Stashes" }, { 204, "Sovereignty of the Bloodbound" }, { 205, "Crimson Wildwood" }, { 206, "Ezomyte Castle" },
        { 207, "Maraketh Castle" }, { 208, "Karui Castle" }, { 209, "Precursor Tower" }, { 210, "War Supplies" }, { 211, "Ezomyte Castle Guards" },
        { 212, "Maraketh Castle Guards" }, { 213, "Karui Castle Guards" }, { 214, "Domain of Brambles" }, { 215, "Domain of Vermin" },
        { 216, "Domain of the Chimera" }, { 217, "Domain of Hyenas" }, { 218, "Domain of Great Apes" }, { 219, "Domain of Plague" },
        { 220, "Domain of Arachnoids" }, { 221, "Domain of Brine" }, { 222, "Precursor Fragment: Breach" }, { 223, "Precursor Fragment: Delirium" },
        { 224, "Precursor Fragment: Ritual" }, { 225, "Precursor Fragment: Expedition" }, { 226, "Precursor Fragment: Temple" },
        { 227, "Precursor Fragment: Powerful Map Boss" }, { 228, "Precursor Fragment: Abyss" }, { 229, "Precursor Fragment: Generic Bonus" },
        { 230, "Precursor Fragment: Strongbox" }, { 231, "Precursor Fragment: Azmeri Spirit" }, { 232, "Precursor Fragment: Essence" },
        { 233, "Precursor Fragment: Shrines" }, { 234, "Precursor Fragment: Summoning Circles" }, { 235, "Precursor Fragment: Rogue Exiles" },
        { 236, "Citadel Improved" }, { 237, "Found Strongboxes" }, { 238, "Wild Azmeri Spirits" }, { 239, "Scattered Essences" },
        { 240, "Nature's Shrines" }, { 241, "Scattering Stones" }, { 242, "Poaching Rogues" },
        { 24717, "Grand Mirror" },                              // a stat: moves when a patch adds stats, then the icon's own name counts
    };
    std::map<uint32_t, std::string> m_stats{ { 24717, "Grand Mirror" } };      // the icons correct it
};

} // namespace Atlas
