// File: Plugins/AntiGatekeep/src/ExpeditionPlanner.h
//
// Route solver for an Expedition's explosives. It knows nothing of the game or the SDK: the plugin
// hands it targets with weights and it answers with the points to place explosives at.
//
// The order of the explosives matters. A Remnant's glowing rune (the one in the gold border) is
// passed on to everything a later explosive unearths, so it is worth more the earlier it is hit.
// The search is a beam search over a fixed set of points; Step() does a slice of it, so that a
// frame never waits for a whole route.

#pragma once

#include <algorithm>
#include <bit>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ExpPlan {

// Rows of the game's Expedition2Runes table.
inline constexpr const char* kRunes[] = {
    "Fire", "Cold", "Lightning", "Tempest", "Momentum", "Bloodletting", "Stone", "Adaptive", "Arcane",
    "Toxic", "Electrocuting", "Protective", "Cyclonic", "Vision", "Tidal", "Rebirth", "Prismatic", "Gasp",
    "Moon", "Celestial", "Opulent", "Rage", "Wisdom", "Sky", "Earth", "Life", "Bond", "Ward", "Soul",
    "Death", "Oath", "Time", "Power", "Bait",
};
inline constexpr int kRuneCount = static_cast<int>(sizeof(kRunes) / sizeof(kRunes[0]));
inline constexpr int kFirstRareRune = 23;
inline constexpr int kLastRareRune  = 32;
inline constexpr int kOpulentRune   = 20;

// The row of a rune by name, -1 when unknown. Texts vary a little ("Opulence" for "Opulent"), so
// four equal letters are enough; no two rows share their first four.
inline int RuneIndex(std::string_view name) {
    auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    while (!name.empty() && name.front() == ' ') name.remove_prefix(1);
    while (!name.empty() && name.back() == ' ') name.remove_suffix(1);
    if (name.empty()) return -1;
    for (int i = 0; i < kRuneCount; ++i) {
        const std::string_view row = kRunes[i];
        size_t same = 0;
        while (same < row.size() && same < name.size() && lower(row[same]) == lower(name[same])) ++same;
        if (same >= 4 || (same == row.size() && same == name.size())) return i;
    }
    return -1;
}

// "Cold, Time" as one bit per rune.
inline uint64_t RuneMask(std::string_view names) {
    uint64_t mask = 0;
    while (!names.empty()) {
        const size_t comma = names.find(',');
        const int row = RuneIndex(names.substr(0, comma));
        if (row >= 0) mask |= uint64_t{1} << row;
        if (comma == std::string_view::npos) break;
        names.remove_prefix(comma + 1);
    }
    return mask;
}

// A Sentry follows the player once unearthed and gives the monsters around runic modifiers.
enum class Kind { Monster, Elite, Chest, Strongbox, Logbook, Relic, Henge, Remnant, Explodes, Other, Sentry };

// One of the rewards a Remnant offers, and what taking it brings.
struct Option {
    float    Value = 0.f;       // for unearthing the Remnant with it
    float    Receives = 0.f;    // share of the carried runes' transfer weights it adds
    uint64_t Own = 0;           // runes it has itself: carried to it, they add nothing
    uint64_t Carries = 0;       // glowing runes it passes on to later explosives
};

struct Node {
    float       X = 0.f;
    float       Y = 0.f;
    float       Z = 0.f;
    Kind        Type = Kind::Other;
    float       Value = 0.f;       // for unearthing it at all; below 0 it is avoided
    bool        Never = false;     // no planned blast may touch it
    bool        Must = false;      // picked by the player: goes before all others
    float       Receives = 0.f;    // share of the carried runes' transfer weights it adds
    float       Size = 0.f;        // rune slots of a Remnant
    uint64_t    Own = 0;           // runes it has itself: carried to it, they add nothing
    uint64_t    Carries = 0;       // glowing runes it passes on to later explosives
    float       Blast = 0.f;       // goes off when an explosive reaches it, and unearths what is this near
    bool        Grows = false;     // and makes the explosive that reaches it larger, as an Oil Derrick does
    uint64_t    EntityId = 0;
    std::string Label;
    std::vector<Option> Options;   // to choose from; without any, the fields above are the only one
};

struct Input {
    float             StartX = 0.f;
    float             StartY = 0.f;
    int               Charges = 0;        // still to place
    float             PlaceDist = 0.f;
    float             BlastRadius = 0.f;
    float             Margin = 0.f;       // planned blasts count as this much smaller: nobody hits a point exactly
    std::vector<Node> Nodes;
    int               Last = -1;          // row of a target to finish on, if it can be reached
    bool              PicksOnly = false;  // the shortest route to the Must nodes, which ends at the last of them
    int               HengeRemnant = -1;  // row of the Remnant that every Henge caught before it gives a rune slot
    bool              Fewest = false;     // with Henges: as few explosives as catch them all and then their Remnant, and no more
    std::vector<std::pair<float, float>> Placed;   // in order; the first is the first explosive
    float             Transfer[64] = {};           // weight of each rune on what comes after it
    std::function<bool(float, float)> CanPlace;    // empty = anywhere
    // Whether the cable from one explosive (x, y) to the next is short enough around walls; empty = always.
    std::function<bool(float, float, float, float)> CanLink;
};

struct Bomb {
    float               X = 0.f;
    float               Y = 0.f;
    float               Z = 0.f;
    float               Radius = 0.f;
    float               Gain = 0.f;
    uint64_t            NewRunes = 0;    // glowing runes that start here
    bool                HitsRemnant = false;
    bool                HitsHenge = false;
    bool                HitsDerrick = false;
    std::vector<size_t> Hits;            // rows of Input::Nodes
};

// An explosive is larger by each Oil Derrick in its normal reach; the next one is as large as ever. The
// game adds 8 to a base of 37 in Grand Expeditions, the only ones that have them.
inline constexpr int   kMaxGrown = 3;   // more are not planned with
inline constexpr float kGrowth = 8.f / 37.f;
inline float GrownRadius(const std::vector<Node>& nodes, float x, float y, float radius, float reach) {
    const auto derricks = std::count_if(nodes.begin(), nodes.end(), [&](const Node& n) {
        return n.Grows && std::hypot(n.X - x, n.Y - y) <= reach;
    });
    return radius * (1.f + kGrowth * static_cast<float>((std::min)(static_cast<int>(derricks), kMaxGrown)));
}

// What the explosives of a chain catch, one after the other.
struct Caught {
    float               Radius = 0.f;
    std::vector<size_t> Rows;   // of the nodes, each where it is caught first
};

