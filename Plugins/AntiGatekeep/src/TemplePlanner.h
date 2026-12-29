// Works out where each room card goes in Atziri's temple.
//
// The plan follows RsFearless' guide (youtube z35SgFw7_-8): first a road one tile from the edge that
// leaves the Architect no free spot but F4, then one single chain of rooms from the entrance to him
// (the "snake"). A chain that ends at the Architect is not lost when the temple closes, as long as
// spare rooms ("bait") are there to be lost instead.
//
// Tiles are named as in the game's grid seen from the entrance: columns A-I, rows 1 (Atziri) to 9.
// Which rooms link is from ExileDB / PoE2DB / the wiki. No game or drawing code here, so it can be tested.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <sstream>
#include <string>
#include <utility>
#include <tuple>
#include <vector>

namespace Temple {

enum class Room : uint8_t {
    Empty, Path, Garrison, Commander, Armoury, Smithy, Generator, Spymaster, Legion, Synthflesh,
    Surgeon, Transcendent, Alchemy, Thaumaturge, Golem, Corruption, Sacrificial, Vault,
    Architect, Restricted, Unknown,
    Sacrifice,                      // the Sacrifice Room card: takes a room away and raises the Sacrificial Chamber
    Royal,                          // the Royal Access Chamber, which opens the door to Atziri
    Count
};

struct RoomInfo {
    const char* Name;
    const char* Short;              // fits on a tile
    std::array<const char*, 4> Tiers;   // the names the game shows, by tier
};

inline const RoomInfo& Info(Room room) {
    static const std::array<RoomInfo, static_cast<size_t>(Room::Count)> kInfo{ {
        { "Empty", "", {} },
        { "Path", "Path", { "Path" } },
        { "Garrison", "Garr", { "Guardhouse", "Barracks", "Hall of War", "Warrior Assembly" } },
        { "Commander", "Cmdr", { "Commander's Chamber", "Commander's Hall", "Commander's Headquarters", "Commander's Station" } },
        { "Armoury", "Arm", { "Depot", "Arsenal", "Gallery", "Royal Reserves" } },
        { "Smithy", "Smith", { "Bronzeworks", "Chamber of Iron", "Golden Forge", "Immaculate Forge" } },
        { "Generator", "Gen", { "Dynamo", "Shrine of Empowerment", "Solar Nexus", "Infinite Horizon" } },
        { "Spymaster", "Spy", { "Spymaster's Study", "Hall of Shadows", "Omnipresent Panopticon", "Espionage Core" } },
        { "Legion Barracks", "Legion", { nullptr, "Viper's Loyals", "Elite Legion", "Unmatched Legionnaires" } },
        { "Synthflesh Lab", "Synth", { "Prosthetic Research", "Synthflesh Sanctum", "Crucible of Transcendence", "Supremacy of Function" } },
        { "Flesh Surgeon", "Surg", { "Surgeon's Ward", "Surgeon's Theatre", "Surgeon's Symphony", "Surgical Glory" } },
        { "Transcendent Barracks", "Trans", { nullptr, "Steelflesh Quarters", "Collective Legion", "Chamber of the Perfected" } },
        { "Alchemy Lab", "Alch", { "Chamber of Souls", "Core Machinarium", "Grand Phylactory", "Decorous Phylactory" } },
        { "Thaumaturge", "Thaum", { "Thaumaturge's Laboratory", "Thaumaturge's Cuttery", "Thaumaturge's Cathedral", "Thaumaturge's Culmination" } },
        { "Golem Works", "Golem", { "Workshop", "Automaton Lab", "Stone Legion", "Precision of Science" } },
        { "Corruption Chamber", "Corr", { "Crimson Hall", "Catalyst of Corruption", "Locus of Corruption", "Rapture of Corruption" } },
        { "Sacrificial Chamber", "Sac", { "Altar of Sacrifice", "Hall of Offerings", "Apex of Oblation", "Empyrean of Blood" } },
        { "Sealed Vault", "Vault", { "Sealed Vault" } },
        { "Architect", "ARCH", { "Architect's Chamber" } },
        { "Restricted room", "Restr", {} },
        { "Unknown room", "?", {} },
        { "Sacrifice Room", "Sacr", { "Sacrifice Room" } },
        { "Royal Access Chamber", "Royal", { "Royal Access Chamber" } },
    } };
    return kInfo[static_cast<size_t>(room)];
}

inline constexpr int kSize = 9;
inline constexpr int kCells = kSize * kSize;

constexpr int At(int col, int row) { return row * kSize + col; }              // row 0 is row "1"
constexpr int Col(int cell) { return cell % kSize; }
constexpr int Row(int cell) { return cell / kSize; }
constexpr int Cell(const char* name) { return At(name[0] - 'A', name[1] - '1'); }
inline std::string CellName(int cell) {
    return { static_cast<char>('A' + Col(cell)), static_cast<char>('1' + Row(cell)) };
}

inline constexpr int kEntrance = Cell("E9");
inline constexpr int kGoal     = Cell("F4");   // where the Architect has to stand in the guide's snakes
inline constexpr int kDoor     = Cell("E1");   // Atziri's chamber is behind this one, outside the grid

inline const std::vector<int>& Neighbours(int cell) {
    static const auto kAll = [] {
        std::array<std::vector<int>, kCells> all;
        for (int c = 0; c < kCells; ++c) {
            if (Row(c) > 0)         all[c].push_back(c - kSize);
            if (Col(c) < kSize - 1) all[c].push_back(c + 1);
            if (Row(c) < kSize - 1) all[c].push_back(c + kSize);
            if (Col(c) > 0)         all[c].push_back(c - 1);
        }
        return all;
    }();
    return kAll[static_cast<size_t>(cell)];
}

// The same tile, or one of the eight around it.
constexpr bool Near(int a, int b) {
    const int cols = Col(a) - Col(b), rows = Row(a) - Row(b);
    return cols >= -1 && cols <= 1 && rows >= -1 && rows <= 1;
}

// The sides a tile is open to, seen from Atziri's end: left is column A, top is row 1. A path is open
// only where its picture is; a room opens towards whatever fits it.
using Sides = uint8_t;
inline constexpr Sides kLeft = 1, kTop = 2, kRight = 4, kBottom = 8, kAllSides = 15;

// The side of a tile that a neighbour is on.
inline Sides SideTo(int from, int to) {
    if (to == from - 1) return kLeft;
    if (to == from + 1) return kRight;
    return to < from ? kTop : kBottom;
}

struct Tile {
    Room  Kind = Room::Empty;
    int   Tier = 1;
    Sides Open = kAllSides;
    bool  Medal = false;            // in a finished layout: the last tier comes from Quipolatl's Medallion
    bool operator==(const Tile&) const = default;
};
using Board = std::array<Tile, kCells>;

inline Board EmptyBoard() {
    Board b{};
    b[kEntrance].Kind = Room::Path;
    return b;
}

// Two rooms side by side are joined only when one works on the other; a Path joins everything.
inline bool Linked(Room a, Room b) {
    if (a == Room::Empty || b == Room::Empty) return false;
    if (a == Room::Path || b == Room::Path) return true;
    if (a == Room::Architect || b == Room::Architect || a == Room::Royal || b == Room::Royal) return true;
    static constexpr std::pair<Room, Room> kPairs[] = {
        { Room::Garrison, Room::Commander },     { Room::Garrison, Room::Armoury },
        { Room::Garrison, Room::Spymaster },     { Room::Garrison, Room::Synthflesh },
        { Room::Commander, Room::Transcendent }, { Room::Armoury, Room::Smithy },
        { Room::Armoury, Room::Alchemy },        { Room::Armoury, Room::Legion },
        { Room::Smithy, Room::Golem },           { Room::Generator, Room::Thaumaturge },
        { Room::Generator, Room::Sacrificial },  { Room::Spymaster, Room::Legion },
        { Room::Legion, Room::Synthflesh },      { Room::Synthflesh, Room::Surgeon },
        { Room::Synthflesh, Room::Transcendent },{ Room::Alchemy, Room::Thaumaturge },
        { Room::Thaumaturge, Room::Sacrificial },{ Room::Thaumaturge, Room::Corruption },
        { Room::Corruption, Room::Sacrificial },
    };
    for (const auto& [x, y] : kPairs) if ((a == x && b == y) || (a == y && b == x)) return true;
    return false;
}

// Whether two neighbouring tiles are joined: they fit each other and both are open to that side.
inline bool Joined(const Board& board, int a, int b) {
    return Linked(board[a].Kind, board[b].Kind) && (board[a].Open & SideTo(a, b)) && (board[b].Open & SideTo(b, a));
}

// What a card or a medallion offers.
struct Card {
    Room  Kind = Room::Empty;
    Sides Open = kAllSides;
    bool operator==(const Card&) const = default;
};

// Rooms that take only one neighbour of a kind: a second one does not join, so it can't be placed there.
inline bool TakesOnlyOne(Room target, Room source) {
    return (target == Room::Smithy && source == Room::Golem) || (target == Room::Garrison && source == Room::Armoury) ||
           (target == Room::Armoury && source == Room::Alchemy) || (target == Room::Corruption && source == Room::Thaumaturge) ||
           (target == Room::Legion && source == Room::Spymaster) || (target == Room::Transcendent && source == Room::Synthflesh);
}

// A Garrison beside a Spymaster turns into a Legion Barracks, beside a Synthflesh Lab into a
// Transcendent Barracks, so each stands for the others.
inline bool SameRoom(Room have, Room want) {
    const auto plain = [](Room r) { return r == Room::Legion || r == Room::Transcendent ? Room::Garrison : r; };
    return plain(have) == plain(want);
}

inline std::array<bool, kCells> Reachable(const Board& board) {
    std::array<bool, kCells> seen{};
    std::vector<int> queue{ kEntrance };
    seen[kEntrance] = true;
    for (size_t i = 0; i < queue.size(); ++i) {
        for (const int n : Neighbours(queue[i])) {
            if (seen[n] || !Joined(board, queue[i], n)) continue;
            seen[n] = true;
            queue.push_back(n);
        }
    }
    return seen;
}

// Whether the game takes this card on this tile: it has to join on to something the entrance leads to.
inline bool CanPlace(const Board& board, const std::array<bool, kCells>& reachable, const Card& card, int cell) {
    const Room room = card.Kind;
    if (board[cell].Kind != Room::Empty) return false;
    const auto around = Neighbours(cell);
    if (room == Room::Sacrificial) {
        for (const auto& t : board) if (t.Kind == Room::Sacrificial) return false;
    }
    // Both turn a Garrison into other barracks, which the room it already works with can rule out.
    if (room == Room::Spymaster || room == Room::Synthflesh) {
        const Room holds = room == Room::Spymaster ? Room::Commander : Room::Armoury;
        for (const int n : around) {
            if (board[n].Kind != Room::Garrison) continue;
            for (const int m : Neighbours(n)) if (board[m].Kind == holds) return false;
        }
    }
    for (const int n : around) {
        const Room other = board[n].Kind;
        if (!reachable[n] || !(card.Open & SideTo(cell, n)) || !(board[n].Open & SideTo(n, cell))) continue;
        if (other == Room::Path) return true;
        if (room == Room::Path || room == Room::Generator || other == Room::Architect || other == Room::Royal || !Linked(room, other)) continue;
        if (TakesOnlyOne(other, room)) {
            const auto beside = Neighbours(n);
            if (std::any_of(beside.begin(), beside.end(), [&](int m) { return board[m].Kind == room; })) continue;
        }
        return true;
    }
    return false;
}

enum class Goal : int { Lock = 0, Full = 1, Own = 2, Atziri = 3 };      // Own: read from a simulator link

struct Step {
    int  Where;
    Room Want;
    int  Tier = 1;      // from the user's link: what they set there
    bool Medal = false;
};

// The chain from the entrance to the Architect, in order.
inline const std::vector<Step>& Chain(Goal goal) {
    using R = Room;
    const auto build = [](std::initializer_list<std::pair<const char*, R>> list) {
        std::vector<Step> out;
        for (const auto& [name, room] : list) out.push_back({ Cell(name), room });
        return out;
    };
    // The first chain that reaches the Architect (25:00 in the video).
    static const std::vector<Step> kLock = build({
        { "F9", R::Thaumaturge }, { "G9", R::Alchemy }, { "H9", R::Armoury }, { "I9", R::Smithy }, { "I8", R::Golem },
        { "I7", R::Smithy }, { "I6", R::Golem }, { "I5", R::Smithy }, { "I4", R::Golem }, { "I3", R::Smithy },
        { "I2", R::Golem }, { "I1", R::Smithy }, { "H1", R::Golem }, { "G1", R::Smithy }, { "F1", R::Golem },
        { "E1", R::Smithy }, { "D1", R::Golem }, { "C1", R::Smithy }, { "B1", R::Golem }, { "A1", R::Smithy },
        { "A2", R::Armoury }, { "A3", R::Alchemy }, { "A4", R::Armoury }, { "B4", R::Garrison }, { "B5", R::Spymaster },
        { "C5", R::Garrison }, { "C6", R::Armoury }, { "D6", R::Alchemy }, { "D5", R::Thaumaturge }, { "E5", R::Sacrificial },
        { "E6", R::Corruption }, { "F6", R::Thaumaturge }, { "G6", R::Alchemy }, { "G5", R::Armoury }, { "H5", R::Garrison },
        { "H4", R::Commander }, { "H3", R::Garrison }, { "G3", R::Commander }, { "F3", R::Garrison },
    });
    // The finished layout (10:00 in the video).
    static const std::vector<Step> kFull = build({
        { "E8", R::Path }, { "F8", R::Generator }, { "G8", R::Thaumaturge }, { "G9", R::Alchemy }, { "H9", R::Armoury },
        { "I9", R::Smithy }, { "I8", R::Golem }, { "I7", R::Smithy }, { "I6", R::Golem }, { "I5", R::Smithy },
        { "I4", R::Golem }, { "I3", R::Smithy }, { "I2", R::Golem }, { "I1", R::Smithy }, { "H1", R::Golem },
        { "G1", R::Smithy }, { "F1", R::Golem }, { "E1", R::Smithy }, { "D1", R::Golem }, { "C1", R::Smithy },
        { "B1", R::Golem }, { "A1", R::Smithy }, { "A2", R::Armoury }, { "A3", R::Alchemy }, { "A4", R::Armoury },
        { "B4", R::Garrison }, { "B5", R::Spymaster }, { "C5", R::Garrison }, { "C6", R::Armoury }, { "D6", R::Alchemy },
        { "D5", R::Thaumaturge }, { "E5", R::Sacrificial }, { "E6", R::Corruption }, { "F6", R::Thaumaturge }, { "G6", R::Alchemy },
        { "G7", R::Armoury }, { "H7", R::Garrison }, { "H6", R::Commander }, { "H5", R::Garrison }, { "H4", R::Commander },
        { "H3", R::Garrison }, { "H2", R::Commander }, { "G2", R::Garrison }, { "F2", R::Commander }, { "E2", R::Garrison },
        { "D2", R::Commander }, { "C2", R::Garrison }, { "C3", R::Commander }, { "C4", R::Garrison }, { "D4", R::Armoury },
        { "D3", R::Alchemy }, { "E3", R::Thaumaturge }, { "F3", R::Corruption },
    });
    return goal == Goal::Full ? kFull : kLock;
}

// The road one tile from the edge. It carries the Golem Works and Smithies along the edge, and keeps
// the Architect away from there.
inline const std::vector<int>& Road() {
    static const std::vector<int> kRoad = [] {
        std::vector<int> out;
        for (const char* name : { "E8", "F8", "G8", "H8", "H7", "H6", "H5", "H4", "H3", "H2", "G2", "F2", "E2", "D2", "C2", "B2" }) {
            out.push_back(Cell(name));
        }
        return out;
    }();
    return kRoad;
}

// What to build: the rooms in the order to place them, each hanging on an earlier one.
struct Layout {
    static constexpr int kFromEntrance = -1, kLoose = -2;

