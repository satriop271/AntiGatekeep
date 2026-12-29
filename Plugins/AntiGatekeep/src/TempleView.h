// Draws the temple plan: numbered markers on the game's own grid, and a small copy of the grid with
// the list of cards. Works from a finished plan; reads and decides nothing.
#pragma once

#include "TemplePlanner.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <tuple>
#include <vector>

namespace TempleView {

using Temple::Board;
using Temple::Phase;
using Temple::Plan;
using Temple::Room;
using Temple::Why;

// Where the grid is on the screen: the middle of tile A1, and the way to the next column and row.
struct Lattice {
    ImVec2 Origin, ColStep, RowStep;
    bool   Valid = false;

    ImVec2 Center(int cell) const {
        const float c = static_cast<float>(Temple::Col(cell)), r = static_cast<float>(Temple::Row(cell));
        return ImVec2(Origin.x + ColStep.x * c + RowStep.x * r, Origin.y + ColStep.y * c + RowStep.y * r);
    }
    std::array<ImVec2, 4> Corners(int cell, float size) const {
        const ImVec2 m = Center(cell);
        const ImVec2 a(ColStep.x * 0.5f * size, ColStep.y * 0.5f * size), b(RowStep.x * 0.5f * size, RowStep.y * 0.5f * size);
        return { ImVec2(m.x - a.x - b.x, m.y - a.y - b.y), ImVec2(m.x + a.x - b.x, m.y + a.y - b.y),
                 ImVec2(m.x + a.x + b.x, m.y + a.y + b.y), ImVec2(m.x - a.x + b.x, m.y - a.y + b.y) };
    }
    // The tile at a point of the screen, or -1.
    int TileAt(const ImVec2& at) const {
        const float area = ColStep.x * RowStep.y - ColStep.y * RowStep.x;
        if (area == 0.f) return -1;
        const float x = at.x - Origin.x, y = at.y - Origin.y;
        const float c = std::floor((x * RowStep.y - y * RowStep.x) / area + 0.5f), r = std::floor((y * ColStep.x - x * ColStep.y) / area + 0.5f);
        if (!(c >= 0.f && c < Temple::kSize && r >= 0.f && r < Temple::kSize)) return -1;
        return Temple::At(static_cast<int>(c), static_cast<int>(r));
    }
};

// The rooms' pictures, side by side in one image in the order of Temple::Room. Without the image the
// rooms are named instead.
struct Pictures {
    ImTextureID Image = ImTextureID{};

    static constexpr int kFirst = static_cast<int>(Room::Garrison);
    static constexpr int kCount = static_cast<int>(Room::Architect) - kFirst + 1;

    bool Has(Room room) const {
        const int at = static_cast<int>(room) - kFirst;
        return Image && at >= 0 && at < kCount;
    }
    void Draw(ImDrawList* dl, Room room, const ImVec2& center, float size, float alpha) const {
        const float at = static_cast<float>(static_cast<int>(room) - kFirst), half = size * 0.5f;
        dl->AddImage(Image, ImVec2(center.x - half, center.y - half), ImVec2(center.x + half, center.y + half),
                     ImVec2(at / kCount, 0.f), ImVec2((at + 0.98f) / kCount, 0.98f), ImGui::ColorConvertFloat4ToU32(ImVec4(1.f, 1.f, 1.f, alpha)));
    }
};

// A path as the game draws it: a crossing with an arm to every side it is open to.
inline void DrawPath(ImDrawList* dl, const Lattice& grid, const ImVec2& m, float scale, Temple::Sides open, float alpha) {
    const auto at = [&](float col, float row) {
        return ImVec2(m.x + (grid.ColStep.x * col + grid.RowStep.x * row) * scale, m.y + (grid.ColStep.y * col + grid.RowStep.y * row) * scale);
    };
    constexpr float w = 0.17f, end = 0.47f;
    const ImU32 ground = ImGui::ColorConvertFloat4ToU32(ImVec4(0.27f, 0.21f, 0.12f, alpha));
    const ImU32 edge = ImGui::ColorConvertFloat4ToU32(ImVec4(0.93f, 0.78f, 0.42f, alpha));
    const float thick = (std::max)(1.2f, std::hypot(grid.ColStep.x, grid.ColStep.y) * scale * 0.045f);
    dl->AddQuadFilled(at(-w, -w), at(w, -w), at(w, w), at(-w, w), ground);
    for (const auto& [side, dc, dr] : { std::tuple{ Temple::kLeft, -1.f, 0.f }, { Temple::kTop, 0.f, -1.f }, { Temple::kRight, 1.f, 0.f }, { Temple::kBottom, 0.f, 1.f } }) {
        // The two corners of the crossing on this side, and the same two at the arm's end.
        const ImVec2 a = at(dc * w - dr * w, dr * w + dc * w), b = at(dc * w + dr * w, dr * w - dc * w);
        if (!(open & side)) { dl->AddLine(a, b, edge, thick); continue; }
        const ImVec2 c = at(dc * end - dr * w, dr * end + dc * w), d = at(dc * end + dr * w, dr * end - dc * w);
        dl->AddQuadFilled(a, b, d, c, ground);
        dl->AddLine(a, c, edge, thick);
        dl->AddLine(b, d, edge, thick);
    }
}

inline ImVec4 WhyColor(Why why) {
    switch (why) {
        case Why::Chain:    return ImVec4(0.40f, 0.95f, 0.50f, 1.f);
        case Why::Road:     return ImVec4(1.00f, 0.84f, 0.35f, 1.f);
        case Why::Reach:
        case Why::Around:
        case Why::Close:
        case Why::Door:
        case Why::RoyalSpot:
        case Why::Royal:
        case Why::Block:    return ImVec4(1.00f, 0.55f, 0.25f, 1.f);
        case Why::Bait:
        case Why::SpyFight: return ImVec4(0.45f, 0.75f, 1.00f, 1.f);
        case Why::Sacrifice: return ImVec4(0.95f, 0.95f, 0.95f, 1.f);
        default:            return ImVec4(0.65f, 0.65f, 0.68f, 1.f);
    }
}

inline constexpr ImVec4 kRisk{ 1.00f, 0.42f, 0.55f, 1.f };     // can destabilize, and is needed
inline constexpr ImVec4 kSpare{ 0.95f, 0.95f, 0.95f, 1.f };    // can destabilize or be sacrificed

inline constexpr ImVec4 kMedal{ 0.95f, 0.76f, 0.30f, 1.f };   // rooms to raise with a medallion
inline constexpr ImVec4 kShield{ 0.35f, 0.95f, 0.95f, 1.f };   // rooms to protect with a medallion

inline const char* WhyText(Why why) {
    switch (why) {
        case Why::Chain:    return "snake";
        case Why::Road:     return "road";
        case Why::Reach:    return "way to the Architect";
        case Why::Door:     return "way to Atziri";
        case Why::Royal:    return "way to the Royal Access Chamber";
        case Why::RoyalSpot: return "closest free tile to Atziri";
        case Why::Enough:   return "leave: enough spare rooms, one more only has to be cleared";
        case Why::Around:   return "way around the red tile";
        case Why::Close:    return "closes the top, so that he can't move there";
        case Why::Block:    return "fills a tile he could move to";
        case Why::Bait:     return "bait";
        case Why::SpyFight: return "levels up your Spymaster";
        case Why::KeepSpy:  return "leave: would fight your tier 1 Spymaster";
        case Why::SpyDone:  return "leave: your Spymaster is tier 3";
        case Why::KeepSacrifice: return "leave: save it to change the snake's end at the Architect";
        case Why::Later:    return "leave: the line on the edge comes first";
        case Why::AfterRoad: return "leave: starts at the top, once the paths are there";
        case Why::NoPlace:  return "leave: no good tile";
        case Why::Sacrifice: return "sacrifice the room there";
    }
    return "";
}

inline ImU32 Tint(const ImVec4& c, float alpha) {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, alpha));
}