inline std::vector<Caught> FollowChain(const std::vector<Node>& nodes, const std::vector<std::pair<float, float>>& placed, float radius) {
    std::vector<Caught> chain;
    std::vector<bool> hit(nodes.size());
    for (const auto& [x, y] : placed) {
        Caught c;
        c.Radius = GrownRadius(nodes, x, y, radius, radius);
        const auto take = [&](float atX, float atY, float reach, bool exploding) {
            const size_t first = c.Rows.size();
            for (size_t i = 0; i < nodes.size(); ++i) {
                if (hit[i] || (nodes[i].Blast > 0.f && !exploding) || std::hypot(nodes[i].X - atX, nodes[i].Y - atY) > reach) continue;
                hit[i] = true;
                c.Rows.push_back(i);
            }
            return first;
        };
        take(x, y, c.Radius, true);
        const size_t direct = c.Rows.size();
        for (size_t k = 0; k < direct; ++k) {
            const Node& n = nodes[c.Rows[k]];
            if (n.Blast > 0.f) take(n.X, n.Y, n.Blast, false);   // they do not set each other off
        }
        chain.push_back(std::move(c));
    }
    return chain;
}

struct Result {
    float             Score = 0.f;
    std::vector<Bomb> Bombs;
};

struct Box {
    float X0 = 0.f, Y0 = 0.f, X1 = 0.f, Y1 = 0.f;
    bool Meets(const Box& o) const { return X0 < o.X1 && o.X0 < X1 && Y0 < o.Y1 && o.Y0 < Y1; }
};

// A place for a w x h tag beside the point (x, y) that covers none of `taken`: the nearest ring of
// spots with a free one, above first. With none free it is the first spot.
inline Box TagSpot(float x, float y, float w, float h, const std::vector<Box>& taken) {
    static constexpr float kDirs[][2] = { { 0.f, -1.f }, { 1.f, -1.f }, { -1.f, -1.f }, { 1.f, 0.f },
                                          { -1.f, 0.f }, { 1.f, 1.f }, { -1.f, 1.f }, { 0.f, 1.f } };
    auto at = [&](const float* dir, float gap) {
        const float cx = x + dir[0] * (w * 0.5f + gap), cy = y + dir[1] * (h * 0.5f + gap);
        return Box{ cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f };
    };
    for (float gap = 6.f; gap <= 78.f; gap += 12.f) {
        for (const auto& dir : kDirs) {
            const Box box = at(dir, gap);
            if (std::none_of(taken.begin(), taken.end(), [&](const Box& b) { return b.Meets(box); })) return box;
        }
    }
    return at(kDirs[0], 6.f);
}

// The largest group of monsters: the Remnant with the most rune slots, so waves, or
// without any Remnant the flag with the most flags around it. -1 when there is none in reach.
inline int BiggestPack(const Input& in) {
    const float reach = in.PlaceDist * static_cast<float>(in.Charges);
    int best = -1;
    float bestSize = 0.f;
    bool remnant = false;
    for (size_t i = 0; i < in.Nodes.size(); ++i) {
        const Node& n = in.Nodes[i];
        if (n.Value <= 0.f || std::hypot(n.X - in.StartX, n.Y - in.StartY) > reach) continue;
        const bool isRemnant = n.Type == Kind::Remnant;
        if (!isRemnant && (remnant || (n.Type != Kind::Monster && n.Type != Kind::Elite))) continue;
        float size = 0.f;
        for (const Node& o : in.Nodes) {
            if (o.Type != Kind::Monster && o.Type != Kind::Elite) continue;
            if (std::hypot(o.X - n.X, o.Y - n.Y) <= in.BlastRadius) size += 1.f;
        }
        if (isRemnant) size += n.Size * 100.f;
        if (best < 0 || (isRemnant && !remnant) || size > bestSize) {
            best = static_cast<int>(i);
            bestSize = size;
            remnant = remnant || isRemnant;
        }
    }
    return best;
}

// How many Henges give their Remnant a slot on a route, and on the ground already.
struct HengeCount {
    int  Known = 0;
    int  Placed = 0;        // caught by explosives that are down
    int  Planned = 0;       // and by those ahead, before the Remnant
    bool Remnant = false;   // the Remnant is caught too
};

inline HengeCount CountHenges(const std::vector<Node>& nodes, int remnant, const std::vector<std::pair<float, float>>& placed,
                              const std::vector<std::pair<float, float>>& ahead, float radius) {
    HengeCount c;
    std::vector<bool> hit(nodes.size());
    for (const Node& n : nodes) c.Known += n.Type == Kind::Henge;
    for (size_t k = 0; k < placed.size() + ahead.size() && !c.Remnant; ++k) {
        const bool down = k < placed.size();
        const auto& [x, y] = down ? placed[k] : ahead[k - placed.size()];
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (hit[i] || std::hypot(nodes[i].X - x, nodes[i].Y - y) > radius) continue;
            hit[i] = true;
            if (static_cast<int>(i) == remnant) c.Remnant = true;
            if (nodes[i].Type == Kind::Henge) ++(down ? c.Placed : c.Planned);
        }
    }
    return c;
}

class Solver {
public:
    static constexpr size_t kMaxNodes = 512;
    static constexpr size_t kMaxHenges = 10;   // Henges, or picks, looked at in one search
    using Cover = std::bitset<kMaxNodes>;

    bool Running() const { return m_running; }
    const Input& In() const { return m_in; }
    const Result& Best() const { return m_result; }

    void Cancel() { m_running = false; }

    void Begin(Input in) {
        m_in = std::move(in);
        if (m_in.Nodes.size() > kMaxNodes) m_in.Nodes.resize(kMaxNodes);
        m_result = {};
        m_points.clear();
        m_arena.clear();
        m_beam.clear();
        m_next.clear();
        m_depth = 0;
        m_at = 0;
        m_bestArena = -1;
        m_pass = 0;
        m_hengesAhead.clear();
        m_running = m_in.Charges > 0 && !m_in.Nodes.empty() && m_in.PlaceDist > 1.f && m_in.BlastRadius > 1.f;
        if (!m_running) return;

        FindBlasts();
        State start;
        start.X = m_in.Placed.empty() ? m_in.StartX : m_in.Placed.back().first;
        start.Y = m_in.Placed.empty() ? m_in.StartY : m_in.Placed.back().second;
        TakePlaced(start);
        m_picks = m_in.PicksOnly && m_in.HengeRemnant < 0;
        if (m_picks) {
            m_in.Last = -1;
            for (Node& n : m_in.Nodes) {
                if (!n.Must && n.Type != Kind::Henge) n.Value = (std::max)(0.f, n.Value) * kPickBySide;
            }
        }
        m_fewest = m_in.Fewest && m_in.HengeRemnant >= 0;
        m_running = !(m_fewest && m_in.HengeRemnant < static_cast<int>(m_in.Nodes.size()) && start.Hit[m_in.HengeRemnant]);
        if (!m_running) return;   // all is done
        if (m_fewest) {
            for (Node& n : m_in.Nodes) {
                if (n.Value > 0.f) n.Value *= kPickBySide;
            }
        }
        if (m_in.Last >= static_cast<int>(m_in.Nodes.size()) || (m_in.Last >= 0 && start.Hit[m_in.Last])) m_in.Last = -1;
        FindHenges(start);
        BuildPoints(start);
        LinkPoints();
        m_start = start;
        m_pass = 0;
        m_beam.push_back(start);
        m_running = !m_points.empty() && !(m_picks && m_henges.empty());
    }