    std::vector<Step> Steps;
    std::vector<int>  Parent;       // for each step the one it hangs on, or one of the two above
    int               Goal = -1;    // the Architect's tile, -1: anywhere
    bool              Rush = false;     // no rooms wanted, only the ways to the Architect and to Atziri
    int               LeadsToGoal = kLoose; // the step beside him that the way to him goes through
    bool              Guide = false;        // one of the guide's snakes, not a layout of the user's
};

inline Layout GuideLayout(Goal goal) {
    Layout out;
    if (goal == Goal::Atziri) { out.Rush = true; return out; }
    out.Steps = Chain(goal);
    out.Goal = kGoal;
    out.Guide = true;
    for (size_t i = 0; i < out.Steps.size(); ++i) out.Parent.push_back(static_cast<int>(i) - 1);
    out.LeadsToGoal = static_cast<int>(out.Steps.size()) - 1;
    return out;
}

// A layout from a tree of rooms: followed from the entrance, nearest rooms first.
inline Layout LayoutOf(const Board& board) {
    Layout out;
    std::array<int, kCells> order{};
    order.fill(Layout::kLoose);
    order[kEntrance] = Layout::kFromEntrance;
    std::vector<int> queue{ kEntrance };
    for (int c = 0; c < kCells; ++c) if (board[c].Kind == Room::Architect) out.Goal = c;
    const auto add = [&](int cell, int parent) {
        order[cell] = static_cast<int>(out.Steps.size());
        out.Steps.push_back({ cell, board[cell].Kind, board[cell].Tier, board[cell].Medal });
        out.Parent.push_back(parent);
    };
    const auto wanted = [&](int c) { return board[c].Kind != Room::Empty && c != out.Goal && c != kEntrance; };
    for (size_t i = 0; i < queue.size(); ++i) {
        for (const int n : Neighbours(queue[i])) {
            if (n == out.Goal && queue[i] != kEntrance) out.LeadsToGoal = order[queue[i]];
            if (!wanted(n) || order[n] != Layout::kLoose || !Linked(board[queue[i]].Kind, board[n].Kind)) continue;
            add(n, order[queue[i]]);
            queue.push_back(n);
        }
    }
    for (int c = 0; c < kCells; ++c) if (wanted(c) && order[c] == Layout::kLoose) add(c, Layout::kLoose);
    return out;
}

// The board with the tier each room reaches where it stands: every kind of neighbour that works on a room
// adds one, up to III. The Sacrificial Chamber and the Spymaster are raised by hand, so they count as III.
// Where a Garrison turns into barracks, the board returned has the barracks.
inline Board WithTiers(Board b) {
    const auto beside = [&](int cell, Room room) {
        int count = 0;
        for (const int n : Neighbours(cell)) if (b[n].Kind == room && Joined(b, cell, n)) ++count;
        return count;
    };
    const auto kinds = [&](int cell, std::initializer_list<Room> rooms) {
        int count = 0;
        for (const Room r : rooms) if (beside(cell, r)) ++count;
        return count;
    };
    std::array<Room, kCells> turned{};
    for (int c = 0; c < kCells; ++c) {
        turned[c] = b[c].Kind;
        if (b[c].Kind != Room::Garrison) continue;
        if (beside(c, Room::Spymaster)) turned[c] = Room::Legion;
        else if (beside(c, Room::Synthflesh) && !beside(c, Room::Armoury)) turned[c] = Room::Transcendent;
    }
    for (int c = 0; c < kCells; ++c) b[c].Kind = turned[c];

    // A Generator's power runs along Paths and ends in the first rooms beside them.
    std::array<int, kCells> power{};
    for (int g = 0; g < kCells; ++g) {
        if (b[g].Kind != Room::Generator) continue;
        b[g].Tier = 1 + kinds(g, { Room::Thaumaturge, Room::Sacrificial });
        std::array<int, kCells> steps;
        steps.fill(-1);
        steps[g] = 0;
        std::vector<int> queue{ g };
        for (size_t i = 0; i < queue.size(); ++i) {
            const int c = queue[i];
            if (steps[c] == 2 + b[g].Tier || (c != g && b[c].Kind != Room::Path)) continue;
            for (const int n : Neighbours(c)) {
                if (steps[n] >= 0 || !Joined(b, c, n) || (c == g && b[n].Kind != Room::Path)) continue;
                steps[n] = steps[c] + 1;
                queue.push_back(n);
                if (b[n].Kind != Room::Path) ++power[n];
            }
        }
    }
    for (int c = 0; c < kCells; ++c) {
        const int fed = (std::min)(power[c], 1);
        int tier = 1;
        switch (b[c].Kind) {
        case Room::Garrison:     tier = 1 + kinds(c, { Room::Commander, Room::Armoury }); break;
        case Room::Commander:    tier = beside(c, Room::Garrison) + beside(c, Room::Transcendent); break;
        case Room::Armoury:      tier = 1 + kinds(c, { Room::Smithy, Room::Alchemy }); break;
        case Room::Smithy:       tier = 1 + kinds(c, { Room::Golem }) + fed; break;
        case Room::Golem:        tier = 1 + power[c]; break;
        case Room::Generator:    tier = b[c].Tier; break;
        case Room::Synthflesh:   tier = 1 + kinds(c, { Room::Surgeon }) + fed; break;
        case Room::Legion:       tier = 2 + kinds(c, { Room::Armoury }); break;
        case Room::Transcendent: tier = 2 + fed; break;
        case Room::Alchemy:      tier = 1 + beside(c, Room::Thaumaturge); break;
        case Room::Corruption:   tier = 1 + kinds(c, { Room::Thaumaturge, Room::Sacrificial }); break;
        case Room::Thaumaturge:  tier = beside(c, Room::Sacrificial) ? 3 : 1; break;
        case Room::Sacrificial:
        case Room::Spymaster:    tier = 3; break;
        default: break;
        }
        b[c].Tier = std::clamp(tier, 1, 3);
    }
    for (int c = 0; c < kCells; ++c) {                      // as good as the lab beside it
        if (b[c].Kind != Room::Surgeon) continue;
        for (const int n : Neighbours(c)) if (b[n].Kind == Room::Synthflesh) b[c].Tier = (std::max)(b[c].Tier, b[n].Tier);
    }
    return b;
}

// Paths, vaults and the rooms of the bosses have no tier in the game.
inline bool HasTier(Room room) {
    return room != Room::Empty && room != Room::Path && room != Room::Architect && room != Room::Vault && room != Room::Restricted &&
           room != Room::Unknown && room != Room::Sacrifice && room != Room::Royal;
}

// The finished layout, every room with the tier it reaches. Quipolatl's Medallion raises a room by one,
// once: it goes to the rooms marked in the user's link, or else to all that their neighbours leave below III.
inline Board FinishedBoard(const Layout& layout) {
    Board b = EmptyBoard();
    if (layout.Rush) return b;
    for (const auto& s : layout.Steps) b[s.Where] = { s.Want, 1 };
    if (layout.Goal >= 0) b[layout.Goal] = { Room::Architect, 1 };
    b = WithTiers(b);
    const bool marked = std::any_of(layout.Steps.begin(), layout.Steps.end(), [](const Step& s) { return s.Medal; });
    for (const auto& s : layout.Steps) {
        Tile& t = b[s.Where];
        t.Medal = marked ? s.Medal : HasTier(t.Kind) && (std::max)(t.Tier, s.Tier) < 3;
        t.Tier = (std::max)((std::min)(t.Tier + (t.Medal ? 1 : 0), 3), (std::min)(s.Tier + (t.Medal && !marked ? 1 : 0), 4));
    }
    return b;
}

// Reads a link of the temple simulator (sulozor.github.io/#/atziri-temple?t=...). The part after "t="
// is base64url: one byte of flags, then one byte per tile from A1 on, the room in the upper five bits
// and the tier in the lower three. Then come lists of one bit per tile, the flags say which: tiers set by
// hand (1) and tiles with Quipolatl's Medallion (2). False when there is no layout in the text.
inline bool ReadLink(const std::string& text, Board& board) {
    size_t at = text.find("?t=");
    if (at == std::string::npos) at = text.find("&t=");
    if (at == std::string::npos) return false;
    constexpr size_t kList = (kCells + 7) / 8, kLength = kCells + 1 + 2 * kList;
    std::vector<int> bytes;
    int bits = 0, held = 0;
    for (size_t i = at + 3; i < text.size() && bytes.size() < kLength; ++i) {
        const char c = text[i];
        const int value = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
                        : c == '-' || c == '+' ? 62 : c == '_' || c == '/' ? 63 : -1;
        if (value < 0) break;
        bits = (bits << 6 | value) & 0xFFFF;
        held += 6;
        if (held >= 8) { held -= 8; bytes.push_back(bits >> held & 0xFF); }
    }
    bytes.resize(kLength, 0);    // the simulator takes missing tiles as empty too
    static constexpr Room kRooms[] = {
        Room::Empty, Room::Path, Room::Garrison, Room::Transcendent, Room::Legion, Room::Commander, Room::Armoury, Room::Smithy,
        Room::Generator, Room::Spymaster, Room::Synthflesh, Room::Surgeon, Room::Golem, Room::Alchemy, Room::Thaumaturge,
        Room::Corruption, Room::Sacrificial, Room::Empty, Room::Vault, Room::Architect, Room::Empty,
    };
    Board read{};
    int rooms = 0;
    const size_t medals = kCells + 1 + (bytes[0] & 1 ? kList : 0);
    for (int c = 0; c < kCells; ++c) {
        const size_t room = static_cast<size_t>(bytes[static_cast<size_t>(c) + 1] >> 3);
        if (room < std::size(kRooms)) read[c] = { kRooms[room], (bytes[static_cast<size_t>(c) + 1] & 7) + 1 };
        read[c].Medal = HasTier(read[c].Kind) && (bytes[0] & 2) && (bytes[medals + static_cast<size_t>(c) / 8] >> c % 8 & 1);
        if (c != kEntrance && read[c].Kind != Room::Empty && read[c].Kind != Room::Architect) ++rooms;
    }
    read[kEntrance] = { Room::Path, 1 };
    if (!rooms) return false;
    board = read;
    return true;
}

inline int FindRoom(const Board& board, Room room) {
    for (int c = 0; c < kCells; ++c) if (board[c].Kind == room) return c;
    return -1;
}

inline int FindArchitect(const Board& board) {
    for (int c = 0; c < kCells; ++c) if (board[c].Kind == Room::Architect) return c;
    return -1;
}

// Where he moves, per D1REST's guide (youtube hi8ETzXWNEQ, 22:12 to 24:44); the game doesn't say.

// The tiles he can ever stand on: the four rows nearest to Atziri, the edge included.
constexpr bool ArchitectFits(int cell) { return Row(cell) < 4; }

// Half the time he stays where he is, whatever the temple looks like. In percent.
inline constexpr int kStays = 50;

// The tiles he could move to: nothing on them nor on the eight tiles around. Where he stands now
// counts as taken too.
inline std::vector<int> ArchitectSpots(const Board& board) {
    std::vector<int> out;
    for (int c = 0; c < kCells; ++c) {
        if (!ArchitectFits(c) || board[c].Kind != Room::Empty) continue;
        bool clear = true;
        for (int row = (std::max)(0, Row(c) - 1); row <= (std::min)(kSize - 1, Row(c) + 1); ++row)
            for (int col = (std::max)(0, Col(c) - 1); col <= (std::min)(kSize - 1, Col(c) + 1); ++col) clear &= board[At(col, row)].Kind == Room::Empty;
        if (clear) out.push_back(c);
    }
    return out;
}

// Which tiles are joined to which. Taking tiles away doesn't change the links between the others.
struct Links {
    std::array<std::array<int, 4>, kCells> To{};
    std::array<int, kCells>                Count{};