inline void Quad(ImDrawList* dl, const std::array<ImVec2, 4>& p, ImU32 fill, ImU32 line, float thick) {
    if (fill >> IM_COL32_A_SHIFT) dl->AddQuadFilled(p[0], p[1], p[2], p[3], fill);
    if (line >> IM_COL32_A_SHIFT) dl->AddQuad(p[0], p[1], p[2], p[3], line, thick);
}

inline void TextAt(ImDrawList* dl, const ImVec2& center, float size, ImU32 color, const char* text) {
    const ImVec2 box = ImGui::GetFont()->CalcTextSizeA(size, 1000.f, 0.f, text);
    const ImVec2 at(center.x - box.x * 0.5f, center.y - box.y * 0.5f);
    for (const ImVec2 off : { ImVec2(1.f, 1.f), ImVec2(-1.f, 1.f), ImVec2(1.f, -1.f), ImVec2(-1.f, -1.f) }) {
        dl->AddText(ImGui::GetFont(), size, ImVec2(at.x + off.x, at.y + off.y), IM_COL32(0, 0, 0, 220), text);
    }
    dl->AddText(ImGui::GetFont(), size, at, color, text);
}

// A dashed outline: a tile that can destabilize.
inline void Dashed(ImDrawList* dl, const std::array<ImVec2, 4>& p, const ImVec4& color, float alpha, float thick) {
    constexpr int kDashes = 4;
    for (size_t i = 0; i < p.size(); ++i) {
        const ImVec2 a = p[i], b = p[(i + 1) % p.size()];
        for (int d = 0; d < kDashes; ++d) {
            const float from = (d + 0.2f) / kDashes, to = (d + 0.8f) / kDashes;
            const ImVec2 x(a.x + (b.x - a.x) * from, a.y + (b.y - a.y) * from), y(a.x + (b.x - a.x) * to, a.y + (b.y - a.y) * to);
            dl->AddLine(x, y, IM_COL32(0, 0, 0, static_cast<int>(160.f * alpha)), thick + 2.f);
            dl->AddLine(x, y, Tint(color, alpha), thick);
        }
    }
}

inline std::string PhaseText(const Plan& plan) {
    switch (plan.Now) {
        case Phase::FindArchitect: return "I can't see the Architect on the grid";
        case Phase::MoveArchitect: return plan.Closing ? "Step 1: close the paths over the top" : plan.OnRoad ? "Step 1: get the Architect off the road" : "Step 1: move the Architect to the purple tile";
        case Phase::KillArchitect: return "Step 1: the purple tile is his only free spot";
        case Phase::BuildSnake:    return plan.Guide ? "Step 2: build the snake to the Architect" : "Build your layout";
        case Phase::SnakeDone:     return plan.Guide ? "Snake finished: don't kill the Architect" : "Your layout is finished";
        case Phase::ReachArchitect: return "Temple 1: build the way to the Architect";
        case Phase::TakeRoyal:     return "Temple 1: kill the Architect";
        case Phase::ReachDoor:     return "Temple 2: build the way to Atziri";
        case Phase::ReachRoyal:    return "Temple 2: join the Royal Access Chamber";
        case Phase::KillAtziri:    return "Temple 2: kill Atziri now";
    }
    return "";
}

