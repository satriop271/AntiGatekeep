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
        { "Sacrific", Room::Sacrificial },    { "Vault", Room::Vault },           { "Architect", Room::Architect },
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

struct State {
    bool                Open = false;       // the console is on the screen
    bool                Readable = false;   // and its tiles are where they are expected in memory
    Board               Tiles{};
    std::vector<Room>   Cards;
    Temple::Medallions  Held;
    std::vector<uintptr_t> CardParts;       // the elements of the cards, then of the medallions with a room
    int                 Unread = 0;         // rooms whose picture was not found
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
            LearnPlaced();
            PlaceArchitect();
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

    // What the console's memory holds around a room that could not be told.
    void WriteDetails(std::ostream& out) const {
        if (!m_ctx || !m_console) return;
        TempleDump::Raw raw(*m_ctx, out);
        for (int c = 0; c < Temple::kCells; ++c) {
            const Room kind = m_state.Tiles[c].Kind;
            if (kind == Room::Empty && c > 1) continue;
            raw.Element("tile " + Temple::CellName(c) + " " + Temple::Info(kind).Name, m_tiles[static_cast<size_t>(c)], 0x700, 1);
        }
        for (const uintptr_t part : m_ctx->Ui.GetChildren(m_console)) raw.Element("part", part, 0xA00, 1);
        raw.Element("console", m_console, 0x2000, 2);
    }

private:
    // Places in the elements' memory, from a dump on Dec 26 2026.
    static constexpr size_t kEmptyPicture = 0x430;      // set while nothing stands on the tile
    static constexpr size_t kTilePicture  = 0x518;      // the path's shape, or the ground below a room
    static constexpr size_t kTileIcons    = 0x528;      // from here on the pictures on top
    static constexpr size_t kTileEnd      = 0x600;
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
        const Board before = m_state.Tiles;
        m_state.Readable = true;
        m_state.Unread = 0;
        for (int c = 0; c < Temple::kCells; ++c) {
            std::array<uint64_t, (kTileEnd - kEmptyPicture) / 8> slots{};
            const auto slot = [&](size_t at) { return slots[(at - kEmptyPicture) / 8]; };
            const uintptr_t tile = m_tiles[static_cast<size_t>(c)];
            if (!m_ctx->Memory.Read(tile + kEmptyPicture, slots.data(), sizeof(slots))) { m_state.Readable = false; continue; }
            const std::string ground = Picture(slot(kTilePicture));
            Room kind = Room::Unknown;
            if (ground.find("Incursion2/Rooms/") == std::string::npos) m_state.Readable = false;
            else if (ground.find("Rooms/Path") != std::string::npos) kind = Room::Path;
            else if (Picture(slot(kEmptyPicture)).find("TileEmpty") != std::string::npos) kind = Room::Empty;
            else for (size_t at = kTileIcons; at < kTileEnd && kind == Room::Unknown; at += 8) kind = RoomOfIcon(Picture(slot(at)));
            m_state.Tiles[c] = { kind, 1 };
            if (kind != Room::Unknown) m_known[c] = Room::Unknown;
            else ++m_state.Unread;
        }
        m_before = before;
    }

    void ReadCards() {
        m_cardsBefore = std::move(m_state.Cards);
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
                    const Room room = CardRoom(card);
                    if (room == Room::Empty) continue;
                    m_state.Cards.push_back(room);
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
    Room CardRoom(uintptr_t card) const {
        bool isCard = false;
        Room room = Room::Unknown;
        for (const uintptr_t piece : m_ctx->Ui.GetChildren(card)) {
            uint64_t slot = 0;
            if (!m_ctx->Memory.Read(piece + kCardPicture, &slot, sizeof(slot))) continue;
            const std::string picture = Picture(slot);
            if (picture.find("Incursion2/Rooms/") != std::string::npos) isCard = true;
            if (!m_ctx->Ui.IsVisible(piece)) continue;
            if (picture.find("Rooms/Path") != std::string::npos) return Room::Path;
            if (room == Room::Unknown) room = RoomOfIcon(picture);
            if (room == Room::Unknown) room = RoomOfName(m_ctx->Ui.GetStringId(piece));
        }
        return isCard ? room : Room::Empty;
    }

    // A tile that fills up while one card goes away holds that card's room.
    void LearnPlaced() {
        std::vector<Room> gone = m_cardsBefore;
        for (const Room card : m_state.Cards) {
            const auto it = std::find(gone.begin(), gone.end(), card);
            if (it != gone.end()) gone.erase(it);
        }
        for (int c = 0; c < Temple::kCells; ++c) {
            if (m_state.Tiles[c].Kind != Room::Unknown) continue;
            if (gone.size() == 1 && m_before[c].Kind == Room::Empty) m_known[c] = gone[0];
            m_state.Tiles[c].Kind = m_known[c];
        }
    }

    // He is always somewhere in rows 1 to 4. While his is the only room that can't be told, it is him.
    void PlaceArchitect() {
        if (Temple::FindArchitect(m_state.Tiles) >= 0) return;
        int only = -1, count = 0;
        for (int c = 0; c < Temple::kCells; ++c) {
            if (m_state.Tiles[c].Kind != Room::Unknown) continue;
            ++count;
            if (Temple::Row(c) < 4) only = c;
        }
        if (count == 1 && only >= 0) m_known[only] = m_state.Tiles[only].Kind = Room::Architect;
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

    static std::array<Room, Temple::kCells> NoneKnown() {
        std::array<Room, Temple::kCells> none{};
        none.fill(Room::Unknown);
        return none;
    }

    const PluginSDK::Context*                m_ctx = nullptr;
    uintptr_t                                m_console = 0;
    std::array<uintptr_t, Temple::kCells>    m_tiles{};
    State                                    m_state;
    Board                                    m_before{};
    std::vector<Room>                        m_cardsBefore;
    std::array<Room, Temple::kCells>         m_known = NoneKnown();   // rooms known from watching, not from their picture
    std::chrono::steady_clock::time_point    m_searched{}, m_read{};
};

} // namespace TempleReader