    explicit Links(const Board& board) {
        for (int c = 0; c < kCells; ++c)
            for (const int n : Neighbours(c)) if (Joined(board, c, n)) To[c][static_cast<size_t>(Count[c]++)] = n;
    }
};

// The tiles that can go without cutting another off from the entrance, and those cut off already.
// `links`: of this board, or of the one it was before tiles were taken away.
inline std::vector<int> LooseTiles(const Board& board, const Links& links) {
    std::array<int, kCells> seen{}, low{};
    std::array<bool, kCells> holds{};
    int time = 0;
    const auto visit = [&](const auto& self, int cell, int parent) -> void {
        seen[cell] = low[cell] = ++time;
        for (int i = 0; i < links.Count[cell]; ++i) {
            const int n = links.To[cell][static_cast<size_t>(i)];
            if (n == parent || board[n].Kind == Room::Empty) continue;
            if (seen[n]) { low[cell] = (std::min)(low[cell], seen[n]); continue; }
            self(self, n, cell);
            low[cell] = (std::min)(low[cell], low[n]);
            if (low[n] >= seen[cell]) holds[cell] = true;
        }
    };
    visit(visit, kEntrance, -1);
    std::vector<int> out;
    for (int c = 0; c < kCells; ++c) {
        const Room kind = board[c].Kind;
        if (kind == Room::Empty || kind == Room::Architect || kind == Room::Restricted || kind == Room::Royal || c == kEntrance || holds[c]) continue;
        out.push_back(c);
    }
    return out;
}

inline std::vector<int> LooseTiles(const Board& board) { return LooseTiles(board, Links(board)); }

inline constexpr int kPointsPerKill = 3;       // for killing Atziri, since 1.0
inline constexpr int kAtlasPoints  = 36;

// The temple part of the atlas passive tree.
struct AtlasPoints {
    int  Spent = -1;                           // -1: not seen yet
    int  Total = kAtlasPoints;
    int  Calm  = 0;                            // "1% reduced Temple Destabilisation" passives taken
    bool operator==(const AtlasPoints&) const = default;
};

inline int KillsLeft(const AtlasPoints& p) {
    return p.Spent < 0 ? -1 : ((std::max)(0, p.Total - p.Spent) + kPointsPerKill - 1) / kPointsPerKill;
}

// What the temple loses, in percent of its rooms: per guides, the game doesn't say. `calm`: percent
// less from the atlas passives.
inline constexpr int kLostOnClosing = 10, kLostWithBoss = 30;

inline int RoomCount(const Board& board) {
    return static_cast<int>(std::count_if(board.begin(), board.end(), [](const Tile& t) { return t.Kind != Room::Empty && t.Kind != Room::Architect; })) - 1;
}

inline int RoomsLost(int rooms, int percent, int calm) {
    return (rooms * percent * (100 - calm) + 5000) / 10000;
}

// How likely he lands on a tile when he is killed now, in percent: about 30% of the rooms go first,
// then he stays or takes one of the free spots at random. Tried out a few hundred times. `kept`: rooms that a
// medallion keeps from falling.
inline int ChanceToLand(const Board& board, int goal, int calm = 0, const std::vector<int>& kept = {}, int tries = 300) {
    const int lose = RoomsLost(RoomCount(board), kLostWithBoss, calm);
    uint32_t seed = 2463534242u;                         // the same temple gives the same answer
    const auto pick = [&](size_t count) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return static_cast<size_t>(seed % count); };
    const Links links(board);
    double sum = 0;
    for (int t = 0; t < tries; ++t) {
        Board b = board;
        for (int lost = lose; lost > 0; --lost) {
            auto loose = LooseTiles(b, links);
            std::erase_if(loose, [&](int c) { return std::find(kept.begin(), kept.end(), c) != kept.end(); });
            if (loose.empty()) break;
            b[loose[pick(loose.size())]] = {};
        }
        const auto spots = ArchitectSpots(b);
        if (std::find(spots.begin(), spots.end(), goal) != spots.end()) sum += 1.0 / static_cast<double>(spots.size());
    }
    return static_cast<int>(sum * (100 - kStays) / tries + 0.5);
}

enum class Why : uint8_t {
    Chain,          // its place in the snake
    Road,           // the road along the edge
    Reach,          // leads to the Architect, who has to be fought to make him move
    Door,           // leads to Atziri's door
    Royal,          // leads to the Royal Access Chamber
    RoyalSpot,      // the best tile for the Royal Access Chamber
    Enough,         // more rooms would only have to be cleared
    Close,          // joins the Architect a second time, over the tiles he could wrongly move to
    Around,         // a second way to him, so that a tile that has to go is no longer needed
    Block,          // takes a free spot away from the Architect
    Bait,           // to be lost instead of the snake
    SpyFight,       // loses against the snake's Spymaster, which goes up a tier
    NoPlace,        // no tile helps: leave the card
    KeepSpy,        // would fight the snake's Spymaster while that is still tier 1
    SpyDone,        // the snake's Spymaster is tier 3 already
    Sacrifice,      // the room to give up for the Sacrifice Room card
    KeepSacrifice,  // the second Sacrifice Room card, which has its own moment
    Later,          // a room of the snake whose turn comes after the line along the edge
    AfterRoad,      // a piece of that line, which starts at the top once the road is there
};

struct Move {
    int  Card  = -1;                // index into the cards handed in
    Room Kind  = Room::Empty;
    int  Where = -1;                // -1: don't place it
    Why  Reason = Why::NoPlace;
    Sides Open = kAllSides;         // the path's shape
    bool Medallion = false;         // the room comes from a medallion, not from a card
    bool Loop = false;              // it closes a loop, until one of the tiles around falls
};