// One line of advice below the heading.
// In simulated temples he got to his tile soonest when he was killed from about this chance on.
// Half the kills leave him where he is, so 50% is the most there is.
inline constexpr int kWorthATry = 15;
inline constexpr int kLikely = 25;

inline std::string AdviceText(const Plan& plan) {
    if (plan.Closing) {
        return "Don't kill him yet. First put paths on all the dashed orange tiles: that takes away the other tiles he could move to. The loop opens again when he moves.";
    }
    // With the top closed the purple tile is likely.
    if (plan.OnRoad && !(plan.ArchitectReachable && plan.Chance >= kLikely)) {
        return plan.ArchitectReachable ? "He stands where the paths to the top have to go. Kill him once, so that he moves away. He needn't land on purple this time."
                                       : "He stands where the paths to the top have to go. Put paths on the dashed orange tiles to reach him, then kill him once, so that he moves away.";
    }
    if (plan.LockChance > 0) return "Don't kill him yet. Lock the room marked Protect with Juatalotli's Medallion first, then kill him.";
    switch (plan.Now) {
        case Phase::KillArchitect:
            if (plan.ArchitectReachable && plan.Chance < kWorthATry) {
                return "Rooms fall before he moves, which can open other tiles for him. Add spare rooms first.";
            }
            return plan.ArchitectReachable ? "Kill him now. If he stays or lands somewhere else, repair what fell and try again."
                                           : "Build a way to him, then kill him.";
        case Phase::MoveArchitect:
            if (!Temple::ArchitectFits(plan.Goal)) return "He can never stand on the purple tile: only on the four rows nearest to Atziri. Change your layout.";
            if (Temple::Near(plan.Goal, plan.Architect)) {
                return "He stands beside the purple tile and can't step onto it. Kill him once, so that he moves away first.";
            }
            if (plan.Held) {
                return plan.Around.empty() ? "The red tile can't fall: the way to the Architect goes over it, and there is no way around. Kill him: once he moves away, it can fall."
                                           : "The red tile can't fall: the way to the Architect goes over it. Put paths on the dashed orange tiles, then it can.";
            }
            if (!plan.Around.empty()) return "Don't kill him yet. The red tile only falls once the paths behind it have another way: put paths on the dashed orange tiles.";
            if (!plan.MustFall.empty()) return "Don't kill him yet. The red crossed tiles have to fall first.";
            if (!plan.ArchitectReachable) return "Build a way to the Architect, and fill the small orange tiles, with rooms or paths: he could still move there.";
            return plan.Chance >= kWorthATry
                ? "Killing him is worth a try now. Filling more of the small orange tiles first makes it likelier."
                : "Don't kill him yet. Fill the small orange tiles first, with rooms or paths: he could still move there.";
        case Phase::BuildSnake:
            if (!plan.MustFall.empty()) return "The red crossed tiles are in the way. Wait until they fall.";
            return plan.Goal < 0 ? "Your layout has no Architect, so he can stay where he is." : "Don't kill the Architect any more.";
        case Phase::SnakeDone:
            return plan.BaitCount < 9 ? "Add bait: keep at least 9 spare rooms." : "Keep the bait topped up.";
        case Phase::ReachArchitect: return "Put paths on the dashed orange tiles; the last one can be any room. He gives you the Royal Access Chamber.";
        case Phase::TakeRoyal:
            return "Clear half of the rooms, then kill him. Put the Royal Access Chamber on the tile he offers closest to your path. It needs a temple of level 75 or higher.";
        case Phase::ReachDoor:
            return plan.Exposed ? "Don't run the temple yet: the Royal Access Chamber is joined and Atziri isn't, so it would be lost for nothing."
                                : "Don't join the Royal Access Chamber yet. It is lost when you leave, so her door comes first.";
        case Phase::ReachRoyal:    return "The way to Atziri stands. Now join the chamber, with a path or any room as the last tile. It opens her door.";
        case Phase::KillAtziri:    return "Clear half of the rooms and visit the Royal Access Chamber, then kill her. Skip the Architect in this run: killing both costs most of the temple.";
        default: return "";
    }
}

inline bool Contains(const std::vector<int>& cells, int cell) {
    return std::find(cells.begin(), cells.end(), cell) != cells.end();
}

// The tile of a step that is pointed at: bright, with a ring that closes in on it.
inline void Highlight(ImDrawList* dl, const Lattice& grid, int cell, float time) {
    const float wave = time * 1.2f - std::floor(time * 1.2f);
    Quad(dl, grid.Corners(cell, 1.00f), IM_COL32(255, 255, 255, 60), IM_COL32(255, 255, 255, 255), 4.f);
    Quad(dl, grid.Corners(cell, 2.40f - 1.40f * wave), 0, IM_COL32(255, 255, 255, static_cast<int>(60.f + 180.f * wave)), 3.f);
}