    // Works for about `budget`; true once the route is ready.
    bool Step(std::chrono::microseconds budget) {
        const auto end = std::chrono::steady_clock::now() + budget;
        while (m_running) {
            if (m_linkNext < m_byX.size() * 2) {
                LinkPoint(m_linkNext++);
            } else if (m_hengeNext < m_hengeSets.size()) {
                CountSteps(static_cast<uint32_t>(m_hengeNext++));
            } else if (m_at < m_beam.size()) {
                Expand(m_beam[m_at++]);
            } else {
                FinishDepth();
            }
            if (m_running && std::chrono::steady_clock::now() >= end) return false;
        }
        return true;
    }

private:
    static constexpr size_t kBeam = 150;
    static constexpr size_t kPerState = 24;
    static constexpr float  kLastBonus = 1500.f;
    // The search runs once for each: how strongly far targets pull at the route. No one value is
    // best on every map.
    static constexpr float  kPulls[] = { 0.3f, 0.12f, 0.05f };
    // Runic Henges go before everything else: a slot for each caught before their Remnant, which is
    // worth nothing without them, nor they without it. Targets the player has picked are searched for
    // in the same way, as henges without a Remnant to end at.
    static constexpr float  kHengeSlot = 6000.f;
    // With PicksOnly: one more pick is worth more than all explosives, one explosive less more than
    // anything else on the way. Then unpicked Remnants are avoided, and the rest hardly counts.
    static constexpr float  kPick = 100000.f;
    static constexpr float  kPickStep = 3000.f;
    static constexpr float  kFewestStep = 500.f;     // the same with Fewest, where the Remnant at the end is worth less
    static constexpr float  kUnpicked = 300.f;
    static constexpr float  kPickBySide = 0.02f;
    static constexpr float  kPickLength = 0.05f;
    static constexpr float  kHengeRemnant = 3000.f;   // for the Remnant, per Henge caught before it
    static constexpr float  kRemnantBerth = 1.5f;    // blast radii to stay away from it until then
    static constexpr uint8_t kTooFar = 255;

    struct Point {
        float            X = 0.f;
        float            Y = 0.f;
        float            Around = 0.f;   // value of the targets a few steps around it
        Cover            Covers;
        std::vector<uint16_t> Hits;
    };
    struct State {
        float    X = 0.f;
        float    Y = 0.f;
        float    Score = 0.f;
        float    Rank = 0.f;
        uint64_t Runes = 0;
        int      Arena = -1;
        int      Point = -1;
        int      Choice = 0;
        Cover    Hit;
    };
    struct Link { int Point = -1; int Parent = -1; int Choice = 0; };
    // What each target brings a route, by how much the runes it passes on count in the choice of its
    // reward: early Remnants are for their golden rune, late ones for what they give themselves.
    static constexpr float kCarryCounts[] = { 1.5f, 0.f, 5.f };
    static constexpr size_t kChoices = std::size(kCarryCounts);
    struct Worth { float Gain = 0.f; uint64_t Carries = 0; };

    // What each target that explodes itself catches.
    void FindBlasts() {
        m_blasts.clear();
        Cover all;
        for (size_t i = 0; i < m_in.Nodes.size(); ++i) {
            if (m_in.Nodes[i].Blast > 0.f) all.set(i);
        }
        if (all.none()) return;
        for (size_t i = 0; i < m_in.Nodes.size(); ++i) {
            const Node& n = m_in.Nodes[i];
            if (n.Blast > 0.f) m_blasts.push_back({ i, DirectCover(n.X, n.Y, n.Blast * 0.95f) & ~all, DirectCover(n.X, n.Y, n.Blast * 1.1f) & ~all });
        }
    }

    void TakePlaced(State& s) const {
        for (const auto& caught : FollowChain(m_in.Nodes, m_in.Placed, m_in.BlastRadius)) {
            for (const size_t i : caught.Rows) {
                s.Runes |= m_in.Nodes[i].Carries;
                s.Hit.set(i);
            }
        }
    }

    // Placed a little off, or measured a little short, the blast must still miss some targets.
    bool TouchesNever(float x, float y) const {
        const float clear = GrownRadius(m_in.Nodes, x, y, m_in.BlastRadius, m_in.BlastRadius + m_in.Margin) + m_in.Margin;
        const auto never = [&](const Cover& cover) {
            for (size_t i = 0; i < m_in.Nodes.size(); ++i) {
                if (cover[i] && m_in.Nodes[i].Never) return true;
            }
            return false;
        };
        for (const Node& n : m_in.Nodes) {
            if (n.Never && std::hypot(n.X - x, n.Y - y) <= clear) return true;
        }
        return std::any_of(m_blasts.begin(), m_blasts.end(), [&](const OwnBlast& b) {
            return std::hypot(m_in.Nodes[b.Row].X - x, m_in.Nodes[b.Row].Y - y) <= clear && never(b.Widest);
        });
    }

    float PlannedRadius() const { return (std::max)(1.f, m_in.BlastRadius - m_in.Margin); }

    // What an explosive there catches, with what the targets it sets off catch in turn.
    Cover CoverAt(float x, float y) const {
        const float radius = GrownRadius(m_in.Nodes, x, y, m_in.BlastRadius, PlannedRadius());
        Cover c = DirectCover(x, y, (std::max)(1.f, radius - m_in.Margin));
        const Cover direct = c;
        for (const OwnBlast& b : m_blasts) {
            if (direct[b.Row]) c |= b.Covers;
        }
        return c;
    }