// The medallions held that the plan can use.
struct Medallions {
    std::vector<Room> Rooms;        // each adds this room (Uromoti's)
    int               Protect = 0;  // each keeps one room from falling once (Juatalotli's)
    bool operator==(const Medallions&) const = default;
};

// The temple as it was last seen, as text, to show its plan away from the console.
inline constexpr const char* kSeenHeader = "temple 1";

inline std::string WriteSeen(const Board& board, const std::vector<Card>& cards, const Medallions& held) {
    std::ostringstream out;
    out << kSeenHeader << "\n";
    for (const Tile& t : board) out << static_cast<int>(t.Kind) << " " << t.Tier << " " << static_cast<int>(t.Open) << "\n";
    out << cards.size();
    for (const Card& c : cards) out << " " << static_cast<int>(c.Kind) << " " << static_cast<int>(c.Open);
    out << "\n" << held.Protect << " " << held.Rooms.size();
    for (const Room room : held.Rooms) out << " " << static_cast<int>(room);
    out << "\n";
    return out.str();
}

inline bool ReadSeen(const std::string& text, Board& board, std::vector<Card>& cards, Medallions& held) {
    std::istringstream in(text);
    std::string header;
    if (!std::getline(in, header) || header != kSeenHeader) return false;
    bool good = true;
    const auto number = [&](int highest) {
        int value = 0;
        if (!(in >> value) || value < 0 || value > highest) good = false;
        return good ? value : 0;
    };
    const auto room = [&] { return static_cast<Room>(number(static_cast<int>(Room::Count) - 1)); };
    Board tiles{};
    std::vector<Card> hand;
    Medallions medals;
    for (Tile& t : tiles) {
        t.Kind = room();
        t.Tier = (std::max)(1, number(4));
        t.Open = static_cast<Sides>(number(kAllSides));
    }
    for (int left = number(100); good && left > 0; --left) {
        Card c;
        c.Kind = room();
        c.Open = static_cast<Sides>(number(kAllSides));
        hand.push_back(c);
    }
    medals.Protect = number(100);
    for (int left = number(100); good && left > 0; --left) medals.Rooms.push_back(room());
    if (!good) return false;
    board = tiles;
    cards = std::move(hand);
    held = std::move(medals);
    return true;
}

enum class Phase : uint8_t { FindArchitect, MoveArchitect, KillArchitect, BuildSnake, SnakeDone,
                             ReachArchitect, TakeRoyal, ReachDoor, ReachRoyal, KillAtziri };      // the last five: Goal::Atziri

struct Plan {
    Phase             Now = Phase::FindArchitect;
    int               Architect = -1;
    bool              Rush = false; // the plan for Atziri kills
    int               Goal = -1;    // where he has to stand, -1: anywhere
    bool              Guide = true; // the guide's snake, not a layout of the user's
    bool              ArchitectReachable = false;
    bool              OnRoad = false;   // the Architect stands on the road and there is no way past him
    bool              Closing = false;  // first close the way over the top, then kill him: `Around` has what is missing
    std::vector<int>  OpenSpots;    // free spots of his besides F4, after the moves
    int               Chance = 0;   // percent, that he lands on his tile when he is killed after the moves
    std::vector<int>  MustFall;     // tiles that have to go before he can stand on F4, or before the snake fits
    bool              Held = false; // the way to the Architect goes over them, so they can't fall
    int               LostOnClosing = 0, LostWithBoss = 0;     // about so many rooms go
    bool              Exposed = false;  // the Royal Access Chamber is joined, but Atziri's door isn't
    std::vector<Card> Around;       // the paths still missing on the way around them or to the next goal, ...
    std::vector<int>  AroundAt;     // ... and their tiles
    std::vector<Move> Moves;        // in the order to place them, then the cards to leave
    int               ChainDone = 0;
    int               ChainSize = 0;
    int               LineDone = 0, LineSize = 0;   // the Smithies and Golem Works along the edge
    int               BaitCount = 0;
    std::vector<int>  LooseSnake;   // pieces of the snake that can fall when the temple closes
    int               LooseBait = 0;    // spare tiles that can fall instead
    std::vector<int>  Protect;      // the rooms to use the protecting medallions on
    std::vector<int>  Locked;       // the rooms that already have one
    int               LockChance = 0;   // percent, that he lands on his tile once those are used, 0: they don't help
    // As the temple is now, before the cards are placed: what can destabilize, since nothing hangs on it.
    std::vector<int>  AtRisk;       // needed for the plan
    std::vector<int>  Spare;        // not needed: these can be sacrificed, best first
};

// The rooms locked so far, going by what changed since `plan` was made: the game doesn't say which
// room a medallion went to, so one that is gone counts for the room the plan asked for.
inline std::vector<int> LockedNow(std::vector<int> locked, const Plan& plan, const Board& before, const Board& now, int heldBefore, int heldNow) {
    if (FindArchitect(before) != FindArchitect(now) || heldNow > heldBefore) return {};
    if (heldNow == heldBefore - 1 && plan.LockChance > 0 && !plan.Protect.empty()) locked.push_back(plan.Protect.front());
    std::erase_if(locked, [&](int c) { return !SameRoom(before[c].Kind, now[c].Kind) || now[c].Kind == Room::Empty; });
    return locked;
}

class Planner {
public:
    Planner(const Board& board, Goal goal) : Planner(board, GuideLayout(goal)) {}

    Planner(const Board& board, Layout layout) : m_board(board), m_layout(std::move(layout)), m_chain(m_layout.Steps), m_goal(m_layout.Goal) {
        m_want.fill(Room::Empty);
        m_order.fill(-1);
        for (size_t i = 0; i < m_chain.size(); ++i) {
            m_want[m_chain[i].Where] = m_chain[i].Want;
            m_order[m_chain[i].Where] = static_cast<int>(i);
        }
        m_target = FinishedBoard(m_layout);
        m_road.fill(false);
        if (m_goal == kGoal) for (const int c : Road()) m_road[c] = true;     // it only works for that tile
    }
    Planner(const Planner&) = delete;                    // m_chain points into m_layout
    Planner& operator=(const Planner&) = delete;

    // Rooms from medallions are used like cards, but only where they make the snake longer: they are
    // kept otherwise. Their numbers in Move::Card go on after the cards'.
    // How much less the temple loses thanks to the atlas passives, in percent.
    void SetLocked(std::vector<int> rooms) { m_locked = std::move(rooms); }
    void SetCalm(int percent) { m_calm = std::clamp(percent, 0, 100); }

    Plan Run(std::vector<Card> cards, const Medallions& held = {}) {
        const size_t dealt = cards.size();
        for (const Room room : held.Rooms) cards.push_back({ room });
        Plan plan;
        plan.Architect = FindArchitect(m_board);
        plan.Goal = m_goal;
        plan.Guide = m_layout.Guide;
        plan.Rush = m_layout.Rush;
        m_moving = m_goal >= 0 && plan.Architect != m_goal;
        m_architect = plan.Architect;
        FindSpare(plan);

        std::vector<bool> used(cards.size(), false);
        for (size_t round = 0; round < cards.size(); ++round) {
            m_reachable = Reachable(m_board);
            m_gain.fill(kNoWay);
            m_chanceNow = -1;
            m_lasting = m_moving && !m_layout.Rush ? Reachable(WithoutBlockers()) : m_reachable;
            m_overPaths = OverPaths();
            FindGroups();
            m_toArchitect = m_architect < 0 ? 0 : Nearest(m_architect);
            FindDetour();
            FindClosing();
            Move best;
            int bestScore = 0;
            for (size_t i = 0; i < cards.size(); ++i) {
                if (used[i]) continue;
                bool seen = false;                       // the same card twice gives the same answer
                for (size_t j = 0; j < i; ++j) seen = seen || (!used[j] && cards[j] == cards[i]);
                if (seen) continue;
                for (int c = 0; c < kCells; ++c) {
                    Why why = Why::NoPlace;
                    const int score = Score(cards[i], c, why);
                    if (i >= dealt && (why != Why::Chain || score < kGrows)) continue;
                    if (score > bestScore) {
                        bestScore = score;
                        best = { static_cast<int>(i), cards[i].Kind, c, why, cards[i].Open, i >= dealt, MakesLoop(cards[i], c) };
                    }
                }
            }
            if (best.Card < 0) break;
            used[static_cast<size_t>(best.Card)] = true;
            m_board[best.Where] = { best.Kind, 1, best.Open };
            if (best.Reason == Why::Close) OpenUp(best.Where);
            plan.Moves.push_back(best);
        }
        const int give = ToSacrifice(plan);
        for (size_t i = 0; i < dealt; ++i) {
            if (used[i] || cards[i].Kind != Room::Sacrifice || give < 0) continue;
            used[i] = true;
            plan.Moves.push_back({ static_cast<int>(i), Room::Sacrifice, give, Why::Sacrifice });
            break;                                       // one at a time: what hangs loose changes with it
        }
        for (size_t i = 0; i < dealt; ++i) {
            if (!used[i]) plan.Moves.push_back({ static_cast<int>(i), cards[i].Kind, -1, LeaveReason(cards[i].Kind), cards[i].Open });
        }
        Describe(plan);
        FindLoose(plan, held.Protect);
        return plan;
    }

    const Board& After() const { return m_board; }
    Room Wanted(int cell) const { return m_want[cell]; }
    int  Order(int cell) const { return m_order[cell]; }
    const Board& Target() const { return m_target; }      // the finished layout, with the tiers to reach

private:
    static constexpr int kNoWay = 99;
    static constexpr int kEnoughRooms = 6;
    static constexpr int kGrows = 2500;      // scores from here on join on to the snake
    static constexpr int kRoadFirst = 2700;  // the road comes before the line that is built beside it

    // The room to give up for a Sacrifice Room card, -1 for none. The Sacrificial Chamber can be raised
    // twice. The guide keeps the second one for the moment when the Architect is joined from E4 as well:
    // giving up F3 then moves the end of the snake, so that it can grow into the full one.
    int ToSacrifice(const Plan& plan) const {
        const int chamber = FindRoom(m_board, Room::Sacrificial);
        if (m_layout.Guide && chamber >= 0 && m_board[chamber].Tier >= 2) {
            const int old = Cell("F3"), now = Cell("E4");
            const bool both = FindArchitect(m_board) == kGoal && Joined(m_board, old, kGoal) && Joined(m_board, now, kGoal);
            return both && m_board[old].Kind != Room::Path && Reachable(m_board)[now] ? old : -1;
        }
        return plan.Spare.empty() ? -1 : plan.Spare.front();
    }

    // Before the Architect is killed, a spare room does most behind the end of a path that keeps him away
    // from a tile, or behind other bait: it falls first. The tiles of the road and of the line stay free.
    bool BaitsWell(Room room, int cell) const {
        return m_moving && m_layout.Guide && m_architect >= 0 && m_reachable[m_architect] && room != Room::Sacrificial && room != Room::Spymaster &&
               !m_road[cell] && !OfLine(m_want[cell]);
    }