// The game's grid is under this: only what to do is drawn, so the rooms stay readable. While `focus`
// names tiles, they stand out and everything else fades.
inline void DrawOnGame(ImDrawList* dl, const Lattice& grid, const Plan& plan, const Pictures& pictures, const std::vector<int>& focus, float time, bool markLoose) {
    const float tile = std::hypot(grid.ColStep.x, grid.ColStep.y);
    const float pulse = 0.5f + 0.5f * std::sin(time * 4.f);
    const auto strength = [&](int cell) { return focus.empty() || Contains(focus, cell) ? 1.f : 0.25f; };
    const auto ink = [](int r, int g, int b, float alpha) { return IM_COL32(r, g, b, static_cast<int>(alpha)); };
    if (plan.Now == Phase::MoveArchitect || plan.Now == Phase::KillArchitect) {
        const ImVec4 purple(0.80f, 0.45f, 1.00f, 1.f);
        const float a = strength(plan.Goal);
        Quad(dl, grid.Corners(plan.Goal, 0.86f), Tint(purple, 0.18f * a), Tint(purple, 0.95f * a), 3.f);
        const ImVec2 at = grid.Center(plan.Goal);
        if (pictures.Has(Room::Architect)) pictures.Draw(dl, Room::Architect, at, tile * 0.75f, 0.55f * a);
        if (a == 1.f) TextAt(dl, ImVec2(at.x, at.y + tile * 0.30f), tile * 0.24f, Tint(purple, 1.f), "Architect");
        for (const int c : plan.OpenSpots) Quad(dl, grid.Corners(c, 0.55f), 0, Tint(WhyColor(Why::Block), 0.55f * strength(c)), 1.5f);
    }
    for (const int c : plan.MustFall) {
        const auto p = grid.Corners(c, 0.80f);
        const float a = strength(c);
        Quad(dl, p, 0, ink(255, 80, 80, 190.f * a), 2.f);
        dl->AddLine(p[0], p[2], ink(255, 80, 80, 130.f * a), 2.f);
        dl->AddLine(p[1], p[3], ink(255, 80, 80, 130.f * a), 2.f);
    }
    for (size_t i = 0; i < plan.Around.size(); ++i) {
        const int c = plan.AroundAt[i];
        DrawPath(dl, grid, grid.Center(c), 0.88f, plan.Around[i].Open, 0.55f * strength(c));
        Dashed(dl, grid.Corners(c, 0.90f), WhyColor(Why::Around), strength(c), 3.f);
    }
    if (markLoose) {
        for (const int c : plan.AtRisk) Dashed(dl, grid.Corners(c, 0.92f), kRisk, strength(c), 3.f);
        for (const int c : plan.Spare) Dashed(dl, grid.Corners(c, 0.92f), kSpare, strength(c), 2.f);
    }
    if (plan.Rush) {
        const ImVec2 door = grid.Center(Temple::kDoor);
        TextAt(dl, ImVec2(door.x - grid.RowStep.x, door.y - grid.RowStep.y), tile * 0.30f, Tint(kRisk, 1.f), "Atziri");
    }
    int number = 0;
    for (const auto& m : plan.Moves) {
        if (m.Where < 0) continue;
        ++number;
        const ImVec4 color = WhyColor(m.Reason);
        const bool next = number == 1;
        const float a = strength(m.Where);
        Quad(dl, grid.Corners(m.Where, 0.90f), Tint(color, (next ? 0.25f + 0.20f * pulse : 0.20f) * a), Tint(color, a), next ? 4.f : 2.5f);
        const ImVec2 at = grid.Center(m.Where);
        const std::string order = std::to_string(number);
        if (m.Kind == Room::Path || pictures.Has(m.Kind)) {
            if (m.Kind == Room::Path) DrawPath(dl, grid, at, 0.88f, m.Open, a);
            else pictures.Draw(dl, m.Kind, at, tile * 0.80f, a);
            if (a < 1.f) continue;
            const ImVec2 badge(at.x - tile * 0.36f, at.y - tile * 0.20f);
            dl->AddCircleFilled(badge, tile * 0.19f, IM_COL32(15, 15, 18, 235), 20);
            dl->AddCircle(badge, tile * 0.19f, Tint(color, 1.f), 20, 2.f);
            TextAt(dl, badge, tile * 0.28f, IM_COL32(255, 255, 255, 255), order.c_str());
        } else if (a == 1.f) {
            TextAt(dl, ImVec2(at.x, at.y - tile * 0.13f), tile * 0.40f, IM_COL32(255, 255, 255, 255), order.c_str());
            TextAt(dl, ImVec2(at.x, at.y + tile * 0.20f), tile * 0.24f, Tint(color, 1.f), Temple::Info(m.Kind).Short);
        }
    }
    for (const int c : plan.Locked) {
        Quad(dl, grid.Corners(c, 0.92f), 0, Tint(kShield, strength(c)), 2.5f);
        const ImVec2 at = grid.Center(c);
        TextAt(dl, ImVec2(at.x, at.y + tile * 0.30f), tile * 0.22f, Tint(kShield, 1.f), "Locked");
    }
    for (const int c : plan.Protect) {
        const float a = strength(c);
        for (const float size : { 1.00f, 0.84f }) Quad(dl, grid.Corners(c, size), 0, Tint(kShield, a), 2.5f);
        const ImVec2 at = grid.Center(c);
        if (a == 1.f) TextAt(dl, ImVec2(at.x, at.y + tile * 0.30f), tile * 0.22f, Tint(kShield, 1.f), "Protect");
    }
    for (const int c : focus) Highlight(dl, grid, c, time);
}

// The small copy: the rooms there are, the snake to come (dim), and the numbered cards.
using Temple::HasTier;

inline const char* TierText(int tier) {
    static constexpr const char* kTiers[] = { "I", "II", "III", "IV" };
    return kTiers[std::clamp(tier, 1, 4) - 1];
}

inline ImU32 TierColor(int tier) {
    static constexpr ImU32 kColors[] = { IM_COL32(200, 200, 205, 255), IM_COL32(255, 235, 170, 255), IM_COL32(255, 185, 80, 255), IM_COL32(255, 120, 90, 255) };
    return kColors[std::clamp(tier, 1, 4) - 1];
}