    Cover DirectCover(float x, float y, float radius) const {
        Cover c;
        const float r2 = radius * radius;
        for (size_t i = 0; i < m_in.Nodes.size(); ++i) {
            const float dx = m_in.Nodes[i].X - x, dy = m_in.Nodes[i].Y - y;
            if (dx * dx + dy * dy <= r2) c.set(i);
        }
        return c;
    }

    void AddPoint(float x, float y, std::unordered_map<uint64_t, std::vector<int>>& cells) {
        if (m_in.CanPlace && !m_in.CanPlace(x, y)) return;
        const Cover covers = CoverAt(x, y);
        if (TouchesNever(x, y)) return;
        // Nor may it catch the Henges' Remnant by accident, which would end the slots: with more room,
        // as explosives placed by hand land well beside their point.
        if (!m_henges.empty() && m_in.HengeRemnant >= 0 && !covers[m_in.HengeRemnant]) {
            const Node& n = m_in.Nodes[m_in.HengeRemnant];
            if (std::hypot(n.X - x, n.Y - y) <= m_in.BlastRadius * kRemnantBerth) return;
        }
        // Two points of one 16-cell square that catch the same targets are as good as one.
        constexpr float kCell = 16.f;
        const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(std::floor(x / kCell))) << 32) |
                             static_cast<uint32_t>(std::floor(y / kCell));
        auto& cell = cells[key];
        for (const int other : cell) {
            if (m_points[other].Covers == covers) return;
        }
        cell.push_back(static_cast<int>(m_points.size()));
        Point p;
        p.X = x;
        p.Y = y;
        p.Covers = covers;
        const float around = m_in.PlaceDist * 4.f;
        for (size_t i = 0; i < m_in.Nodes.size(); ++i) {
            const Node& n = m_in.Nodes[i];
            if (covers[i]) { p.Hits.push_back(static_cast<uint16_t>(i)); continue; }
            const float d = std::hypot(n.X - x, n.Y - y);
            if (n.Value > 0.f && d < around && !m_goals[i]) p.Around += n.Value * (1.f - d / around);
        }
        m_points.push_back(std::move(p));
    }

    // Where an explosive may go: on each target, between and at the edge of each pair one blast can
    // catch, and on a coarse lattice for the steps between groups.
    void BuildPoints(const State& start) {
        std::unordered_map<uint64_t, std::vector<int>> cells;
        const float reach = m_in.PlaceDist * static_cast<float>(m_in.Charges) + PlannedRadius();
        const float r = PlannedRadius() * 0.98f;
        auto inReach = [&](const Node& n) { return std::hypot(n.X - start.X, n.Y - start.Y) <= reach; };

        float minX = start.X, maxX = start.X, minY = start.Y, maxY = start.Y;
        const auto& nodes = m_in.Nodes;
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (start.Hit[i] || nodes[i].Value <= 0.f || !inReach(nodes[i])) continue;
            const Node& a = nodes[i];
            minX = (std::min)(minX, a.X); maxX = (std::max)(maxX, a.X);
            minY = (std::min)(minY, a.Y); maxY = (std::max)(maxY, a.Y);
            AddPoint(a.X, a.Y, cells);
            if (a.Blast > 0.f || (!m_henges.empty() && (m_goals[i] || static_cast<int>(i) == m_in.HengeRemnant))) {
                // Caught at the edge of the blast they cost the least way.
                for (int k = 0; k < 12; ++k) {
                    const float angle = static_cast<float>(k) * 0.5235988f;
                    AddPoint(a.X + std::cos(angle) * r, a.Y + std::sin(angle) * r, cells);
                }
            }
            for (size_t j = i + 1; j < nodes.size(); ++j) {
                const Node& b = nodes[j];
                if (start.Hit[j] || b.Value <= 0.f) continue;
                const float dx = b.X - a.X, dy = b.Y - a.Y;
                const float d = std::hypot(dx, dy);
                if (d > 2.f * r || d < 1.f) continue;
                const float mx = a.X + dx * 0.5f, my = a.Y + dy * 0.5f;
                const float h = std::sqrt((std::max)(0.f, r * r - d * d * 0.25f));
                AddPoint(mx, my, cells);
                AddPoint(mx - dy / d * h, my + dx / d * h, cells);
                AddPoint(mx + dy / d * h, my - dx / d * h, cells);
            }
        }
        if (m_points.empty()) return;
        // Where the steps count, whole rows of it make up one full step.
        const float place = m_in.PlaceDist * 0.98f * 0.999f;
        const float kLattice = m_henges.empty() ? 24.f : place / (std::max)(1.f, std::floor(place / 16.5f));
        for (float y = minY - kLattice; y <= maxY + kLattice; y += kLattice) {
            for (float x = minX - kLattice; x <= maxX + kLattice; x += kLattice) AddPoint(x, y, cells);
        }
    }

    float CarriedWeight(uint64_t runes) const {
        float sum = 0.f;
        for (; runes; runes &= runes - 1) sum += m_in.Transfer[std::countr_zero(runes)];
        return sum;
    }

    // The weight of the carried runes that a target does not have already.
    float NewTo(uint64_t own, uint64_t runes, float carried) const {
        const uint64_t twice = own & runes;
        return twice ? carried - CarriedWeight(twice) : carried;
    }

    // Chooses each target's reward for the route of `s`, for one of kCarryCounts.
    void Weigh(const State& s, float carried, size_t choice) {
        auto& worth = m_worth[choice];
        worth.resize(m_in.Nodes.size());
        for (size_t i = 0; i < m_in.Nodes.size(); ++i) {
            if (s.Hit[i]) continue;
            const Node& n = m_in.Nodes[i];
            if (n.Options.empty()) {
                worth[i] = { n.Value + n.Receives * NewTo(n.Own, s.Runes, carried), n.Carries };
                continue;
            }
            float best = -1e9f;
            for (const Option& o : n.Options) {
                const float gain = o.Value + o.Receives * NewTo(o.Own, s.Runes, carried);
                const float rank = gain + kCarryCounts[choice] * CarriedWeight(o.Carries & ~s.Runes);
                if (rank <= best) continue;
                best = rank;
                worth[i] = { gain, o.Carries };
            }
        }
    }

    // The Henges still to catch.
    void FindHenges(const State& start) {
        m_henges.clear();
        m_goals.reset();
        m_hengeSets.clear();
        m_hengeNext = 0;
        const int rows = static_cast<int>(m_in.Nodes.size());
        if (m_in.HengeRemnant < 0 || m_in.HengeRemnant >= rows) m_in.HengeRemnant = -1;
        if (m_in.HengeRemnant >= 0 && start.Hit[m_in.HengeRemnant]) return;
        std::vector<int> order(static_cast<size_t>(rows));
        for (int i = 0; i < rows; ++i) order[i] = i;
        if (m_picks) {   // the nearest, should there be too many
            std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
                return std::hypot(m_in.Nodes[a].X - start.X, m_in.Nodes[a].Y - start.Y) <
                       std::hypot(m_in.Nodes[b].X - start.X, m_in.Nodes[b].Y - start.Y);
            });
        }
        for (const int i : order) {
            if (m_henges.size() >= kMaxHenges) break;
            const Node& n = m_in.Nodes[i];
            const bool goal = m_in.HengeRemnant >= 0 ? n.Type == Kind::Henge : n.Type == Kind::Henge || (n.Must && !start.Hit[i]);
            if (!goal || n.Never) continue;
            m_henges.push_back(i);
            m_goals.set(i);
        }
        if (m_henges.empty()) return;
        for (uint32_t set = 0; set < (1u << m_henges.size()); ++set) m_hengeSets.push_back(set);
        std::stable_sort(m_hengeSets.begin(), m_hengeSets.end(),
                         [](uint32_t a, uint32_t b) { return std::popcount(a) > std::popcount(b); });
    }

    // Which points an explosive may be placed at after one at each point.
    void LinkPoints() {
        m_links.clear();
        m_hengeSteps.clear();
        m_byX.clear();
        m_linkNext = 0;
        if (m_henges.empty() && !m_in.CanLink) return;
        m_byX.resize(m_points.size());
        for (size_t i = 0; i < m_byX.size(); ++i) m_byX[i] = static_cast<int>(i);
        std::sort(m_byX.begin(), m_byX.end(), [&](int a, int b) { return m_points[a].X < m_points[b].X; });
        m_links.resize(m_points.size());
        if (!m_henges.empty()) m_hengeSteps.assign((size_t{1} << m_henges.size()) * m_points.size(), kTooFar);
    }

    // One point's links to those right of it. Once all have theirs, the lists are sorted.
    void LinkPoint(size_t i) {
        if (i >= m_byX.size()) {
            auto& links = m_links[i - m_byX.size()];
            std::sort(links.begin(), links.end());
            return;
        }
        const float place = m_in.PlaceDist * 0.98f;
        const Point& a = m_points[m_byX[i]];
        for (size_t k = i + 1; k < m_byX.size() && m_points[m_byX[k]].X - a.X <= place; ++k) {
            const Point& b = m_points[m_byX[k]];
            const float dx = b.X - a.X, dy = b.Y - a.Y;
            if (dx * dx + dy * dy > place * place) continue;
            if (m_in.CanLink && !m_in.CanLink(a.X, a.Y, b.X, b.Y)) continue;
            m_links[m_byX[i]].push_back(m_byX[k]);
            m_links[m_byX[k]].push_back(m_byX[i]);
        }
    }

    uint32_t HengesIn(const Cover& cover) const {
        uint32_t set = 0;
        for (size_t k = 0; k < m_henges.size(); ++k) set |= static_cast<uint32_t>(cover[m_henges[k]]) << k;
        return set;
    }

    // m_hengeSteps[set * points + point]: the fewest explosives after one at `point` that catch all of
    // `set` and then the Remnant. Works out one set, from the smaller ones.
    void CountSteps(uint32_t set) {
        const size_t points = m_points.size();
        uint8_t* steps = &m_hengeSteps[set * points];
        if (!set && m_in.HengeRemnant < 0) {
            std::fill(steps, steps + points, uint8_t{0});
            return;
        }
        const int most = (std::min)(m_in.Charges, static_cast<int>(kTooFar) - 1);
        std::vector<std::vector<int>> from(static_cast<size_t>(most) + 1);   // by the steps after them
        for (size_t i = 0; i < points; ++i) {
            const bool remnant = m_in.HengeRemnant >= 0 && m_points[i].Covers[m_in.HengeRemnant];
            const uint32_t caught = HengesIn(m_points[i].Covers) & set;
            int after = kTooFar;
            if (!set) after = remnant ? 0 : kTooFar;
            else if (caught && !remnant) after = m_hengeSteps[(set & ~caught) * points + i];
            if (after < most) from[after].push_back(static_cast<int>(i));
        }
        for (int after = 0; after < most; ++after) {
            for (size_t k = 0; k < from[after].size(); ++k) {
                for (const int before : m_links[from[after][k]]) {
                    if (steps[before] <= after + 1) continue;
                    steps[before] = static_cast<uint8_t>(after + 1);
                    // An empty step on the way, unless the Remnant is caught there too early.
                    const bool remnant = m_in.HengeRemnant >= 0 && m_points[before].Covers[m_in.HengeRemnant];
                    if (!remnant && after + 1 < most) from[after + 1].push_back(before);
                }
            }
        }
    }

    bool HengesOpen(const State& s) const {
        return !m_henges.empty() && (m_in.HengeRemnant < 0 || !s.Hit[m_in.HengeRemnant]);
    }

    float GoalWorth() const { return m_picks || m_fewest ? kPick : kHengeSlot; }
    float StepCost() const { return m_picks ? kPickStep : kFewestStep; }

    int HengesHit(const State& s) const {
        int hit = 0;
        for (const int row : m_henges) hit += s.Hit[row];
        return hit;
    }

    // What the Henges and their Remnant can still bring after an explosive at a point.
    float HengesAhead(int point, uint32_t open, int stepsLeft) const {
        const float remnant = m_in.HengeRemnant < 0 ? 0.f : m_in.Nodes[m_in.HengeRemnant].Value;
        const float each = m_in.HengeRemnant < 0 ? 0.f : kHengeRemnant;
        const int had = static_cast<int>(m_henges.size()) - std::popcount(open);
        float best = 0.f;
        int size = -1;
        for (const uint32_t set : m_hengeSets) {   // largest first
            const int more = std::popcount(set);
            if (more < size) break;
            if ((set & ~open) || m_hengeSteps[set * m_points.size() + point] > stepsLeft) continue;
            size = more;
            float sum = remnant + each * static_cast<float>(had + more);
            for (size_t k = 0; k < m_henges.size(); ++k) {
                if (set >> k & 1) sum += GoalWorth() + m_in.Nodes[m_henges[k]].Value;
            }
            if (m_picks || m_fewest) sum -= StepCost() * static_cast<float>(m_hengeSteps[set * m_points.size() + point]);
            best = (std::max)(best, sum);
        }
        return best;
    }

    // The same, kept while the search is at one depth: many routes stand at the same points.
    float HengesAheadOf(const Cover& hit, int point, int stepsLeft) {
        const uint32_t open = ((1u << m_henges.size()) - 1u) & ~HengesIn(hit);
        const auto [at, fresh] = m_hengesAhead.try_emplace(static_cast<uint64_t>(point) << kMaxHenges | open, 0.f);
        if (fresh) at->second = HengesAhead(point, open, stepsLeft);
        return at->second;
    }

    // What an explosive with these hits adds after the route of `s`, as weighed. Runes that start in this
    // blast count only for later ones. A Sentry is worth up to twice its value, the more explosives
    // (`stepsLeft`) come after it.
    float Gain(const State& s, const std::vector<uint16_t>& hits, size_t choice, int stepsLeft, uint64_t* runes) const {
        const float ahead = static_cast<float>(stepsLeft) / static_cast<float>((std::max)(1, m_in.Charges + static_cast<int>(m_in.Placed.size())));
        float gain = 0.f;
        for (const uint16_t i : hits) {
            if (s.Hit[i]) continue;
            gain += m_worth[choice][i].Gain;
            if (m_in.Nodes[i].Type == Kind::Sentry) gain += m_in.Nodes[i].Value * ahead;
            if (static_cast<int>(i) == m_in.Last) gain += kLastBonus;
            if (m_goals[i] && HengesOpen(s)) gain += GoalWorth();
            if (m_picks && !m_goals[i] && m_in.Nodes[i].Type == Kind::Remnant) gain += m_in.Nodes[i].Must ? kPick : -kUnpicked;
            if (static_cast<int>(i) == m_in.HengeRemnant) gain += kHengeRemnant * static_cast<float>(HengesHit(s));
            if (runes) *runes |= m_worth[choice][i].Carries;
        }
        return gain;
    }

    // How much is still waiting around a point, so that a route walks towards far groups.
    float Pull(const State& s, int stepsLeft) const {
        if (stepsLeft <= 0) return 0.f;
        const float reach = m_in.PlaceDist * static_cast<float>(stepsLeft) + PlannedRadius();
        const float carried = CarriedWeight(s.Runes);
        const bool henges = HengesOpen(s);   // these have a measure of their own
        float sum = 0.f;
        for (size_t i = 0; i < m_in.Nodes.size(); ++i) {
            const Node& n = m_in.Nodes[i];
            if (s.Hit[i] || n.Value <= 0.f) continue;
            if (henges && (m_goals[i] || static_cast<int>(i) == m_in.HengeRemnant)) continue;
            const float d = std::hypot(n.X - s.X, n.Y - s.Y);
            if (d >= reach) continue;
            const float last = static_cast<int>(i) == m_in.Last ? kLastBonus : 0.f;
            sum += (n.Value + last + n.Receives * NewTo(n.Own, s.Runes, carried)) * (1.f - d / reach);
        }
        return sum * kPulls[m_pass];
    }

    void Expand(const State& s) {
        const float place = m_in.PlaceDist * 0.98f;
        const float carried = CarriedWeight(s.Runes);
        const int stepsLeft = m_in.Charges - m_depth - 1;
        for (size_t choice = 0; choice < kChoices; ++choice) Weigh(s, carried, choice);
        const bool henges = HengesOpen(s);
        m_moves.clear();
        const std::vector<int>* links = s.Point >= 0 && !m_links.empty() ? &m_links[s.Point] : nullptr;
        for (size_t k = 0; k < (links ? links->size() : m_points.size()); ++k) {
            const size_t i = links ? static_cast<size_t>((*links)[k]) : k;
            const Point& p = m_points[i];
            const float dx = p.X - s.X, dy = p.Y - s.Y;
            const float d2 = dx * dx + dy * dy;
            if (d2 > place * place || d2 < 1.f) continue;
            if (!links && m_in.CanLink && !m_in.CanLink(s.X, s.Y, p.X, p.Y)) continue;
            const float gain = Gain(s, m_points[i].Hits, 0, stepsLeft, nullptr);
            // An empty step is only worth a long way.
            if (gain <= 0.f && !henges && d2 < place * place * 0.36f) continue;
            m_moves.push_back({ gain, static_cast<int>(i) });
        }
        // The best by gain, and the empty or poor steps that lead towards the rest. This first
        // choice takes what lies around a point without regard to what is hit already; Pull is exact.
        if (stepsLeft > 0) {
            for (auto& move : m_moves) {
                const Point& p = m_points[move.second];
                move.first += kPulls[m_pass] * p.Around;
                const Cover& covers = p.Covers;
                if (henges && (m_in.HengeRemnant < 0 || !covers[m_in.HengeRemnant])) {
                    move.first += HengesAheadOf(s.Hit | covers, move.second, stepsLeft);
                }
            }
        }
        const size_t keep = (std::min)(kPerState, m_moves.size());
        std::partial_sort(m_moves.begin(), m_moves.begin() + static_cast<std::ptrdiff_t>(keep), m_moves.end(),
                          [](const auto& a, const auto& b) { return a.first > b.first; });
        for (size_t k = 0; k < keep; ++k) {
            const Point& p = m_points[m_moves[k].second];
            float scores[kChoices];
            uint64_t runes[kChoices];
            for (size_t choice = 0; choice < kChoices; ++choice) {
                runes[choice] = s.Runes;
                scores[choice] = s.Score + Gain(s, p.Hits, choice, stepsLeft, &runes[choice]);
                // Not worth a route of its own when another choice gives as much of both.
                bool same = false;
                for (size_t c = 0; c < choice; ++c) same = same || (scores[c] >= scores[choice] && (runes[c] | runes[choice]) == runes[c]);
                if (!same) AddState(s, p, m_moves[k].second, static_cast<int>(choice), scores[choice], runes[choice], stepsLeft);
            }
        }
    }

    void AddState(const State& s, const Point& p, int point, int choice, float score, uint64_t runes, int stepsLeft) {
        State n = s;
        n.Score = score;
        if (m_picks || m_fewest) n.Score -= StepCost() + kPickLength * std::hypot(p.X - s.X, p.Y - s.Y);
        n.Runes = runes;
        n.X = p.X;
        n.Y = p.Y;
        n.Point = point;
        n.Choice = choice;
        n.Hit |= p.Covers;
        // A hair for shorter routes among equals.
        n.Rank = n.Score + Pull(n, stepsLeft) - 0.0005f * std::hypot(p.X - s.X, p.Y - s.Y);
        if (HengesOpen(n)) n.Rank += HengesAheadOf(n.Hit, point, stepsLeft);
        // With picks a route ends where no further one can be reached.
        if (m_picks) {
            const uint32_t open = ((1u << m_henges.size()) - 1u) & ~HengesIn(n.Hit);
            if (!open || HengesAheadOf(n.Hit, point, stepsLeft) <= 0.f) {
                if (n.Score > m_result.Score + 0.01f) {
                    m_result.Score = n.Score;
                    m_arena.push_back({ n.Point, n.Arena, n.Choice });
                    m_bestArena = static_cast<int>(m_arena.size()) - 1;
                }
                return;
            }
        }
        // A route that has reached its last target ends there.
        if (m_in.Last >= 0 && !s.Hit[m_in.Last] && n.Hit[m_in.Last]) {
            if (n.Score > m_result.Score + 0.01f) {
                m_result.Score = n.Score;
                m_arena.push_back({ n.Point, n.Arena, n.Choice });
                m_bestArena = static_cast<int>(m_arena.size()) - 1;
            }
            return;
        }
        m_next.push_back(std::move(n));
    }

    void FinishDepth() {
        std::sort(m_next.begin(), m_next.end(), [](const State& a, const State& b) { return a.Rank > b.Rank; });
        std::vector<State> beam;
        for (auto& n : m_next) {
            if (beam.size() >= kBeam) break;
            // The same targets in a like order from nearly the same place: one of them is enough.
            const bool twin = std::any_of(beam.begin(), beam.end(), [&](const State& b) {
                return b.Hit == n.Hit && std::fabs(b.X - n.X) < 12.f && std::fabs(b.Y - n.Y) < 12.f &&
                       b.Score >= n.Score && (b.Runes | n.Runes) == b.Runes;
            });
            if (twin) continue;
            m_arena.push_back({ n.Point, n.Arena, n.Choice });
            n.Arena = static_cast<int>(m_arena.size()) - 1;
            if (n.Score > m_result.Score + 0.01f) {
                m_result.Score = n.Score;
                m_bestArena = n.Arena;
            }
            beam.push_back(std::move(n));
        }
        m_beam = std::move(beam);
        m_next.clear();
        m_hengesAhead.clear();
        m_at = 0;
        ++m_depth;
        if (m_depth >= m_in.Charges || m_beam.empty()) {
            if (++m_pass < std::size(kPulls)) {
                m_beam.assign(1, m_start);
                m_depth = 0;
                return;
            }
            m_pass = 0;
            BuildResult();
            m_running = false;
        }
    }

    void BuildResult() {
        std::vector<Link> route;
        for (int a = m_bestArena; a >= 0; a = m_arena[a].Parent) route.push_back(m_arena[a]);
        std::reverse(route.begin(), route.end());
        State s;
        TakePlaced(s);
        for (const Link& link : route) {
            const Point& p = m_points[link.Point];
            const auto& hits = p.Hits;
            Bomb b;
            b.X = p.X;
            b.Y = p.Y;
            b.Radius = GrownRadius(m_in.Nodes, p.X, p.Y, m_in.BlastRadius, m_in.BlastRadius);
            b.HitsDerrick = b.Radius > m_in.BlastRadius;
            uint64_t runes = s.Runes;
            Weigh(s, CarriedWeight(s.Runes), static_cast<size_t>(link.Choice));
            b.Gain = Gain(s, hits, static_cast<size_t>(link.Choice), m_in.Charges - static_cast<int>(m_result.Bombs.size()) - 1, &runes);
            b.NewRunes = runes & ~s.Runes;
            float nearest = 1e9f;
            for (const uint16_t i : hits) {
                const Node& n = m_in.Nodes[i];
                const float d = std::hypot(n.X - p.X, n.Y - p.Y);
                if (d < nearest) { nearest = d; b.Z = n.Z; }
                if (s.Hit[i]) continue;
                b.Hits.push_back(i);
                if (n.Type == Kind::Remnant) b.HitsRemnant = true;
                if (n.Type == Kind::Henge) b.HitsHenge = true;
            }
            if (hits.empty()) {
                for (const Node& n : m_in.Nodes) {
                    const float d = std::hypot(n.X - p.X, n.Y - p.Y);
                    if (d < nearest) { nearest = d; b.Z = n.Z; }
                }
            }
            s.Hit |= p.Covers;
            s.Runes = runes;
            m_result.Bombs.push_back(std::move(b));
        }
    }

    Input              m_in;
    Result             m_result;
    std::vector<Point> m_points;
    struct OwnBlast { size_t Row = 0; Cover Covers; Cover Widest; };   // planned with, and at the most
    std::vector<OwnBlast> m_blasts;
    std::vector<Link>  m_arena;
    std::vector<State> m_beam;
    std::vector<State> m_next;
    std::vector<std::pair<float, int>> m_moves;
    std::vector<Worth> m_worth[kChoices];
    bool                  m_picks = false;
    bool                  m_fewest = false;
    std::vector<int>      m_henges;       // their rows
    Cover                 m_goals;        // the same as a set
    std::vector<uint32_t> m_hengeSets;    // every set of them, largest first
    size_t                m_hengeNext = 0;   // the set to work out next
    std::vector<uint8_t>  m_hengeSteps;
    std::vector<std::vector<int>> m_links;
    std::vector<int>      m_byX;          // points from left to right
    size_t                m_linkNext = 0; // the point to link next, then the list to sort
    std::unordered_map<uint64_t, float> m_hengesAhead;
    State              m_start;
    size_t             m_pass = 0;
    int                m_depth = 0;
    size_t             m_at = 0;
    int                m_bestArena = -1;
    bool               m_running = false;
};