    // By how much a room on the tile raises the chance that he lands on his. Worked out once per round.
    int ChanceGain(int cell) const {
        constexpr int kTries = 80;
        if (m_gain[cell] == kNoWay) {
            if (m_chanceNow < 0) m_chanceNow = ChanceToLand(m_board, m_goal, m_calm, m_locked, kTries);
            Board with = m_board;
            with[cell] = { Room::Path, 1 };
            m_gain[cell] = (std::min)(ChanceToLand(with, m_goal, m_calm, m_locked, kTries) - m_chanceNow, kNoWay - 1);
        }
        return m_gain[cell];
    }

    // Until the Architect is on his tile, one on it or around it would keep him away. After that, one on
    // its four sides would join him and give the snake a second way in.
    bool KeepClear(int cell) const {
        if (m_layout.Rush) return m_avoid >= 0 && Distance(cell, m_avoid) <= 1;
        if (m_goal < 0) return false;
        return m_moving ? Near(cell, m_goal) : Distance(cell, m_goal) <= 1;
    }

    int Score(const Card& card, int cell, Why& why) const {
        const Room room = card.Kind;
        if (room == Room::Royal && m_layout.Rush && cell == RoyalSpot()) { why = Why::RoyalSpot; return 5000; }
        if (room == Room::Empty || room == Room::Unknown || room == Room::Architect || room == Room::Restricted || room == Room::Sacrifice || room == Room::Royal) return 0;
        if (m_closing[cell] != 0) {
            // A path opens the wall of the path that it faces: seen in the game on Dec 29 2026.
            if (room != Room::Path || !Closes(card.Open, cell) || !(CanPlace(m_board, m_reachable, card, cell) || FacesPath(card.Open, cell))) return 0;
            why = Why::Close;
            return kRoadFirst + 300 + 2 * RoadRank(cell) + (ServesLine(cell, card.Open) ? 1 : 0);
        }
        if (!CanPlace(m_board, m_reachable, card, cell)) return 0;
        // Behind a tile that has to go it would keep that one there, since only loose ends fall.
        if (m_moving && !CanPlace(m_board, m_lasting, card, cell)) return 0;
        const bool loop = MakesLoop(card, cell);
        const bool plain = room != Room::Path || OnPaths(card, cell);

        if (m_want[cell] != Room::Empty && SameRoom(room, m_want[cell]) && Leads(room, card.Open, m_order[cell]) && !(m_moving && KeepClear(cell))) {
            const int at = m_order[cell];
            if (room != Room::Path && (!InTurn(at) || (OfLine(room) && !FromTop(at)))) return 0;
            why = Why::Chain;
            // Next to a piece of the chain that stands already, it makes that piece longer.
            const bool grows = ParentStands(at) || AnyChild(at, [&](int child) { return Stands(child); });
            if (loop && !grows) return 0;                // the road beside the snake falls later, so that loop opens again
            // The line along the edge starts at its far end: the road beside it falls from there, and what
            // the line has got by then stays.
            if (OfLine(room) && at <= LineEnd()) return (grows ? kGrows + kCells : 2000) + at;
            return (grows ? kGrows + kCells : 2000) - at;
        }
        if (cell == kDoor && m_detourWhy == Why::Door && m_detourStart == 0 && (room != Room::Path || (card.Open & kTop))) {
            why = Why::Door;
            if (m_avoid >= 0 && Distance(m_avoid, cell) == 1)      // a path there joins both at once
                return room != Room::Path ? 1500 : (card.Open & SideTo(cell, m_avoid)) ? 1700 : 1600;
            return room == Room::Path ? 1600 : 1700;     // any room will do there: keep the paths
        }
        if (KeepClear(cell)) return 0;
        // The last tile before the Architect or the chamber can be any room, which keeps the paths for elsewhere.
        if (m_layout.Rush && (m_detourWhy == Why::Reach || m_detourWhy == Why::Royal) && m_detourStart == 1 && m_detour[cell] == 1 && room != Room::Path) {
            why = m_detourWhy;
            return 1500;
        }

        if (room == Room::Path) {
            if (m_road[cell] && RoadHelps(cell)) {
                // Both ends open to the road make it go on; a shape that turns off it only fills the tile.
                const int along = RoadEnds(cell, card.Open);
                const bool leads = LeadsToLine(cell);
                if (along == 2 && (!loop || leads) && ServesLine(cell, card.Open)) {
                    why = Why::Road;
                    return (m_layout.Guide ? kRoadFirst : 1500) + (leads ? 200 : 0) + RoadRank(cell) + (card.Open == kAllSides ? 0 : 1);
                }
            }
        }
        if (room == Room::Path && !loop && PassesArchitect(cell, card.Open)) {
            why = Why::Road;
            return (m_layout.Guide ? kRoadFirst : 1500) + RoadRank(m_architect) + (card.Open == kAllSides ? 0 : 1);
        }
        if (room == Room::Path && OnDetour(cell, card.Open)) {
            why = m_detourWhy;
            return (why != Why::Road ? (m_layout.Guide ? kRoadFirst + 100 : 1600) : m_layout.Guide ? kRoadFirst + 200 : 1450) + (card.Open == kAllSides ? 1 : 0);
        }
        if (m_moving && m_architect >= 0 && !m_reachable[m_architect] && room == Room::Path &&
            Distance(cell, m_architect) < m_toArchitect && OpensTowards(cell, card.Open, m_architect)) {
            why = Why::Reach;
            return 1400 + 30 - Distance(cell, m_architect);
        }
        if (m_isClosing) {
            // The rest is bait, and none of it at the top, where it would stand in the way.
            if (Row(cell) < 4) return 0;
        } else if (room != Room::Path && !loop && BaitsWell(room, cell)) {
            const int gain = ChanceGain(cell);
            if (gain >= 0) { why = Why::Bait; return gain >= 2 ? 1100 + 5 * gain : 250 + gain; }
        }
        if (!plain) return 0;
        if (m_moving && !loop && !m_isClosing) {
            const int closes = Covers(cell);
            const bool rare = room == Room::Sacrificial || (room == Room::Spymaster);
            // A path on one of the snake's tiles is a loose end, which falls again once he has moved.
            if (room == Room::Path && m_want[cell] != Room::Empty && !m_road[cell] && closes > 0) {
                why = Why::Block;
                return 600 + 40 * closes;
            }
            if (!rare && m_want[cell] == Room::Empty && !m_road[cell]) {
                if (closes > 0) { why = Why::Block; return 1000 + 40 * closes; }
                const int gain = Approaches(cell);
                if (gain > 0) { why = Why::Block; return 800 + gain; }
            }
        }
        if (room == Room::Spymaster) {
            const Tile& mine = m_board[SpyCell()];
            if (mine.Kind != Room::Spymaster || mine.Tier != 2) return 0;
        }
        if (room == Room::Sacrificial) return 0;         // only one per temple: it belongs in the chain
        if (m_want[cell] != Room::Empty) return 0;       // a tile the snake needs
        if (m_road[cell] && RoadHelps(cell)) return 0;   // a tile the road needs
        if (m_layout.Rush && (m_route[cell] || cell == kDoor || SpareRooms() >= kEnoughRooms)) return 0;
        if (loop) return 0;
        if (!SafeBait(room, card.Open, cell)) return 0;
        why = room == Room::Spymaster ? Why::SpyFight : Why::Bait;
        // For Atziri it goes beside the far end of the way: there it keeps the end from being a loose one.
        if (m_layout.Rush) return 300 - 10 * Distance(cell, kDoor);
        // Bait belongs near the entrance on the left, away from the Architect and the snake's turns.
        const int away = std::abs(Col(cell) - Col(kEntrance)) + (kSize - 1 - Row(cell));
        return 300 - 10 * away + (Col(cell) < Col(kEntrance) ? 40 : 0);
    }

    bool Stands(int order) const {
        const Step& s = m_chain[static_cast<size_t>(order)];
        return SameRoom(m_board[s.Where].Kind, s.Want) && Leads(s.Want, m_board[s.Where].Open, order);
    }

    int Parent(int order) const { return m_layout.Parent[static_cast<size_t>(order)]; }
    int Where(int order) const { return m_chain[static_cast<size_t>(order)].Where; }

    bool ParentStands(int order) const {
        const int parent = Parent(order);
        return parent == Layout::kFromEntrance || (parent >= 0 && Stands(parent));
    }

    template <typename Test>
    bool AnyChild(int order, Test test) const {
        for (int i = order + 1; i < static_cast<int>(m_chain.size()); ++i) if (Parent(i) == order && test(i)) return true;
        return false;
    }

    // A path in the snake has to be open to the piece before it and the pieces after it.
    bool Leads(Room room, Sides open, int order) const {
        if (room != Room::Path) return true;
        const int here = Where(order), parent = Parent(order);
        if (parent != Layout::kLoose && !(open & SideTo(here, parent < 0 ? kEntrance : Where(parent)))) return false;
        if (m_layout.LeadsToGoal == order && !(open & SideTo(here, m_goal))) return false;
        return !AnyChild(order, [&](int child) { return !(open & SideTo(here, Where(child))); });
    }

    // Which tiles hang together: two tiles with the same number are joined in some way.
    void FindGroups() {
        m_group.fill(-1);
        for (int c = 0; c < kCells; ++c) {
            if (m_board[c].Kind == Room::Empty || m_group[c] >= 0) continue;
            std::vector<int> queue{ c };
            m_group[c] = c;
            for (size_t i = 0; i < queue.size(); ++i) {
                const int from = queue[i];
                for (const int n : Neighbours(from)) {
                    if (m_group[n] >= 0 || !Joined(m_board, from, n)) continue;
                    m_group[n] = c;
                    queue.push_back(n);
                }
            }
        }
    }

    // Whether a path there joins one that leads to the entrance over paths alone. A spare one behind a room
    // looks cut off beside the main way, which it doesn't join.
    bool OnPaths(const Card& card, int cell) const {
        for (const int n : Neighbours(cell)) {
            if (m_overPaths[n] && (card.Open & SideTo(cell, n)) && (m_board[n].Open & SideTo(n, cell))) return true;
        }
        return false;
    }

    std::array<bool, kCells> OverPaths() const {
        Board b = m_board;
        for (auto& tile : b) if (tile.Kind != Room::Path) tile = {};
        return Reachable(b);
    }

    // Whether a card would join two tiles there that hang together already. Every room of a loop can fall,
    // since the rest stays joined the other way around, so a loop unlocks the snake.
    bool MakesLoop(const Card& card, int cell) const {
        std::array<int, 4> met{};
        size_t count = 0;
        for (const int n : Neighbours(cell)) {
            if (!Linked(card.Kind, m_board[n].Kind) || !(card.Open & SideTo(cell, n)) || !(m_board[n].Open & SideTo(n, cell))) continue;
            if (std::find(met.begin(), met.begin() + count, m_group[n]) != met.begin() + count) return true;
            met[count++] = m_group[n];
        }
        return false;
    }

    // How many of the road's two directions this shape is open to on this tile.
    static int RoadEnds(int cell, Sides open) {
        const auto& road = Road();
        const size_t at = static_cast<size_t>(std::find(road.begin(), road.end(), cell) - road.begin());
        const int before = at > 0 ? road[at - 1] : kEntrance;
        return ((open & SideTo(cell, before)) ? 1 : 0) + (at + 1 >= road.size() || (open & SideTo(cell, road[at + 1])) ? 1 : 0);
    }