// "Barracks (tier II)": the name the game gives the room at its tier.
inline std::string NameWithTier(Room room, int tier) {
    const auto& info = Temple::Info(room);
    const char* own = HasTier(room) ? info.Tiers[static_cast<size_t>(std::clamp(tier, 1, 4) - 1)] : info.Tiers[0];
    std::string name = own ? own : info.Name;
    if (HasTier(room)) name += std::string(" (tier ") + TierText(tier) + ")";
    return name;
}

inline void DrawTier(ImDrawList* dl, const Lattice& grid, int cell, const Temple::Tile& tile) {
    if (!HasTier(tile.Kind)) return;
    const float size = std::hypot(grid.ColStep.x, grid.ColStep.y);
    const ImVec2 at = grid.Center(cell);
    TextAt(dl, ImVec2(at.x + size * 0.24f, at.y + size * 0.20f), size * 0.52f, TierColor(tile.Tier), TierText(tile.Tier));
}

// The passage between two joined tiles, across the gap between them.
inline void DrawLink(ImDrawList* dl, const Lattice& grid, int a, int b, float alpha) {
    const ImVec2 from = grid.Center(a), to = grid.Center(b), way(to.x - from.x, to.y - from.y);
    const bool column = Temple::Row(a) == Temple::Row(b);             // the edge the passage goes through
    const ImVec2 along = column ? grid.RowStep : grid.ColStep;
    const auto at = [&](float t, float side) { return ImVec2(from.x + way.x * t + along.x * side, from.y + way.y * t + along.y * side); };
    constexpr float w = 0.15f, start = 0.34f, end = 0.66f;
    const ImU32 ground = ImGui::ColorConvertFloat4ToU32(ImVec4(0.27f, 0.21f, 0.12f, alpha));
    const ImU32 edge = ImGui::ColorConvertFloat4ToU32(ImVec4(0.93f, 0.78f, 0.42f, alpha));
    const float thick = (std::max)(1.2f, std::hypot(grid.ColStep.x, grid.ColStep.y) * 0.045f);
    dl->AddQuadFilled(at(start, -w), at(end, -w), at(end, w), at(start, w), ground);
    dl->AddLine(at(start, -w), at(end, -w), edge, thick);
    dl->AddLine(at(start, w), at(end, w), edge, thick);
}

// All passages of a board. With a layout to reach, also its passages to come, dim.
inline void DrawLinks(ImDrawList* dl, const Lattice& grid, const Board& board, const Board* target) {
    const auto fits = [&](int c) { return board[c].Kind == Room::Empty || Temple::SameRoom(board[c].Kind, (*target)[c].Kind); };
    for (int a = 0; a < Temple::kCells; ++a) {
        for (const int b : Temple::Neighbours(a)) {
            if (b < a) continue;
            if (Temple::Joined(board, a, b)) DrawLink(dl, grid, a, b, 1.f);
            else if (target && (board[a].Kind == Room::Empty || board[b].Kind == Room::Empty) && fits(a) && fits(b) && Temple::Joined(*target, a, b)) DrawLink(dl, grid, a, b, 0.40f);
        }
    }
}

// Quipolatl's Medallion: a golden diamond with an arrow up, at the top left of the tile.
inline void DrawMedal(ImDrawList* dl, const Lattice& grid, int cell, float strength) {
    const float tile = std::hypot(grid.ColStep.x, grid.ColStep.y), r = tile * 0.19f;
    const ImVec2 at(grid.Center(cell).x - tile * 0.27f, grid.Center(cell).y - tile * 0.22f);
    const auto tint = [&](int red, int green, int blue) { return IM_COL32(red, green, blue, static_cast<int>(255.f * strength)); };
    const ImVec2 p[] = { { at.x, at.y - r }, { at.x + r, at.y }, { at.x, at.y + r }, { at.x - r, at.y } };
    dl->AddConvexPolyFilled(p, 4, tint(235, 185, 60));
    dl->AddPolyline(p, 4, tint(40, 26, 5), ImDrawFlags_Closed, 1.f);
    dl->AddTriangleFilled(ImVec2(at.x - r * 0.45f, at.y + r * 0.25f), ImVec2(at.x, at.y - r * 0.55f), ImVec2(at.x + r * 0.45f, at.y + r * 0.25f), tint(60, 38, 5));
}

// The rooms that stand in place and have every tier their neighbours can give: a medallion is next.
inline std::vector<int> MedalsNow(const Board& board, const Board& target) {
    std::vector<int> out;
    for (int c = 0; c < Temple::kCells; ++c) {
        if (target[c].Medal && Temple::SameRoom(board[c].Kind, target[c].Kind) && board[c].Tier == target[c].Tier - 1) out.push_back(c);
    }
    return out;
}

