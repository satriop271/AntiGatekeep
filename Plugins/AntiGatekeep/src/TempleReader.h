// Reads the open Temple Console from the game's interface: what stands on each tile and which room
// cards are on offer. The rooms are told apart by the names of the pictures the console shows, so it
// works in every language of the game.
#pragma once

#include "TempleDump.h"
#include "TemplePlanner.h"
#include "TempleView.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

namespace TempleReader {

using Temple::Board;
using Temple::Room;

// Which room a picture ("…/Incursion2/RoomIcons/IconFleshSurgeon.dds") stands for.
inline Room RoomOfIcon(const std::string& picture) {
    const size_t at = picture.find("RoomIcons/Icon");
    if (at == std::string::npos) return Room::Unknown;
    static constexpr std::pair<const char*, Room> kIcons[] = {
        { "Garrison", Room::Garrison },       { "Commander", Room::Commander },   { "Armour", Room::Armoury },
        { "Armory", Room::Armoury },          { "Smith", Room::Smithy },          { "Generator", Room::Generator },
        { "Spymaster", Room::Spymaster },     { "Legion", Room::Legion },         { "Synthflesh", Room::Synthflesh },
        { "FleshSurgeon", Room::Surgeon },    { "Transcendent", Room::Transcendent }, { "Alchemy", Room::Alchemy },
        { "Thaumaturge", Room::Thaumaturge }, { "Golem", Room::Golem },           { "Corruption", Room::Corruption },
        { "AccessChamber", Room::Royal }, { "SacrificeRoom", Room::Sacrifice }, { "Sacrific", Room::Sacrificial },    { "Vault", Room::Vault },           { "Architect", Room::Architect },
    };
    for (const auto& [name, room] : kIcons) if (picture.find(name, at) != std::string::npos) return room;
    return Room::Unknown;
}

// Which room a card's name belongs to, in English.
inline Room RoomOfName(const std::string& name) {
    if (name.empty()) return Room::Unknown;
    for (size_t r = 0; r < static_cast<size_t>(Room::Count); ++r) {
        for (const char* tier : Temple::Info(static_cast<Room>(r)).Tiers) if (tier && name == tier) return static_cast<Room>(r);
    }
    return Room::Unknown;
}

// Which room the game's number for it stands for: the rows of its table of rooms (1.0).
inline Room RoomOfNumber(int number) {
    static constexpr Room kRooms[] = {
        Room::Empty, Room::Path, Room::Path, Room::Garrison, Room::Commander, Room::Armoury, Room::Smithy, Room::Generator,
        Room::Spymaster, Room::Legion, Room::Synthflesh, Room::Surgeon, Room::Transcendent, Room::Alchemy, Room::Thaumaturge,
        Room::Golem, Room::Corruption, Room::Vault, Room::Sacrificial, Room::Restricted, Room::Architect, Room::Path,
    };
    if (number < 0 || number > 36) return Room::Unknown;
    if (number == 27) return Room::Royal;
    return number < static_cast<int>(std::size(kRooms)) ? kRooms[number] : Room::Restricted;
}

// The sides a path is open to, from the name of its picture ("…/Rooms/PathCornerLeft.dds").
inline Temple::Sides OpenSides(const std::string& picture) {
    using namespace Temple;
    static constexpr std::pair<const char*, Sides> kShapes[] = {
        { "PathFourWay", kAllSides },
        { "PathThreeWay1", kTop | kRight | kBottom },   { "PathThreeWay2", kLeft | kRight | kBottom },
        { "PathThreeWay3", kLeft | kTop | kRight },     { "PathThreeWay4", kLeft | kTop | kBottom },
        { "PathCornerLeft", kTop | kRight },            { "PathCornerRight", kLeft | kBottom },
        { "PathCornerTop", kRight | kBottom },          { "PathCornerBot", kLeft | kTop },
        { "Path1", kTop | kBottom },                    { "Path2", kLeft | kRight },
    };
    for (const auto& [name, sides] : kShapes) if (picture.find(name) != std::string::npos) return sides;
    return kAllSides;
}

struct State {
    bool                Open = false;       // the console is on the screen
    bool                Readable = false;   // and its tiles are where they are expected in memory
    Board               Tiles{};
    std::vector<Temple::Card> Cards;
    Temple::Medallions  Held;
    std::vector<uintptr_t> CardParts;       // the elements of the cards, then of the medallions with a room
    TempleView::Lattice Grid;
};

class Reader {
public:
    // The console is looked for twice a second and read five times a second while it is open.
    const State& Update(const PluginSDK::Context& ctx) {
        m_ctx = &ctx;
        const auto now = std::chrono::steady_clock::now();
        if (m_console && !ctx.Ui.IsVisible(m_console)) m_state.Open = false;
        if (!m_state.Open) {
            if (now - m_searched < std::chrono::milliseconds(500)) return m_state;
            m_searched = now;
            if (!Find()) return m_state;
        }
        if (now - m_read >= std::chrono::milliseconds(200)) {
            m_read = now;
            ReadTiles();
            ReadCards();
        }
        ReadLattice();
        return m_state;
    }