    // Whether the shape has an exit that leads closer to a tile.
    static bool OpensTowards(int cell, Sides open, int to) {
        for (const int n : Neighbours(cell)) if ((open & SideTo(cell, n)) && Distance(n, to) < Distance(cell, to)) return true;
        return false;
    }

    // A room of the user's layout may fit there and still not join: a Smithy, for one, takes a single
    // Golem Works, so a row of both needs a path beside it. This finds the shortest way for such a path:
    // the steps from each tile to the first room that waits for one.
    void FindDetour() {
        m_detour.fill(kNoWay);
        m_detourStart = kNoWay;
        m_detourWhy = Why::Road;
        m_route.fill(false);
        if (m_layout.Rush) { FindRush(); return; }
        if (BlocksRoad() && !m_reachable[m_architect]) {
            if (DetourTo({ m_architect }, true, m_reachable)) m_detourWhy = Why::Reach;
            return;
        }
        if (FindWayAround()) { m_detourWhy = Why::Around; return; }
        if (m_layout.Guide && !(LineWaits() >= 0 && RoadBlocked())) return;       // the guide has its road
        for (int i = 0; i < static_cast<int>(m_chain.size()); ++i) {
            const int to = Where(i);
            if (m_board[to].Kind != Room::Empty || (m_moving && KeepClear(to)) || !ParentStands(i)) continue;
            if (m_layout.Guide && !OnEdge(to)) continue;
            if (CanPlace(m_board, m_reachable, { m_want[to] }, to)) continue;
            // Rather over tiles that stay empty; else over later rooms' tiles, where it has to fall again.
            if (DetourTo({ to }, false, m_reachable) || DetourTo({ to }, true, m_reachable)) return;
        }
        m_detour.fill(kNoWay);
    }

    // Atziri takes two temples: kill the Architect for the Royal Access Chamber, then join it and her
    // door. Joined on its own the chamber would be lost for nothing, so the door comes first.
    void FindRush() {
        const int royal = FindRoom(m_board, Room::Royal);
        m_avoid = -1;
        if (royal < 0 && m_architect >= 0 && !m_reachable[m_architect]) {
            if (DetourTo({ m_architect }, true, m_reachable)) m_detourWhy = Why::Reach;
        } else if (!m_reachable[kDoor]) {
            m_detourWhy = Why::Door;
            if (royal >= 0 && !m_reachable[royal]) m_avoid = royal;
            if (!WayToDoor()) { m_avoid = -1; WayToDoor(); }
        } else if (royal >= 0 && !m_reachable[royal]) {
            if (DetourTo({ royal }, true, m_reachable)) m_detourWhy = Why::Royal;
        }
        Plan way;
        DescribeWayAround(way);
        for (const int c : way.AroundAt) m_route[c] = true;
    }

    // While the Architect stands on the road, the rest of it behind him, up to a tile that is joined, makes a
    // loop with the way he hangs on. No tile of a loop is loose, so it keeps covering the tiles he could
    // wrongly move to when he is killed. Once he has moved away the loop is open again.
    void FindClosing() {
        constexpr int kWorth = 25, kLonger = 4;
        m_closing.fill(0);
        m_isClosing = false;
        if (!m_moving || !m_layout.Guide || m_architect < 0 || !m_road[m_architect] || !m_reachable[m_architect]) return;
        Board without = m_board;
        without[m_architect] = {};
        const auto behind = Reachable(without);          // joined without him
        const auto& road = Road();
        const size_t start = static_cast<size_t>(std::find(road.begin(), road.end(), m_architect) - road.begin());
        std::array<Sides, kCells> needs{};
        Board with = m_board;
        int before = m_architect, best = -1, missing = 0;
        for (size_t i = start + 1; i < road.size(); ++i) {
            const int c = road[i];
            const bool stands = m_board[c].Kind != Room::Empty;
            if (KeepClear(c) || (stands && m_board[c].Kind != Room::Path)) break;
            if (needs[before] != 0) needs[before] |= SideTo(before, c);
            if (!stands) {
                ++missing;
                needs[c] = SideTo(c, before);
                with[c] = { Room::Path, 1 };
            }
            // It can end here where a tile beside the road is joined. A longer one covers more.
            Sides ends = 0;
            for (const int n : Neighbours(c)) if (behind[n] && std::find(road.begin() + static_cast<std::ptrdiff_t>(start), road.end(), n) == road.end()) ends |= SideTo(c, n);
            before = c;
            if (ends == 0 || missing == 0) continue;
            const int chance = ChanceToLand(with, m_goal, m_calm, m_locked, 150);
            if (chance < kWorth || chance < best + (best < 0 ? 0 : kLonger)) continue;
            best = chance;
            m_closing = needs;
            m_closingEnd = c;
            m_closingEnds = ends;
        }
        m_isClosing = best >= 0 && best > ChanceToLand(m_board, m_goal, m_calm, m_locked, 150);
        if (!m_isClosing) m_closing.fill(0);
    }

    // Whether a path of this shape would do on a tile of that loop.
    bool Closes(Sides open, int cell) const {
        const Sides needs = m_closing[cell];
        return (open & needs) == needs && (cell != m_closingEnd || (open & m_closingEnds));
    }

    bool FacesPath(Sides open, int cell) const {
        for (const int n : Neighbours(cell)) if ((open & SideTo(cell, n)) && m_reachable[n] && m_board[n].Kind == Room::Path) return true;
        return false;
    }

    // Opens the paths that a new one faces.
    void OpenUp(int cell) {
        for (const int n : Neighbours(cell)) {
            if (m_board[n].Kind == Room::Path && (m_board[cell].Open & SideTo(cell, n))) m_board[n].Open |= SideTo(n, cell);
        }
    }

    // As close to Atziri's door as it gets, off the way to it, and joined only once the door is.
    int RoyalSpot() const {
        int best = -1, bestAway = kNoWay;
        for (int c = 0; c < kCells; ++c) {
            if (m_board[c].Kind != Room::Empty || c == kDoor || m_route[c]) continue;
            if (CanPlace(m_board, m_reachable, { Room::Royal }, c) != m_reachable[kDoor]) continue;
            if (Distance(c, kDoor) < bestAway) { best = c; bestAway = Distance(c, kDoor); }
        }
        return best;
    }

    bool WayToDoor() {
        if (m_board[kDoor].Kind == Room::Empty && CanPlace(m_board, m_reachable, { Room::Path }, kDoor)) {
            m_detour.fill(kNoWay);
            m_detourFrom = m_reachable;
            m_detour[kDoor] = m_detourStart = 0;
            return true;
        }
        return DetourTo({ kDoor }, true, m_reachable);
    }

    // `from`: the tiles that a new path can hang on.
    bool DetourTo(std::vector<int> queue, bool overRooms, const std::array<bool, kCells>& from) {
        m_detour.fill(kNoWay);
        m_detourFrom = from;
        for (const int to : queue) m_detour[to] = 0;
        for (size_t q = 0; q < queue.size(); ++q) {
            for (const int n : Neighbours(queue[q])) {
                if (m_detour[n] != kNoWay || m_board[n].Kind != Room::Empty || KeepClear(n)) continue;
                if (m_want[n] != Room::Empty && m_want[n] != Room::Path && !overRooms) continue;
                if (!(m_board[queue[q]].Open & SideTo(queue[q], n))) continue;
                m_detour[n] = m_detour[queue[q]] + 1;
                if (CanPlace(m_board, from, { Room::Path }, n)) m_detourStart = (std::min)(m_detourStart, m_detour[n]);
                queue.push_back(n);
            }
        }
        return m_detourStart != kNoWay;
    }

    // The board without the tiles that have to go before the Architect can come.
    Board WithoutBlockers() const {
        Board b = m_board;
        for (int c = 0; c < kCells; ++c) if (Near(c, m_goal) && c != m_architect && c != kEntrance) b[c] = {};
        if (m_architect != m_goal) b[m_goal] = {};
        return b;
    }

    // A tile that has to go stays for good while the Architect hangs on it, since only loose ends fall.
    bool IsHeld() const {
        return m_moving && m_architect >= 0 && m_reachable[m_architect] && !Reachable(WithoutBlockers())[m_architect];
    }

    // The way past such tiles: from what is joined without them to what leads on to the Architect. The same
    // goes for a longer piece behind them, which would have to fall one by one before they do.
    bool FindWayAround() {
        constexpr size_t kPiece = 3;
        if (!m_moving) return false;
        const Board b = WithoutBlockers();
        std::vector<int> beyond;
        if (IsHeld()) {
            beyond.push_back(m_architect);
        } else {
            const auto lasting = Reachable(b);
            for (int c = 0; c < kCells; ++c) if (m_reachable[c] && !lasting[c] && b[c].Kind != Room::Empty) beyond.push_back(c);
            if (beyond.size() < kPiece) return false;
        }
        const bool held = beyond.size() == 1 && beyond.front() == m_architect;
        std::array<bool, kCells> seen{};
        for (const int c : beyond) seen[c] = true;
        for (size_t i = 0; i < beyond.size(); ++i) {
            for (const int n : Neighbours(beyond[i])) {
                if (seen[n] || !Joined(b, beyond[i], n)) continue;
                seen[n] = true;
                beyond.push_back(n);
            }
        }
        if (!DetourTo(beyond, true, Reachable(b))) return false;
        // A long way costs more than building that piece anew.
        constexpr int kLongest = 6;
        if (held || m_detourStart <= kLongest) return true;
        m_detour.fill(kNoWay);
        m_detourStart = kNoWay;
        return false;
    }

    bool OnDetour(int cell, Sides open) const {
        if (m_detourStart == kNoWay || m_detour[cell] != m_detourStart || !CanPlace(m_board, m_detourFrom, { Room::Path, open }, cell)) return false;
        if (m_layout.Guide && m_road[cell] && !ServesLine(cell, open)) return false;
        for (const int n : Neighbours(cell)) if ((open & SideTo(cell, n)) && LeadsOn(cell, n)) return true;
        return false;
    }

    // One step along the detour. The Architect's side of it has walls of its own.
    bool LeadsOn(int cell, int next) const {
        return m_detour[next] < m_detour[cell] && (m_detour[next] > 0 || (m_board[next].Open & SideTo(next, cell)));
    }

    // The rest of the way around, with the shape each path needs, for when no card in hand fits.
    void DescribeWayAround(Plan& plan) const {
        if (m_detourStart == kNoWay) return;
        const auto& from = m_detourFrom;
        int cell = -1, before = -1;
        for (int c = 0; c < kCells && cell < 0; ++c) {
            if (m_detour[c] != m_detourStart || !CanPlace(m_board, from, { Room::Path }, c)) continue;
            cell = c;
            for (const int n : Neighbours(c)) if (from[n] && m_board[n].Kind == Room::Path && (m_board[n].Open & SideTo(n, c))) before = n;
        }
        while (cell >= 0 && m_detour[cell] > 0) {
            int next = -1;
            for (const int n : Neighbours(cell)) if (next < 0 && LeadsOn(cell, n)) next = n;
            if (next < 0 || before < 0) return;
            plan.Around.push_back({ Room::Path, static_cast<Sides>(SideTo(cell, before) | SideTo(cell, next)) });
            plan.AroundAt.push_back(cell);
            before = cell;
            cell = next;
        }
        if (cell == kDoor && before >= 0 && m_board[kDoor].Kind == Room::Empty) {      // on to Atziri herself
            plan.Around.push_back({ Room::Path, static_cast<Sides>(SideTo(cell, before) | kTop |
                (m_avoid >= 0 && Distance(m_avoid, cell) == 1 ? SideTo(cell, m_avoid) : 0)) });
            plan.AroundAt.push_back(cell);
        }
    }