inline void DrawSmallBoard(ImDrawList* dl, const Lattice& grid, const Board& board, const Temple::Planner& planner, const Plan& plan,
                           const Pictures& pictures, bool markLoose) {
    const float tile = std::hypot(grid.ColStep.x, grid.ColStep.y);
    std::array<std::pair<ImU32, const char*>, Temple::kCells> labels;
    for (int c = 0; c < Temple::kCells; ++c) {
        const Room have = board[c].Kind, want = planner.Wanted(c);
        const auto p = grid.Corners(c, 0.92f);
        const bool fits = want != Room::Empty && Temple::SameRoom(have, want);
        ImU32 fill = IM_COL32(24, 25, 30, 200), text = IM_COL32(220, 220, 220, 255);
        const char* label = "";
        if (have == Room::Empty) {
            if (want != Room::Empty) { fill = IM_COL32(26, 48, 34, 210); text = IM_COL32(110, 150, 120, 255); label = Temple::Info(want).Short; }
        } else {
            label = Temple::Info(have).Short;
            if (have == Room::Architect)  fill = IM_COL32(120, 55, 150, 235);
            else if (fits)                fill = IM_COL32(35, 110, 60, 235);
            else if (have == Room::Path)  fill = IM_COL32(88, 78, 48, 235);
            else                          fill = IM_COL32(52, 62, 88, 235);
        }
        Quad(dl, p, fill, IM_COL32(70, 72, 82, 160), 1.f);
        labels[c] = { text, label };
    }
    DrawLinks(dl, grid, board, &planner.Target());
    for (int c = 0; c < Temple::kCells; ++c) {
        const Room have = board[c].Kind, shown = have == Room::Empty ? planner.Wanted(c) : have;
        const auto& [text, label] = labels[c];
        if (have == Room::Path) DrawPath(dl, grid, grid.Center(c), 0.92f, board[c].Open, 0.8f);
        else if (pictures.Has(shown)) pictures.Draw(dl, shown, grid.Center(c), tile * 0.85f, have == Room::Empty ? 0.42f : 1.f);
        else if (*label) TextAt(dl, grid.Center(c), tile * 0.27f, text, label);
    }
    if (plan.Goal >= 0 && plan.Architect != plan.Goal) Quad(dl, grid.Corners(plan.Goal, 0.92f), 0, IM_COL32(205, 115, 255, 255), 2.f);
    for (const int c : plan.MustFall) Quad(dl, grid.Corners(c, 0.92f), 0, IM_COL32(255, 80, 80, 230), 2.f);
    for (size_t i = 0; i < plan.Around.size(); ++i) {
        DrawPath(dl, grid, grid.Center(plan.AroundAt[i]), 0.86f, plan.Around[i].Open, 0.8f);
        Dashed(dl, grid.Corners(plan.AroundAt[i], 0.86f), WhyColor(Why::Around), 1.f, 1.5f);
    }
    if (markLoose) {
        for (const int c : plan.AtRisk) Dashed(dl, grid.Corners(c, 0.86f), kRisk, 1.f, 1.5f);
        for (const int c : plan.Spare) Dashed(dl, grid.Corners(c, 0.86f), kSpare, 1.f, 1.5f);
    }
    for (int c = 0; c < Temple::kCells; ++c) {              // over the dashes, or they hide it
        DrawTier(dl, grid, c, board[c].Kind == Room::Empty ? planner.Target()[c] : board[c]);     // an empty tile: the tier to reach
        const Temple::Tile& target = planner.Target()[c];
        if (target.Medal && board[c].Kind == Room::Empty) DrawMedal(dl, grid, c, 0.55f);
    }
    for (const int c : MedalsNow(board, planner.Target())) DrawMedal(dl, grid, c, 1.f);
    int number = 0;
    for (const auto& m : plan.Moves) {
        if (m.Where < 0) continue;
        const ImVec4 color = WhyColor(m.Reason);
        Quad(dl, grid.Corners(m.Where, 0.92f), Tint(color, 0.45f), Tint(color, 1.f), 2.f);
        TextAt(dl, grid.Center(m.Where), tile * 0.50f, IM_COL32(255, 255, 255, 255), std::to_string(++number).c_str());
    }
}

// Whether the mouse is on the line drawn last. The window lets the mouse through to the game, so ImGui
// itself never calls it hovered.
inline bool PointedAt() {
    const ImVec2 mouse = ImGui::GetIO().MousePos, from = ImGui::GetItemRectMin(), to = ImGui::GetItemRectMax();
    if (mouse.x < from.x || mouse.x >= to.x || mouse.y < from.y || mouse.y >= to.y + ImGui::GetStyle().ItemSpacing.y) return false;
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(from.x - 3.f, from.y - 1.f), ImVec2(to.x + 3.f, to.y + 1.f), IM_COL32(255, 255, 255, 30), 3.f);
    return true;
}