    // The card in the game's own list that the point is on, or -1.
    int CardAt(const ImVec2& point) const {
        for (size_t i = 0; i < m_state.CardParts.size(); ++i) {
            float x = 0, y = 0, w = 0, h = 0;
            if (!m_ctx->Ui.ComputeScreenRect(m_state.CardParts[i], x, y, w, h)) continue;
            if (point.x >= x && point.x < x + w && point.y >= y && point.y < y + h) return static_cast<int>(i);
        }
        return -1;
    }

    // What was read, one line per tile that isn't empty, to check it against the screen.
    void Write(std::ostream& out) const {
        for (int c = 0; c < Temple::kCells; ++c) {
            const Temple::Tile& tile = m_state.Tiles[c];
            if (tile.Kind == Room::Empty) continue;
            out << Temple::CellName(c) << " " << Temple::Info(tile.Kind).Name << " tier " << tile.Tier << " open " << static_cast<int>(tile.Open)
                << " data " << std::hex << m_raw[static_cast<size_t>(c)] << std::dec << "\n";
        }
        for (const auto& card : m_state.Cards) out << "card " << Temple::Info(card.Kind).Name << " open " << static_cast<int>(card.Open) << "\n";
    }

private:
    // Places in the elements' memory, from a dump on Dec 26 2026.
    static constexpr size_t kTilePicture  = 0x518;      // the path's shape, or the ground below a room
    static constexpr size_t kTilePlace    = 0x4FC;      // how far from the entrance, column, room, tier
    static constexpr size_t kCardPicture  = 0x238;
    static constexpr size_t kMedallion    = 0x528;

    // The tiles carry their place as a name: "(0, 4)" is the entrance, the first number counts away from it.
    static std::string TileName(int cell) {
        return "(" + std::to_string(Temple::kSize - 1 - Temple::Row(cell)) + ", " + std::to_string(Temple::Col(cell)) + ")";
    }
    static int CellOfTile(const std::string& name) {
        if (name.size() != 6 || name[0] != '(' || name[2] != ',' || name[5] != ')') return -1;
        const int away = name[1] - '0', col = name[4] - '0';
        if (away < 0 || away >= Temple::kSize || col < 0 || col >= Temple::kSize) return -1;
        return Temple::At(col, Temple::kSize - 1 - away);
    }

    bool Find() {
        m_state = {};
        m_console = 0;
        const auto found = m_ctx->Ui.FindElements(0, TileName(Temple::kEntrance), PluginSDK::UiMatchKind::ControlName, 5, true, 1);
        if (found.empty()) return false;
        const uintptr_t grid = m_ctx->Ui.Read(found[0]).ParentAddress;
        const auto tiles = m_ctx->Ui.GetChildren(grid);
        if (tiles.size() != static_cast<size_t>(Temple::kCells)) return false;
        m_tiles.fill(0);
        for (const uintptr_t tile : tiles) {
            const int cell = CellOfTile(m_ctx->Ui.GetControlName(tile));
            if (cell >= 0) m_tiles[static_cast<size_t>(cell)] = tile;
        }
        for (const uintptr_t tile : m_tiles) if (!tile) return false;
        m_console = m_ctx->Ui.Read(grid).ParentAddress;
        m_state.Open = m_console != 0;
        m_read = {};
        return m_state.Open;
    }

    // The name of the picture a slot holds: slot > picture > name.
    std::string Picture(uint64_t slot) const {
        uint64_t name = 0;
        if (!TempleDump::PlausiblePointer(slot) || !m_ctx->Memory.Read(static_cast<uintptr_t>(slot) + 8, &name, sizeof(name)) ||
            !TempleDump::PlausiblePointer(name)) return {};
        std::array<uint8_t, 0x100> text{};
        if (!m_ctx->Memory.Read(static_cast<uintptr_t>(name), text.data(), text.size())) return {};
        return TempleDump::TextOf(text.data(), text.size());
    }

    void ReadTiles() {
        struct Place { int32_t Away, Col; uint8_t Unused[2], Room, Links, Tier, More[3]; };
        m_state.Readable = true;
        for (int c = 0; c < Temple::kCells; ++c) {
            Place place{};
            uint64_t slot = 0;
            const uintptr_t tile = m_tiles[static_cast<size_t>(c)];
            const bool read = m_ctx->Memory.Read(tile + kTilePlace, &place, sizeof(place)) && m_ctx->Memory.Read(tile + kTilePicture, &slot, sizeof(slot));
            if (!read || Temple::At(place.Col, Temple::kSize - 1 - place.Away) != c) { m_state.Readable = false; continue; }
            std::memcpy(&m_raw[static_cast<size_t>(c)], reinterpret_cast<const char*>(&place) + sizeof(uint64_t), sizeof(uint64_t));
            Temple::Tile& to = m_state.Tiles[c];
            to = { RoomOfNumber(place.Room), std::clamp<int>(place.Tier, 1, 4) };
            if (to.Kind == Room::Path && c != Temple::kEntrance) to.Open = OpenSides(Picture(slot));
        }
    }