    // Whether the detour goes on from this path.
    bool LeadsToDetour(int cell) const {
        if (m_detourStart == kNoWay) return false;
        for (const int n : Neighbours(cell)) if (m_detour[n] == m_detourStart && (m_board[cell].Open & SideTo(cell, n))) return true;
        return false;
    }

    // Side rooms are lost first and so protect the way, but each one has to be cleared.
    int SpareRooms() const {
        int count = 0;
        for (int c = 0; c < kCells; ++c) count += Loose(c) && m_board[c].Kind != Room::Path && c != kDoor;
        return count;
    }

    int SpyCell() const {
        for (const auto& s : m_chain) if (s.Want == Room::Spymaster) return s.Where;
        return kEntrance;
    }

    static bool OnEdge(int cell) {
        return Col(cell) == 0 || Row(cell) == 0 || Col(cell) == kSize - 1 || Row(cell) == kSize - 1;
    }

    // A road tile is worth a card while an edge tile beside it still waits for its room, while it
    // leads on to such a tile, or while the Architect has to be kept off.
    bool RoadHelps(int cell) const {
        if (m_moving) return true;
        const auto& road = Road();
        const size_t from = static_cast<size_t>(std::find(road.begin(), road.end(), cell) - road.begin());
        const auto waits = [&](int c) {
            for (const int n : Neighbours(c)) {
                if (!OnEdge(n) || SameRoom(m_board[n].Kind, m_want[n])) continue;
                if (m_want[n] == Room::Golem || m_want[n] == Room::Smithy) return true;
            }
            return false;
        };
        for (size_t i = from; i < road.size(); ++i) if (waits(road[i])) return true;
        return false;
    }

    static bool OfLine(Room room) { return room == Room::Golem || room == Room::Smithy; }

    // The last step of the line of Smithies and Golem Works along the edge, -1 without one.
    int LineEnd() const {
        if (!m_layout.Guide) return -1;
        for (int i = static_cast<int>(m_chain.size()) - 1; i >= 0; --i) if (OfLine(m_chain[static_cast<size_t>(i)].Want)) return i;
        return -1;
    }

    // How much of that line stands, and how long it gets.
    std::pair<int, int> Line() const {
        int have = 0, all = 0;
        for (int i = LineEnd(); i >= 0; --i) if (OfLine(m_chain[static_cast<size_t>(i)].Want)) { ++all; have += Stands(i); }
        return { have, all };
    }

    // The line grows from its far end at the top, once the road is up there: a piece further down would
    // have to fall again before the road beside it can.
    bool FromTop(int order) const {
        const int end = LineEnd();
        return order > end || order >= end - 1 || Stands(order + 1);
    }

    // Whether it is this step's turn. The line along the edge comes first, with what leads to it: the rooms
    // further in would stand in the way of its road, and there is no way back to the edge later.
    bool InTurn(int order) const {
        const auto [have, all] = Line();
        if (have == all) return true;
        const int end = LineEnd();
        if (order <= end) return !m_road[Where(order)];
        // What comes right behind the far end keeps it from falling, so those rooms go on from there.
        for (int i = end; i <= order; ++i) {
            if (m_chain[static_cast<size_t>(i)].Want == Room::Sacrificial) return false;
            if (i < order && !Stands(i)) return false;
        }
        return true;
    }

    // Whether a path on the road would do for the line: it leads on, and to the Golem Works to come beside it.
    bool ServesLine(int cell, Sides open) const {
        const auto& road = Road();
        const auto at = std::find(road.begin(), road.end(), cell);
        if (at != road.end() && at + 1 != road.end() && !(open & SideTo(cell, *(at + 1)))) return false;
        for (const int n : Neighbours(cell)) {
            if (OnEdge(n) && m_want[n] == Room::Golem && m_board[n].Kind == Room::Empty && !(open & SideTo(cell, n))) return false;
        }
        return true;
    }

    // Where the line along the edge ends and only a path can carry it on, -1 for nowhere: a Smithy that has
    // its Golem Works takes no second one, unless that one stands beside a path as well.
    int LineWaits() const {
        for (int i = 0; i < static_cast<int>(m_chain.size()); ++i) {
            const int to = Where(i);
            if (OnEdge(to) && m_board[to].Kind == Room::Empty && ParentStands(i) && !CanPlace(m_board, m_reachable, { m_want[to] }, to)) return to;
        }
        return -1;
    }

    // Whether this tile of the road lies on the way to where the line waits.
    bool LeadsToLine(int cell) const {
        const int to = LineWaits();
        if (to < 0 || RoadBlocked()) return false;
        const auto& road = Road();
        const auto end = std::find_if(road.begin(), road.end(), [&](int c) { return Distance(c, to) == 1; });
        return end != road.end() && std::find(road.begin(), end + 1, cell) != end + 1;
    }

    // Whether a room stands on the road before the place it still has to reach.
    bool RoadBlocked() const {
        for (const int c : Road()) if (m_board[c].Kind != Room::Empty && m_board[c].Kind != Room::Path && RoadHelps(c)) return true;
        return false;
    }

    // Where the Architect stands on a corner of the road, it goes on over the tile on the inner side of it.
    // On a corner the road could go around him, but not over a tile that has to stay clear.
    bool BlocksRoad() const {
        if (!m_moving || !m_layout.Guide || m_architect < 0 || !m_road[m_architect]) return false;
        const auto& road = Road();
        const auto at = std::find(road.begin(), road.end(), m_architect);
        if (at == road.begin() || at + 1 == road.end()) return false;
        for (const int n : Neighbours(*(at - 1))) if (n != m_architect && !m_road[n] && !KeepClear(n) && Distance(n, *(at + 1)) == 1) return false;
        return true;
    }

    bool PassesArchitect(int cell, Sides open) const {
        if (!m_moving || m_architect < 0 || !m_road[m_architect] || m_road[cell]) return false;
        const auto& road = Road();
        const auto at = std::find(road.begin(), road.end(), m_architect);
        if (at == road.begin() || at + 1 == road.end()) return false;
        const int before = *(at - 1), next = *(at + 1);
        return Distance(cell, before) == 1 && Distance(cell, next) == 1 && m_reachable[before] &&
               (m_board[next].Kind == Room::Empty || !m_reachable[next]) && (open & SideTo(cell, before)) && (open & SideTo(cell, next));
    }

    static int RoadRank(int cell) {
        const auto& road = Road();
        return static_cast<int>(road.end() - std::find(road.begin(), road.end(), cell));
    }

    static int Distance(int a, int b) { return std::abs(Col(a) - Col(b)) + std::abs(Row(a) - Row(b)); }

    // Steps from the nearest tile joined to the entrance.
    int Nearest(int to) const {
        int nearest = 99;
        for (int c = 0; c < kCells; ++c) if (m_reachable[c]) nearest = (std::min)(nearest, Distance(c, to));
        return nearest;
    }

    int Covers(int cell) const {
        Board after = m_board;
        const auto open = [&](const Board& b) {
            const auto spots = ArchitectSpots(b);
            return static_cast<int>(std::count_if(spots.begin(), spots.end(), [&](int c) { return c != m_goal; }));
        };
        const int before = open(after);
        after[cell] = { Room::Path, 1 };
        return before - open(after);
    }

    // Brings the tiles closer to a free spot of his that nothing touches yet.
    int Approaches(int cell) const {
        const auto spots = ArchitectSpots(m_board);
        int gain = 0;
        for (const int spot : spots) {
            if (spot == m_goal) continue;
            if (Distance(cell, spot) < Nearest(spot)) gain = (std::max)(gain, 30 - Distance(cell, spot));
        }
        return gain;
    }

    // Bait may hang on the snake or on other bait, but must not open a second way through it: then the
    // snake could be cut in the middle.
    bool SafeBait(Room room, Sides open, int cell) const {
        for (const int n : Neighbours(cell)) {
            // Two Thaumaturges make an Alchemy Lab tier 3, and a tier 3 lab can't be passed without losing it.
            if (room == Room::Thaumaturge && m_want[n] == Room::Alchemy) return false;
            // An Architect joined from another side is no longer locked.
            if (m_board[n].Kind == Room::Architect && !m_moving) return false;
        }
        Board b = Finished();
        const int before = WeakLinks(b);
        b[cell] = { room, 1, open };
        return WeakLinks(b) <= before;
    }

    // The board with the whole snake on it, without the road, which goes away on its own.
    Board Finished() const {
        Board b = m_board;
        for (int c = 0; c < kCells; ++c) if (m_road[c] && b[c].Kind == Room::Path && m_want[c] != Room::Path) b[c] = {};
        for (const auto& s : m_chain) b[s.Where] = { s.Want, 1 };
        if (!m_moving && m_goal >= 0) b[m_goal] = { Room::Architect, 1 };
        return b;
    }

    // Links of the snake that have another way around them.
    int WeakLinks(const Board& b) const {
        int weak = 0;
        for (int i = 0; i < static_cast<int>(m_chain.size()); ++i) {
            const int parent = Parent(i);
            if (parent != Layout::kLoose && JoinedWithout(b, parent < 0 ? kEntrance : Where(parent), Where(i))) ++weak;
        }
        if (!m_moving && m_layout.LeadsToGoal >= 0 && JoinedWithout(b, Where(m_layout.LeadsToGoal), m_goal)) ++weak;
        return weak;
    }

    static bool JoinedWithout(const Board& b, int from, int to) {
        std::array<bool, kCells> seen{};
        std::array<int, kCells> queue{};
        int size = 0;
        queue[static_cast<size_t>(size++)] = from;
        seen[from] = true;
        for (int i = 0; i < size; ++i) {
            const int c = queue[static_cast<size_t>(i)];
            for (const int n : Neighbours(c)) {
                if (seen[n] || (c == from && n == to) || !Joined(b, c, n)) continue;
                if (n == to) return true;
                seen[n] = true;
                queue[static_cast<size_t>(size++)] = n;
            }
        }
        return false;
    }

