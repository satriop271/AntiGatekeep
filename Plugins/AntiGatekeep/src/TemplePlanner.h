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
#include <string>
#include <utility>
#include <vector>

namespace Temple {

enum class Room : uint8_t {
    Empty, Path, Garrison, Commander, Armoury, Smithy, Generator, Spymaster, Legion, Synthflesh,
    Surgeon, Transcendent, Alchemy, Thaumaturge, Golem, Corruption, Sacrificial, Vault,
    Architect, Restricted, Unknown, Count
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
inline constexpr int kGoal     = Cell("F4");   // where the Architect has to stand

inline std::vector<int> Neighbours(int cell) {
    std::vector<int> out;
    if (Row(cell) > 0)         out.push_back(cell - kSize);
    if (Col(cell) < kSize - 1) out.push_back(cell + 1);
    if (Row(cell) < kSize - 1) out.push_back(cell + kSize);
    if (Col(cell) > 0)         out.push_back(cell - 1);
    return out;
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
    if (a == Room::Architect || b == Room::Architect) return true;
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
           (target == Room::Legion && source == Room::Spymaster);
}

// A Garrison beside a Spymaster turns into a Legion Barracks, so either stands for the other.
inline bool SameRoom(Room have, Room want) {
    const auto plain = [](Room r) { return r == Room::Legion ? Room::Garrison : r; };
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
    if (room == Room::Spymaster) {
        for (const int n : around) {
            if (board[n].Kind != Room::Garrison) continue;
            for (const int m : Neighbours(n)) if (board[m].Kind == Room::Commander) return false;
        }
    }
    for (const int n : around) {
        const Room other = board[n].Kind;
        if (!reachable[n] || !(card.Open & SideTo(cell, n)) || !(board[n].Open & SideTo(n, cell))) continue;
        if (other == Room::Path) return true;
        if (room == Room::Path || room == Room::Generator || other == Room::Architect || !Linked(room, other)) continue;
        if (TakesOnlyOne(other, room)) {
            const auto beside = Neighbours(n);
            if (std::any_of(beside.begin(), beside.end(), [&](int m) { return board[m].Kind == room; })) continue;
        }
        return true;
    }
    return false;
}

enum class Goal : int { Lock = 0, Full = 1 };

struct Step {
    int  Where;
    Room Want;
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

inline int FindArchitect(const Board& board) {
    for (int c = 0; c < kCells; ++c) if (board[c].Kind == Room::Architect) return c;
    return -1;
}

// The tiles he could move to: rows 1 to 4, nothing on them and nothing beside them. His own room
// leaves with him, so it doesn't count as something beside a tile.
inline std::vector<int> ArchitectSpots(const Board& board) {
    std::vector<int> out;
    const auto free = [&](int c) { return board[c].Kind == Room::Empty || board[c].Kind == Room::Architect; };
    for (int c = 0; c < 4 * kSize; ++c) {
        if (board[c].Kind != Room::Empty) continue;
        const auto around = Neighbours(c);
        if (std::all_of(around.begin(), around.end(), free)) out.push_back(c);
    }
    return out;
}

enum class Why : uint8_t {
    Chain,          // its place in the snake
    Road,           // the road along the edge
    Reach,          // leads to the Architect, who has to be fought to make him move
    Block,          // takes a free spot away from the Architect
    Bait,           // to be lost instead of the snake
    SpyFight,       // loses against the snake's Spymaster, which goes up a tier
    NoPlace,        // no tile helps: leave the card
    KeepSpy,        // would fight the snake's Spymaster while that is still tier 1
    SpyDone,        // the snake's Spymaster is tier 3 already
};

struct Move {
    int  Card  = -1;                // index into the cards handed in
    Room Kind  = Room::Empty;
    int  Where = -1;                // -1: don't place it
    Why  Reason = Why::NoPlace;
    Sides Open = kAllSides;         // the path's shape
    bool Medallion = false;         // the room comes from a medallion, not from a card
};

// The medallions held that the plan can use.
struct Medallions {
    std::vector<Room> Rooms;        // each adds this room (Uromoti's)
    int               Protect = 0;  // each keeps one room from falling once (Juatalotli's)
    bool operator==(const Medallions&) const = default;
};

enum class Phase : uint8_t { FindArchitect, MoveArchitect, KillArchitect, BuildSnake, SnakeDone };

struct Plan {
    Phase             Now = Phase::FindArchitect;
    int               Architect = -1;
    bool              ArchitectReachable = false;
    std::vector<int>  OpenSpots;    // free spots of his besides F4, after the moves
    std::vector<int>  MustFall;     // tiles that have to go before he can stand on F4, or before the snake fits
    std::vector<Move> Moves;        // in the order to place them, then the cards to leave
    int               ChainDone = 0;
    int               ChainSize = 0;
    int               BaitCount = 0;
    std::vector<int>  LooseSnake;   // pieces of the snake that can fall when the temple closes
    int               LooseBait = 0;    // spare tiles that can fall instead
    std::vector<int>  Protect;      // the rooms to use the protecting medallions on
};

class Planner {
public:
    Planner(const Board& board, Goal goal) : m_board(board), m_chain(Chain(goal)) {
        m_want.fill(Room::Empty);
        m_order.fill(-1);
        for (size_t i = 0; i < m_chain.size(); ++i) {
            m_want[m_chain[i].Where] = m_chain[i].Want;
            m_order[m_chain[i].Where] = static_cast<int>(i);
        }
        m_road.fill(false);
        for (const int c : Road()) m_road[c] = true;
    }