    void ReadCards() {
        m_state.Cards.clear();
        m_state.CardParts.clear();
        m_state.Held = {};
        std::vector<uintptr_t> medallions;
        for (const uintptr_t part : m_ctx->Ui.GetChildren(m_console)) {
            for (const uintptr_t list : m_ctx->Ui.GetChildren(part)) {
                if (!m_ctx->Ui.IsVisible(list)) continue;
                for (const uintptr_t card : m_ctx->Ui.GetChildren(list)) {
                    if (!m_ctx->Ui.IsVisible(card)) continue;
                    if (ReadMedallion(card)) {
                        if (medallions.size() < m_state.Held.Rooms.size()) medallions.push_back(card);
                        continue;
                    }
                    const Temple::Card read = ReadCard(card);
                    if (read.Kind == Room::Empty) continue;
                    m_state.Cards.push_back(read);
                    m_state.CardParts.push_back(card);
                }
            }
        }
        m_state.CardParts.insert(m_state.CardParts.end(), medallions.begin(), medallions.end());
    }

    bool ReadMedallion(uintptr_t part) {
        std::array<uint64_t, 3> slots{};                    // the medallion, and two steps on its room
        if (!m_ctx->Memory.Read(part + kMedallion, slots.data(), sizeof(slots))) return false;
        const std::string picture = Picture(slots[0]);
        if (picture.find("Incursion2/Medallion") == std::string::npos) return false;
        if (picture.find("PreventDeletion") != std::string::npos) ++m_state.Held.Protect;
        if (picture.find("BonusRoom") != std::string::npos) {
            const Room room = RoomOfIcon(Picture(slots[2]));
            if (room != Room::Unknown) m_state.Held.Rooms.push_back(room);
        }
        return true;
    }

    // Empty when it is no card. A card shows the ground or the path, the room's icon and its name.
    Temple::Card ReadCard(uintptr_t card) const {
        bool isCard = false;
        Room room = Room::Unknown;
        for (const uintptr_t piece : m_ctx->Ui.GetChildren(card)) {
            uint64_t slot = 0;
            if (!m_ctx->Memory.Read(piece + kCardPicture, &slot, sizeof(slot))) continue;
            const std::string picture = Picture(slot);
            if (picture.find("Incursion2/Rooms/") != std::string::npos) isCard = true;
            if (!m_ctx->Ui.IsVisible(piece)) continue;
            if (picture.find("Rooms/Path") != std::string::npos) return { Room::Path, OpenSides(picture) };
            if (room == Room::Unknown) room = RoomOfIcon(picture);
            if (room == Room::Unknown) room = RoomOfName(m_ctx->Ui.GetStringId(piece));
        }
        return { isCard ? room : Room::Empty };
    }

    // The middle of A1 and the steps to B1 and A2 on the screen.
    void ReadLattice() {
        const auto middle = [&](int cell, ImVec2& at) {
            float x = 0, y = 0, w = 0, h = 0;
            if (!m_ctx->Ui.ComputeScreenRect(m_tiles[static_cast<size_t>(cell)], x, y, w, h) || w < 4.f || h < 4.f) return false;
            at = ImVec2(x + w * 0.5f, y + h * 0.5f);
            return true;
        };
        ImVec2 a1, i1, a9;
        auto& grid = m_state.Grid;
        grid.Valid = middle(Temple::Cell("A1"), a1) && middle(Temple::Cell("I1"), i1) && middle(Temple::Cell("A9"), a9);
        if (!grid.Valid) return;
        constexpr float steps = static_cast<float>(Temple::kSize - 1);
        grid.Origin = a1;
        grid.ColStep = ImVec2((i1.x - a1.x) / steps, (i1.y - a1.y) / steps);
        grid.RowStep = ImVec2((a9.x - a1.x) / steps, (a9.y - a1.y) / steps);
    }

    const PluginSDK::Context*                m_ctx = nullptr;
    std::array<uint64_t, Temple::kCells>     m_raw{};    // each tile's room, links and tier as they are, for the dump
    uintptr_t                                m_console = 0;
    std::array<uintptr_t, Temple::kCells>    m_tiles{};
    State                                    m_state;
    std::chrono::steady_clock::time_point    m_searched{}, m_read{};
};

} // namespace TempleReader