// What is new since the route was planned.
struct Change {
    bool   HasRoute = false;
    bool   Searching = false;
    bool   OffRoute = false;     // an explosive placed elsewhere, taken back, or another detonator
    bool   JustPlaced = false;   // an explosive on the marked point
    bool   Settings = false;     // weights or limits
    bool   Targets = false;      // targets found, gone or worth something else
    bool   Rerolled = false;     // a Remnant got other runes
    bool   Settled = false;      // the player has reached the site or placed an explosive
    float  SinceLast = 0.f;      // seconds since the last search began
};

enum class Replan { No, IfBetter, Yes };

// The route holds still while the player walks. New targets count when the next explosive is placed.
// On the way to the site they are looked at now and then, and change the route only for a better one;
// so does a reroll at any time.
inline Replan Decide(const Change& c) {
    if (c.OffRoute || c.Settings) return Replan::Yes;
    if (c.Rerolled && !c.Searching) return c.HasRoute ? Replan::IfBetter : Replan::Yes;
    if (!c.Targets) return Replan::No;
    if (c.JustPlaced) return Replan::Yes;
    if (c.Searching) return Replan::No;
    if (!c.HasRoute) return c.SinceLast >= 1.f ? Replan::Yes : Replan::No;
    return !c.Settled && c.SinceLast >= 4.f ? Replan::IfBetter : Replan::No;
}