// One line per card: its number, picture and name, and below that what it is for. Then the medallions
// to use. A line that the mouse is on puts its tile into `pointed`.
inline void DrawCards(const Board& after, const Board& target, const Plan& plan, const Pictures& pictures, std::vector<int>& pointed) {
    struct Line { std::string Lead; Room Kind; std::string Name, Text; ImVec4 Color; int Where; Temple::Sides Open = Temple::kAllSides; };
    std::vector<Line> lines;
    int number = 0;
    for (const auto& m : plan.Moves) {
        std::string goal;
        if (m.Reason == Why::Bait && plan.Now < Phase::BuildSnake && plan.ArchitectReachable) goal = ": falls first when you kill the Architect";
        if (m.Reason == Why::Chain && target[m.Where].Tier > 1) goal = std::string(", to reach tier ") + TierText(target[m.Where].Tier) + (target[m.Where].Medal ? " with a medallion" : "");
        lines.push_back({ m.Where < 0 ? "-" : std::to_string(++number), m.Kind, NameWithTier(m.Kind, 1),
                          std::string(m.Kind == Room::Sacrifice && m.Where < 0 && m.Reason != Why::KeepSacrifice ? "leave: no spare room to give up" : WhyText(m.Reason)) + goal + (m.Medallion ? ", from your medallion" : "") + (m.Loop ? ", a loop for now" : ""), WhyColor(m.Reason), m.Where, m.Open });
    }
    if (lines.empty()) ImGui::TextColored(ImVec4(0.65f, 0.65f, 0.70f, 1.f), "No room cards to place");
    for (const int c : plan.Protect) lines.push_back({ "+", after[c].Kind, NameWithTier(after[c].Kind, after[c].Tier), plan.LockChance > 0 ? "lock it with Juatalotli's Medallion, then kill the Architect" : "protect it with Juatalotli's Medallion", kShield, c });

    const float line = ImGui::GetTextLineHeight(), size = line * 2.f, left = line * 1.3f;
    float wide = 0.f;                                       // all lines alike, so the mouse finds them anywhere
    for (const auto& l : lines) wide = (std::max)({ wide, ImGui::CalcTextSize(l.Name.c_str()).x, ImGui::CalcTextSize(l.Text.c_str()).x });
    for (const auto& l : lines) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddText(ImVec2(at.x, at.y + line * 0.5f), Tint(l.Color, 1.f), l.Lead.c_str());
        const ImVec2 middle(at.x + left + size * 0.5f, at.y + size * 0.5f);
        const Lattice own{ middle, ImVec2(size * 0.52f, size * 0.45f), ImVec2(-size * 0.52f, size * 0.45f), true };
        if (l.Kind == Room::Path) DrawPath(dl, own, middle, 1.f, l.Open, l.Where < 0 ? 0.5f : 1.f);
        else if (pictures.Has(l.Kind)) pictures.Draw(dl, l.Kind, middle, size, l.Where < 0 ? 0.5f : 1.f);
        else TextAt(dl, middle, line * 0.8f, IM_COL32(200, 185, 140, 255), Temple::Info(l.Kind).Short);
        const float text = at.x + left + size + line * 0.4f;
        dl->AddText(ImVec2(text, at.y), IM_COL32(235, 235, 235, 255), l.Name.c_str());
        dl->AddText(ImVec2(text, at.y + line), Tint(l.Color, 0.85f), l.Text.c_str());
        ImGui::Dummy(ImVec2(text - at.x + wide, size));
        if (l.Where >= 0 && PointedAt()) pointed = { l.Where };
    }
}

// What stands on a tile of the small board, and what the layout wants there.
inline void MedalLine(const Temple::Tile& target) {
    ImGui::TextColored(kMedal, "Tier %s from its neighbours, tier %s with Quipolatl's Medallion", TierText(target.Tier - 1), TierText(target.Tier));
}

inline void DrawTileTip(const Board& board, const Temple::Planner& planner, int cell) {
    const Room have = board[cell].Kind, want = planner.Wanted(cell);
    if (have == Room::Empty && want == Room::Empty) return;
    ImGui::BeginTooltip();
    ImGui::TextUnformatted(have == Room::Empty ? "Empty" : NameWithTier(have, board[cell].Tier).c_str());
    const Temple::Tile& target = planner.Target()[cell];
    if (want != Room::Empty && !(Temple::SameRoom(have, want) && (!HasTier(have) || board[cell].Tier >= target.Tier)))
        ImGui::TextColored(WhyColor(Why::Chain), "To reach: %s, %s", Temple::Info(target.Kind).Name, NameWithTier(target.Kind, target.Tier).c_str());
    if (target.Medal && board[cell].Tier < target.Tier) MedalLine(target);
    ImGui::EndTooltip();
}

// The finished layout on its own. Returns the tile the mouse is on, -1 for none.
inline int DrawFinished(const Board& target, const Pictures& pictures, float across) {
    const float half = across / 20.f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const Lattice grid{ ImVec2(at.x + across * 0.5f, at.y + half * 1.2f), ImVec2(half, half), ImVec2(-half, half), true };
    const float tile = std::hypot(half, half);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int c = 0; c < Temple::kCells; ++c) {
        const Room room = target[c].Kind;
        const ImU32 fill = room == Room::Empty ? IM_COL32(24, 25, 30, 200) : room == Room::Architect ? IM_COL32(120, 55, 150, 235)
                         : room == Room::Path ? IM_COL32(88, 78, 48, 235) : IM_COL32(35, 110, 60, 235);
        Quad(dl, grid.Corners(c, 0.92f), fill, IM_COL32(70, 72, 82, 160), 1.f);
    }
    DrawLinks(dl, grid, target, nullptr);
    for (int c = 0; c < Temple::kCells; ++c) {
        const Room room = target[c].Kind;
        if (room == Room::Path) DrawPath(dl, grid, grid.Center(c), 0.92f, target[c].Open, 0.8f);
        else if (pictures.Has(room)) pictures.Draw(dl, room, grid.Center(c), tile * 0.85f, 1.f);
        else if (room != Room::Empty) TextAt(dl, grid.Center(c), tile * 0.27f, IM_COL32(220, 220, 220, 255), Temple::Info(room).Short);
        DrawTier(dl, grid, c, target[c]);
        if (target[c].Medal) DrawMedal(dl, grid, c, 1.f);
    }
    ImGui::Dummy(ImVec2(across, half * 18.2f));
    const int cell = grid.TileAt(ImGui::GetIO().MousePos);
    if (cell < 0 || target[cell].Kind == Room::Empty) return -1;
    Quad(dl, grid.Corners(cell, 0.92f), 0, IM_COL32(255, 255, 255, 230), 2.f);
    ImGui::BeginTooltip();
    ImGui::Text("%s, %s", Temple::Info(target[cell].Kind).Name, NameWithTier(target[cell].Kind, target[cell].Tier).c_str());
    if (target[cell].Medal) MedalLine(target[cell]);
    ImGui::EndTooltip();
    return cell;
}