    // Rooms from medallions are used like cards, but only where they make the snake longer: they are
    // kept otherwise. Their numbers in Move::Card go on after the cards'.
    Plan Run(std::vector<Card> cards, const Medallions& held = {}) {
        const size_t dealt = cards.size();
        for (const Room room : held.Rooms) cards.push_back({ room });
        Plan plan;
        plan.Architect = FindArchitect(m_board);
        m_moving = plan.Architect != kGoal;
        m_architect = plan.Architect;

        std::vector<bool> used(cards.size(), false);
        for (size_t round = 0; round < cards.size(); ++round) {
            m_reachable = Reachable(m_board);
            m_toArchitect = m_architect < 0 ? 0 : Nearest(m_architect);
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
                        best = { static_cast<int>(i), cards[i].Kind, c, why, cards[i].Open, i >= dealt };
                    }
                }
            }
            if (best.Card < 0) break;
            used[static_cast<size_t>(best.Card)] = true;
            m_board[best.Where] = { best.Kind, 1, best.Open };
            plan.Moves.push_back(best);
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

private:
    static constexpr int kGrows = 2500;      // scores from here on join on to the snake

    // F4 and everything around it stays clear until he is there; after that only his four sides, where
    // any tile would join him and give the snake a second way in.
    bool KeepClear(int cell) const {
        const int dx = std::abs(Col(cell) - Col(kGoal)), dy = std::abs(Row(cell) - Row(kGoal));
        if (m_moving) return dx <= 1 && dy <= 1;
        return dx + dy <= 1;
    }