    Why LeaveReason(Room room) const {
        if (room == Room::Sacrifice && m_layout.Guide) {
            const int chamber = FindRoom(m_board, Room::Sacrificial);
            if (chamber >= 0 && m_board[chamber].Tier == 2) return Why::KeepSacrifice;
        }
        const auto waits = [&] {
            for (int i = 0; i < static_cast<int>(m_chain.size()); ++i) {
                if (SameRoom(room, m_chain[static_cast<size_t>(i)].Want) && m_board[Where(i)].Kind == Room::Empty && !InTurn(i)) return true;
            }
            return false;
        };
        if (OfLine(room) && m_layout.Guide && Line().first < Line().second) return Why::AfterRoad;
        if (room != Room::Path && room != Room::Spymaster && waits()) return Why::Later;
        if (m_layout.Rush && room != Room::Path && SpareRooms() >= kEnoughRooms) return Why::Enough;
        if (room != Room::Spymaster) return Why::NoPlace;
        const Tile& mine = m_board[SpyCell()];
        if (mine.Kind != Room::Spymaster) return Why::NoPlace;
        return mine.Tier >= 3 ? Why::SpyDone : Why::KeepSpy;
    }

    // Closing the temple takes rooms that hang loose: those whose loss cuts nothing else off.
    bool Loose(int cell) const {
        const Room kind = m_board[cell].Kind;
        if (kind == Room::Empty || kind == Room::Architect || kind == Room::Restricted || kind == Room::Royal || cell == kEntrance) return false;
        return !m_reachable[cell] || !CutsOff(cell);
    }

    bool InPlace(int cell) const { return m_want[cell] != Room::Empty && Stands(m_order[cell]); }

    // On the only way to the Architect that will be left once the tiles in the way are gone.
    bool HoldsArchitect(int cell) const {
        if (!m_moving || m_architect < 0 || Near(cell, m_goal)) return false;
        Board b = WithoutBlockers();
        if (!Reachable(b)[m_architect]) return false;
        b[cell] = {};
        return !Reachable(b)[m_architect];
    }

    void FindSpare(Plan& plan) {
        m_reachable = Reachable(m_board);
        m_toArchitect = m_architect < 0 ? 0 : Nearest(m_architect);
        FindDetour();
        const auto inTheWay = [&](int c) { return m_moving ? Near(c, m_goal) : m_want[c] != Room::Empty || KeepClear(c); };
        for (int c = 0; c < kCells; ++c) {
            if (!Loose(c)) continue;
            // The road's end, and the way to the Architect as far as it goes.
            const bool road = m_board[c].Kind == Room::Path && m_road[c] && RoadHelps(c);
            const bool way = m_moving && m_architect >= 0 && m_reachable[c] && !m_reachable[m_architect] && Distance(c, m_architect) == m_toArchitect;
            (InPlace(c) || HoldsArchitect(c) || (m_board[c].Kind == Room::Path && LeadsToDetour(c)) || (m_layout.Rush && c == kDoor) || ((road || way) && !inTheWay(c)) ? plan.AtRisk : plan.Spare).push_back(c);
        }
        // First what stands in the way, then paths, then the lowest tier.
        const auto worth = [&](int c) { return inTheWay(c) ? 0 : m_board[c].Kind == Room::Path ? 1 : 1 + m_board[c].Tier; };
        std::stable_sort(plan.Spare.begin(), plan.Spare.end(), [&](int a, int b) { return worth(a) < worth(b); });
    }

    // After the cards. The snake's far end is loose until it reaches the Architect, so that is what a
    // medallion protects.
    void FindLoose(Plan& plan, int medallions) const {
        for (int c = 0; c < kCells; ++c) {
            if (!m_reachable[c] || !Loose(c)) continue;
            if (InPlace(c)) plan.LooseSnake.push_back(c);
            else ++plan.LooseBait;
        }
        if ((plan.Now == Phase::KillArchitect || plan.Now == Phase::MoveArchitect) && !plan.OnRoad && !plan.Closing) FindLocks(plan, medallions);
        if ((plan.Now == Phase::TakeRoyal || plan.Now == Phase::KillAtziri) && medallions > 0) ProtectEnd(plan);
        if (plan.Now != Phase::BuildSnake) return;
        // The longer the piece of the snake behind it, the more there is to lose.
        plan.Protect = plan.LooseSnake;
        std::sort(plan.Protect.begin(), plan.Protect.end(), [&](int a, int b) { return StandsBefore(a) > StandsBefore(b); });
        std::erase_if(plan.Protect, [&](int c) { return StandsBefore(c) < 3; });
        if (plan.Protect.size() > static_cast<size_t>(medallions)) plan.Protect.resize(static_cast<size_t>(medallions));
    }

    // The end of the way nearest to Atziri, if it hangs loose once a boss is dead and the chamber gone.
    void ProtectEnd(Plan& plan) const {
        Board b = m_board;
        if (const int royal = FindRoom(b, Room::Royal); royal >= 0 && m_reachable[royal]) b[royal] = {};
        int end = -1;
        for (const int c : LooseTiles(b)) {
            if (Row(c) < 4 && m_reachable[c] && (c == kDoor || b[c].Kind == Room::Path) && (end < 0 || Distance(c, kDoor) < Distance(end, kDoor))) end = c;
        }
        if (end >= 0) plan.Protect.push_back(end);
    }

    // The rooms that keep the Architect's other spots closed when they can't fall. A medallion is only
    // worth it for a good chance.
    void FindLocks(Plan& plan, int medallions) const {
        constexpr int kGain = 8, kGood = 25, kSure = 47;
        if (!plan.ArchitectReachable || !plan.MustFall.empty()) return;
        std::vector<int> locks = m_locked;
        int chance = plan.Chance;
        for (int n = (std::min)(medallions, 2); n > 0 && chance < kSure; --n) {
            int best = -1, reached = chance + kGain - 1;
            for (int c = 0; c < kCells; ++c) {
                const Room kind = m_board[c].Kind;
                if (kind == Room::Empty || kind == Room::Path || kind == Room::Architect || kind == Room::Restricted || kind == Room::Royal) continue;
                if (std::find(locks.begin(), locks.end(), c) != locks.end()) continue;
                locks.push_back(c);
                const int with = ChanceToLand(m_board, m_goal, m_calm, locks);
                locks.pop_back();
                if (with > reached) { reached = with; best = c; }
            }
            if (best < 0) break;
            locks.push_back(best);
            chance = reached;
        }
        if (locks.size() == m_locked.size() || chance < kGood) return;
        plan.Protect.assign(locks.begin() + static_cast<std::ptrdiff_t>(m_locked.size()), locks.end());
        plan.LockChance = chance;
    }

    int StandsBefore(int cell) const {
        int count = 0;
        for (int i = Parent(m_order[cell]); i >= 0 && Stands(i); i = Parent(i)) ++count;
        return count;
    }

    bool CutsOff(int cell) const {
        Board without = m_board;
        without[cell] = {};
        const auto still = Reachable(without);
        for (int c = 0; c < kCells; ++c) if (c != cell && m_reachable[c] && !still[c]) return true;
        return false;
    }

    void Describe(Plan& plan) {
        m_reachable = Reachable(m_board);
        plan.LostOnClosing = RoomsLost(RoomCount(m_board), kLostOnClosing, m_calm);
        plan.LostWithBoss = RoomsLost(RoomCount(m_board), kLostWithBoss, m_calm);
        plan.ChainSize = static_cast<int>(m_chain.size());
        for (int i = 0; i < plan.ChainSize; ++i) plan.ChainDone += Stands(i);
        std::tie(plan.LineDone, plan.LineSize) = Line();
        for (int c = 0; c < kCells; ++c) {
            const Room kind = m_board[c].Kind;
            if (kind == Room::Empty || kind == Room::Architect || c == kEntrance) continue;
            if (InPlace(c)) continue;
            if (m_moving ? Near(c, m_goal) : (m_want[c] != Room::Empty || KeepClear(c))) plan.MustFall.push_back(c);
            if (m_reachable[c]) ++plan.BaitCount;
        }
        if (plan.Architect < 0) return;
        plan.ArchitectReachable = m_reachable[plan.Architect];
        if (m_layout.Rush) {
            const int royal = FindRoom(m_board, Room::Royal);
            const bool door = m_reachable[kDoor], joined = royal >= 0 && m_reachable[royal];
            plan.Exposed = joined && !door;
            plan.Now = royal < 0 ? (plan.ArchitectReachable ? Phase::TakeRoyal : Phase::ReachArchitect)
                     : !door ? Phase::ReachDoor : joined ? Phase::KillAtziri : Phase::ReachRoyal;
            FindDetour();
            DescribeWayAround(plan);
            return;
        }
        if (!m_moving) {
            const bool done = plan.ChainDone == plan.ChainSize;
            plan.Now = done ? Phase::SnakeDone : Phase::BuildSnake;
            return;
        }
        for (const int c : ArchitectSpots(m_board)) if (c != m_goal) plan.OpenSpots.push_back(c);
        const bool ready = plan.OpenSpots.empty() && plan.MustFall.empty();
        plan.Now = ready ? Phase::KillArchitect : Phase::MoveArchitect;
        plan.OnRoad = BlocksRoad();
        plan.Held = IsHeld();
        plan.Chance = ChanceToLand(m_board, m_goal, m_calm, m_locked);
        plan.Locked = m_locked;
        FindDetour();
        if (m_detourWhy == Why::Around || m_detourWhy == Why::Reach) DescribeWayAround(plan);
        FindClosing();
        if (!m_isClosing || !plan.Around.empty()) return;
        plan.Closing = true;
        for (const int c : Road()) {
            if (m_closing[c] == 0) continue;
            Sides open = m_closing[c];
            if (c == m_closingEnd) open |= m_closingEnds;
            // A Golem Works on the edge joins the path beside it, and the first path needs one to start from.
            for (const int n : Neighbours(c)) {
                if ((OnEdge(n) && m_want[n] == Room::Golem && m_board[n].Kind == Room::Empty) || (m_reachable[n] && m_board[n].Kind == Room::Path)) open |= SideTo(c, n);
            }
            plan.Around.push_back({ Room::Path, open });
            plan.AroundAt.push_back(c);
        }
    }

    Board                    m_board;
    Layout                   m_layout;
    const std::vector<Step>& m_chain;
    int                      m_goal = -1;
    std::array<Room, kCells> m_want{};
    Board                    m_target{};
    std::array<int, kCells>  m_group{};
    std::array<int, kCells>  m_order{};
    std::array<bool, kCells> m_road{};
    std::array<bool, kCells> m_reachable{};
    std::array<bool, kCells> m_overPaths{};              // reachable over paths alone
    std::array<bool, kCells> m_lasting{};                // reachable once the tiles in the Architect's way are gone
    std::array<int, kCells>  m_detour{};
    int                      m_detourStart = kNoWay;
    std::array<bool, kCells> m_detourFrom{};             // what the detour can start from
    Why                      m_detourWhy = Why::Road;    // what the detour is for
    std::array<bool, kCells> m_route{};                  // the tiles still to fill on it, for Goal::Atziri
    std::array<Sides, kCells> m_closing{};               // the sides a path needs there, see FindClosing
    int                      m_closingEnd = -1;
    Sides                    m_closingEnds = 0;          // there one of these is enough
    bool                     m_isClosing = false;
    int                      m_avoid = -1;               // a room that must not be joined yet
    int                      m_calm = 0;
    std::vector<int>         m_locked;
    mutable std::array<int, kCells> m_gain{};            // see ChanceGain
    mutable int              m_chanceNow = -1;
    int                      m_architect = -1;
    int                      m_toArchitect = 0;
    bool                     m_moving = true;
};

} // namespace Temple