// Whether the route shown stays although a search over newer targets has finished: it must still
// have all its targets, and the new one must not be clearly better.
inline bool KeepRoute(const std::vector<Bomb>& route, const std::vector<Node>& nodes, float score, const Solver& found) {
    for (const Bomb& b : route) {
        for (const size_t row : b.Hits) {
            const Node& old = nodes[row];
            const bool there = std::any_of(found.In().Nodes.begin(), found.In().Nodes.end(), [&](const Node& n) {
                return std::fabs(n.X - old.X) < 1.f && std::fabs(n.Y - old.Y) < 1.f;
            });
            if (!there) return false;
        }
        for (const Node& n : found.In().Nodes) {
            if (n.Never && std::hypot(n.X - b.X, n.Y - b.Y) <= (std::max)(b.Radius, found.In().BlastRadius)) return false;
        }
    }
    return found.Best().Score <= score * 1.1f;
}

// Forgets the explosives that were taken back. `known` has every explosive placed, by id; `listed` and
// `before` are the ids the game lists now and listed a moment ago. The game drops far objects from its
// list, so one that is missing counts as gone only beside the player. And it takes back the one placed
// last, so an earlier one stays known while a later one is there.
// Returns whether any explosive is gone from beside the player.
template <class Known, class Ids>
bool ForgetTakenBack(Known& known, const Ids& listed, const Ids& before, float playerX, float playerY, bool still) {
    const auto gone = [&](const auto& entry) {
        if (listed.count(entry.first)) return false;
        const float away = std::hypot(entry.second.X - playerX, entry.second.Y - playerY);
        return away < 80.f || (still && away < 120.f && before.count(entry.first));
    };
    const bool any = std::any_of(known.begin(), known.end(), gone);
    while (!known.empty()) {
        const auto last = std::max_element(known.begin(), known.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        if (!gone(*last)) break;
        known.erase(last);
    }
    return any;
}

// "Explosives left" goes up when one is taken back, also while the total is unknown and wherever it was.
class TakenBackWatch {
public:
    void Reset() { *this = {}; }
    // `newest`: id of the explosive placed last, 0 for none. True once the number has stood above the
    // lowest one seen since then, for two looks.
    bool Observe(int left, uint32_t newest) {
        if (newest != m_newest) {
            m_newest = newest;
            m_low = left;
            m_up = false;
            return false;
        }
        if (left <= m_low) {
            m_low = left;
            m_up = false;
            return false;
        }
        const bool again = m_up;
        m_up = true;
        return again && newest != 0;
    }

private:
    uint32_t m_newest = 0;
    int      m_low = 0;
    bool     m_up = false;
};

// `together`: the highest id each was ever listed beside. One that was there with the next explosive was not
// taken back before that was placed: when it is gone, the chain is going off.
// Which of `placed`, in order, was taken back although a later one is there: one the game does not list,
// so not one in `listed`. -1 when nothing tells. For certain it is one that has been missing beside the
// player for some scans (`missing`, by id), or one that the next was placed too far from: that one hangs
// on one before (or on `start`, the detonator). When the game counts one less than there are (`fewer`), it is the last one missing.
template <class Point, class Ids, class Scans>
int ReplacedOne(const std::vector<Point>& placed, const Point& start, const Ids& listed, const Scans& missing,
                const std::unordered_map<uint32_t, uint32_t>& together, float longest, bool fewer) {
    const int count = static_cast<int>(placed.size());
    const auto went = [&](int i) {   // off, not back
        const auto it = together.find(placed[i].Id);
        return i + 1 < count && it != together.end() && it->second >= placed[i + 1].Id;
    };
    for (int i = 0; i + 1 < count; ++i) {
        const Point& p = placed[i];
        if (listed.count(p.Id) || went(i)) continue;
        const auto scans = missing.find(p.Id);
        if (scans != missing.end() && scans->second >= 4) return i;
        const auto reaches = [&](const Point& from) {
            return std::hypot(placed[i + 1].X - from.X, placed[i + 1].Y - from.Y) <= longest;
        };
        if (!reaches(p) && (reaches(start) || std::any_of(placed.begin(), placed.begin() + i, reaches))) return i;
    }
    if (!fewer) return -1;
    for (int i = count - 1; i >= 0; --i) {
        if (!listed.count(placed[i].Id) && !went(i)) return i;
    }
    return count - 1;
}

// Which number to look for on the screen at the `tries`th search: the expected one every fourth time, else
// those above it in turn, as what the map does not tell of (the Atlas, tablets) adds explosives.
inline int NumberToTry(int tries, int expected) {
    if (tries % 4 == 0) return expected;
    return 1 + (expected + tries - tries / 4 - 1) % 40;
}

// The game's own "explosives left" number, set against the explosives seen on the ground. It gives
// the total, and tells an explosive taken back from one that is only out of sight.
class ChargeCounter {
public:
    int  Total() const { return m_total; }          // 0 until the number is trusted
    bool Trusted() const { return m_total > 0; }
    void Reset() { *this = {}; }

    // `placed`: explosives thought to be on the ground, `estimate`: the total worked out from the map.
    // Returns how many of them can be there, or -1 for no change.
    int Observe(int left, int placed, int estimate) {
        if (left + placed == estimate) m_total = estimate;
        if (!Trusted()) {
            if (m_sum == left + placed && m_left != left) {
                m_total = m_sum;                    // it went along with an explosive
            } else if (m_sum != left + placed) {
                m_sum = left + placed;
                m_left = left;
                m_looks = 1;
            } else if (++m_looks >= 4 && m_sum > estimate) {
                m_total = m_sum;                    // more than the map says, and it stands still
            }
            return -1;
        }
        const int there = m_total - left;
        if (there < 0) { Reset(); return -1; }
        // The number and the explosive do not change in the same moment: wait for a second look.
        const int off = there == placed ? 0 : there;
        const bool again = there != placed && m_off == there && m_offSeen;
        m_offSeen = there != placed;
        m_off = off;
        return again ? there : -1;
    }

private:
    int  m_total = 0;
    int  m_sum = -1;
    int  m_left = -1;
    int  m_looks = 0;
    int  m_off = 0;
    bool m_offSeen = false;
};

} // namespace ExpPlan