// The contents of the plan's window. `focus`: the tiles to highlight now. Returns those the mouse asks for.
// The small copy is on the left, the cards on the right.
inline std::vector<int> DrawWindow(const Board& board, const Temple::Planner& planner, const Plan& plan, const Pictures& pictures,
                                   const std::vector<int>& focus, float time, bool withBoard, bool markLoose, const Temple::AtlasPoints& points,
                                   float zoom = 1.f) {
    std::vector<int> pointed;
    ImGui::TextColored(ImVec4(1.00f, 0.84f, 0.45f, 1.f), "%s", PhaseText(plan).c_str());
    if (PointedAt() && plan.Now < Phase::BuildSnake) pointed = { plan.Goal };
    const float width = ImGui::GetFontSize() * 23.f;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width * (withBoard ? 1.8f : 1.f));
    ImGui::TextUnformatted(AdviceText(plan).c_str());
    ImGui::PopTextWrapPos();
    if (PointedAt()) pointed = !plan.Around.empty() ? plan.AroundAt : !plan.MustFall.empty() ? plan.MustFall : plan.OpenSpots;
    const ImVec4 grey(0.65f, 0.65f, 0.70f, 1.f);
    if (plan.Goal >= 0 && (plan.Now == Phase::MoveArchitect || plan.Now == Phase::KillArchitect)) {
        ImGui::TextColored(plan.Chance >= kLikely ? WhyColor(Why::Chain) : grey, "If you kill him now: about %d%% to land on purple, %d%% to stay", plan.Chance, Temple::kStays);
        if (PointedAt()) pointed = { plan.Goal };
        if (!plan.Locked.empty()) {
            ImGui::TextColored(kShield, "That counts your lock on the room marked Locked");
            if (PointedAt()) pointed = plan.Locked;
        }
        if (plan.LockChance > 0) {
            ImGui::TextColored(kShield, "With the lock on the marked room%s: about %d%%", plan.Protect.size() == 1 ? "" : "s", plan.LockChance);
            if (PointedAt()) pointed = plan.Protect;
        }
    }
    if (plan.Rush) {
        const int kills = Temple::KillsLeft(points);
        if (kills < 0)       ImGui::TextColored(grey, "Open the temple part of your atlas tree once: I count your points there");
        else if (kills == 0) ImGui::TextColored(WhyColor(Why::Chain), "Temple points %d/%d: full. You can go back to a snake", points.Spent, points.Total);
        else                 ImGui::TextColored(WhyColor(Why::Chain), "Temple points %d/%d: %d more Atziri kill%s", points.Spent, points.Total, kills, kills == 1 ? "" : "s");
    }
    if (plan.LineDone < plan.LineSize) ImGui::TextColored(kMedal, "First paths, then Smithies and Golem Works from the top: %d of %d stand", plan.LineDone, plan.LineSize);
    if (!plan.Rush) ImGui::TextColored(grey, plan.Guide ? "Snake %d/%d" : "Rooms %d/%d", plan.ChainDone, plan.ChainSize);
    if (markLoose) {
        ImGui::TextColored(grey, "Falls when you close: about %d, with the Architect or Atziri killed about %d", plan.LostOnClosing, plan.LostWithBoss);
        ImGui::TextColored(grey, "Can destabilize:");
        ImGui::SameLine();
        ImGui::TextColored(plan.AtRisk.empty() ? grey : kRisk, "%d needed", static_cast<int>(plan.AtRisk.size()));
        if (PointedAt()) pointed = plan.AtRisk;
        ImGui::SameLine();
        ImGui::TextColored(kSpare, "%d spare", static_cast<int>(plan.Spare.size()));
        if (PointedAt()) pointed = plan.Spare;
        if (!plan.Spare.empty()) {
            const Temple::Tile& best = board[plan.Spare.front()];
            ImGui::TextColored(kSpare, "Safe to sacrifice: the spare ones, best is %s", NameWithTier(best.Kind, best.Tier).c_str());
            if (PointedAt()) pointed = { plan.Spare.front() };
        } else {
            ImGui::TextColored(grey, "Safe to sacrifice: nothing yet");
        }
    }
    if (const auto medals = MedalsNow(board, planner.Target()); !medals.empty()) {
        ImGui::TextColored(kMedal, "Quipolatl's Medallion (tier up): %d room%s ready for it", static_cast<int>(medals.size()), medals.size() == 1 ? "" : "s");
        if (PointedAt()) pointed = medals;
    }
    if (withBoard) {
        const float across = width * zoom, half = across / 20.f;                    // half of a tile's diagonal
        const ImVec2 at = ImGui::GetCursorScreenPos();
        Lattice grid;
        grid.Origin = ImVec2(at.x + across * 0.5f, at.y + half * 1.2f);
        grid.ColStep = ImVec2(half, half);
        grid.RowStep = ImVec2(-half, half);
        grid.Valid = true;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawSmallBoard(dl, grid, board, planner, plan, pictures, markLoose);
        for (const int c : focus) Highlight(dl, grid, c, time);
        ImGui::Dummy(ImVec2(across, half * 18.2f));
        if (const int c = grid.TileAt(ImGui::GetIO().MousePos); c >= 0) DrawTileTip(board, planner, c);
        ImGui::SameLine();
    }
    ImGui::BeginGroup();
    DrawCards(planner.After(), planner.Target(), plan, pictures, pointed);
    ImGui::EndGroup();
    return pointed;
}

} // namespace TempleView