    int Score(const Card& card, int cell, Why& why) const {
        const Room room = card.Kind;
        if (room == Room::Empty || room == Room::Unknown || room == Room::Architect || room == Room::Restricted) return 0;
        if (!CanPlace(m_board, m_reachable, card, cell)) return 0;

        if (m_want[cell] != Room::Empty && SameRoom(room, m_want[cell]) && Leads(room, card.Open, m_order[cell]) && !(m_moving && KeepClear(cell))) {
            why = Why::Chain;
            const int at = m_order[cell];
            // Next to a piece of the chain that stands already, it makes that piece longer.
            const bool grows = (at > 0 && Stands(at - 1)) || at == 0 || (at + 1 < static_cast<int>(m_chain.size()) && Stands(at + 1));
            return (grows ? kGrows + kCells : 2000) - at;
        }
        if (KeepClear(cell)) return 0;

        if (room == Room::Path) {
            if (m_road[cell] && RoadHelps(cell)) {
                // Both ends open to the road make it go on; a shape that turns off it only fills the tile.
                const int along = RoadEnds(cell, card.Open);
                if (along == 2) { why = Why::Road; return 1500 + RoadRank(cell) + (card.Open == kAllSides ? 0 : 1); }
            }
        }
        if (m_moving && m_architect >= 0 && !m_reachable[m_architect] && room == Room::Path &&
            Distance(cell, m_architect) < m_toArchitect && OpensTowards(cell, card.Open, m_architect)) {
            why = Why::Reach;
            return 1400 + 30 - Distance(cell, m_architect);
        }
        if (m_moving) {
            const int closes = Closes(cell);
            const bool rare = room == Room::Sacrificial || (room == Room::Spymaster);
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
        if (!SafeBait(room, card.Open, cell)) return 0;
        why = room == Room::Spymaster ? Why::SpyFight : Why::Bait;
        // Bait belongs near the entrance on the left, away from the Architect and the snake's turns.
        const int away = std::abs(Col(cell) - Col(kEntrance)) + (kSize - 1 - Row(cell));
        return 300 - 10 * away + (Col(cell) < Col(kEntrance) ? 40 : 0);
    }

    bool Stands(int order) const {
        const Step& s = m_chain[static_cast<size_t>(order)];
        return SameRoom(m_board[s.Where].Kind, s.Want) && Leads(s.Want, m_board[s.Where].Open, order);
    }

    // A path in the snake has to be open to the piece before it and the piece after it.
    bool Leads(Room room, Sides open, int order) const {
        if (room != Room::Path) return true;
        const int here = m_chain[static_cast<size_t>(order)].Where;
        const int before = order > 0 ? m_chain[static_cast<size_t>(order) - 1].Where : kEntrance;
        const int after = order + 1 < static_cast<int>(m_chain.size()) ? m_chain[static_cast<size_t>(order) + 1].Where : kGoal;
        return (open & SideTo(here, before)) && (open & SideTo(here, after));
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

    int Closes(int cell) const {
        Board after = m_board;
        const auto open = [](const Board& b) {
            const auto spots = ArchitectSpots(b);
            return static_cast<int>(std::count_if(spots.begin(), spots.end(), [](int c) { return c != kGoal; }));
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
            if (spot == kGoal) continue;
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
        for (const int c : Road()) if (b[c].Kind == Room::Path && m_want[c] != Room::Path) b[c] = {};
        for (const auto& s : m_chain) b[s.Where] = { s.Want, 1 };
        if (!m_moving) b[kGoal] = { Room::Architect, 1 };
        return b;
    }

    // Links of the snake that have another way around them.
    int WeakLinks(const Board& b) const {
        int weak = 0;
        int previous = kEntrance;
        for (const auto& s : m_chain) {
            if (JoinedWithout(b, previous, s.Where)) ++weak;
            previous = s.Where;
        }
        if (!m_moving && JoinedWithout(b, previous, kGoal)) ++weak;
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
        if (room != Room::Spymaster) return Why::NoPlace;
        const Tile& mine = m_board[SpyCell()];
        if (mine.Kind != Room::Spymaster) return Why::NoPlace;
        return mine.Tier >= 3 ? Why::SpyDone : Why::KeepSpy;
    }

    // Closing the temple takes rooms that hang loose: those whose loss cuts nothing else off. The
    // snake's far end is one until it reaches the Architect, so that is what a medallion protects.
    void FindLoose(Plan& plan, int medallions) const {
        for (int c = 0; c < kCells; ++c) {
            if (!m_reachable[c] || c == kEntrance || m_board[c].Kind == Room::Architect || CutsOff(c)) continue;
            if (m_want[c] != Room::Empty && Stands(m_order[c])) plan.LooseSnake.push_back(c);
            else ++plan.LooseBait;
        }
        if (plan.Now != Phase::BuildSnake) return;
        // The longer the piece of the snake behind it, the more there is to lose.
        plan.Protect = plan.LooseSnake;
        std::sort(plan.Protect.begin(), plan.Protect.end(), [&](int a, int b) { return StandsBefore(a) > StandsBefore(b); });
        std::erase_if(plan.Protect, [&](int c) { return StandsBefore(c) < 3; });
        if (plan.Protect.size() > static_cast<size_t>(medallions)) plan.Protect.resize(static_cast<size_t>(medallions));
    }

    int StandsBefore(int cell) const {
        int count = 0;
        for (int i = m_order[cell] - 1; i >= 0 && Stands(i); --i) ++count;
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
        plan.ChainSize = static_cast<int>(m_chain.size());
        for (int i = 0; i < plan.ChainSize; ++i) plan.ChainDone += Stands(i);
        for (int c = 0; c < kCells; ++c) {
            const Room kind = m_board[c].Kind;
            if (kind == Room::Empty || kind == Room::Architect || c == kEntrance) continue;
            const bool inChain = m_want[c] != Room::Empty && Stands(m_order[c]);
            if (inChain) continue;
            if (m_moving ? Distance(c, kGoal) <= 1 : (m_want[c] != Room::Empty || KeepClear(c))) plan.MustFall.push_back(c);
            if (m_reachable[c]) ++plan.BaitCount;
        }
        if (plan.Architect < 0) return;
        plan.ArchitectReachable = m_reachable[plan.Architect];
        if (!m_moving) {
            const bool done = plan.ChainDone == plan.ChainSize;
            plan.Now = done ? Phase::SnakeDone : Phase::BuildSnake;
            return;
        }
        for (const int c : ArchitectSpots(m_board)) if (c != kGoal) plan.OpenSpots.push_back(c);
        const bool ready = plan.OpenSpots.empty() && plan.MustFall.empty();
        plan.Now = ready ? Phase::KillArchitect : Phase::MoveArchitect;
    }

    Board                    m_board;
    const std::vector<Step>& m_chain;
    std::array<Room, kCells> m_want{};
    std::array<int, kCells>  m_order{};
    std::array<bool, kCells> m_road{};
    std::array<bool, kCells> m_reachable{};
    int                      m_architect = -1;
    int                      m_toArchitect = 0;
    bool                     m_moving = true;
};

} // namespace Temple
