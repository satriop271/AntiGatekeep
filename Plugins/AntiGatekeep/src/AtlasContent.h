// What the maps on the atlas hold: Breach, Corruption, Grand Mirror and so on. The SDK does not tell,
// so it is read from the map's element. No game access here beyond the `read` that is passed in.
//
// Where it is (measured by github.com/imm0r/PoEformance2, checked against its recordings of the game):
//   map +0x310  its place on the atlas, x and y: tells whether the rest is still where it was
//   map +0x350  list of { stat, value }, four bytes each; a stat is its row in Stats plus one
//   map +0x368  list of bytes, each a row of EndgameMapContent; the content's id is the row plus 100
//   map > first child > first child > children: the icons on the map
//   icon +0x170 the content's id in the lower two bytes; above 1000 it is a stat as in the list above
//   icon +0x2E8 its name, now and then as [Code|Name]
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
        uint8_t block[0x68]{};                                  // from +0x310
        if (!read(map + 0x310, block, sizeof(block))) return found;
        if (At<int32_t>(block, 0) != x || At<int32_t>(block, 4) != y) return found;
        found.Right = true;

        const auto add = [&](const std::string& name) {
            if (std::find(found.Names.begin(), found.Names.end(), name) == found.Names.end()) found.Names.push_back(name);
        };
        for (const uint64_t icon : Icons(map, read)) {
            uint8_t part[0x180]{};                              // from +0x170
            if (!read(icon + 0x170, part, sizeof(part))) continue;
            const uint32_t id = At<uint32_t>(part, 0) & 0xFFFF;
            found.Drawn = true;
            std::string name = Shown(Text(At<uint64_t>(part, 0x178), read));
            const auto known = m_names.find(id);
            if (name.empty() && known != m_names.end()) name = known->second;
            if (name.empty()) {
                if (id != 0 && (id < kFirstMarker || id > kLastMarker)) found.Unnamed.push_back(id);
                continue;
            }
            add(name);
            if (id == 0) continue;
            if (id > kLastMarker) m_stats[id] = name;           // so that a map without icons can be told by it too
            else if (known == m_names.end()) m_names[id] = name;
        }

        const auto rows = List(At<uint64_t>(block, 0x58), At<uint64_t>(block, 0x60), 64, read);
        for (const uint8_t row : rows) {
            const auto known = m_names.find(row + 100u);
            if (known == m_names.end()) found.Unnamed.push_back(row + 100u);
            // The icon may use a better word for the same thing, as Deadly for Powerful Map Boss.
            else if (!found.Drawn) add(known->second);
        }
        const auto stats = List(At<uint64_t>(block, 0x40), At<uint64_t>(block, 0x48), 512, read);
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

    // Two bytes a letter, up to a zero. Empty when it is no text.
    template <class Reader>
    static std::string Text(uint64_t from, Reader&& read) {
        uint16_t letters[96]{};
        if (!Pointer(from)) return {};
        // A short text can lie at the very end of what may be read.
        if (!read(from, letters, sizeof(letters) - 2) && !read(from, letters, 64) && !read(from, letters, 16)) return {};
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
        { 24924, "Grand Mirror" },                              // a stat: moves when a patch adds stats, then the icon's own name counts
    };
    std::map<uint32_t, std::string> m_stats;                    // learnt from icons only, for that reason
};

} // namespace Atlas
