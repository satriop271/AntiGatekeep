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

inline ImVec4 WhyColor(Why why) {
    switch (why) {
        case Why::Chain:    return ImVec4(0.40f, 0.95f, 0.50f, 1.f);
        case Why::Road:     return ImVec4(1.00f, 0.84f, 0.35f, 1.f);
        case Why::Reach:
        case Why::Block:    return ImVec4(1.00f, 0.55f, 0.25f, 1.f);
        case Why::Bait:
        case Why::SpyFight: return ImVec4(0.45f, 0.75f, 1.00f, 1.f);
        default:            return ImVec4(0.65f, 0.65f, 0.68f, 1.f);
    }
}

inline const char* WhyText(Why why) {
    switch (why) {
        case Why::Chain:    return "snake";
        case Why::Road:     return "road";
        case Why::Reach:    return "way to the Architect";
        case Why::Block:    return "blocks the Architect";
        case Why::Bait:     return "bait";
        case Why::SpyFight: return "levels up your Spymaster";
        case Why::KeepSpy:  return "leave: would fight your tier 1 Spymaster";
        case Why::SpyDone:  return "leave: your Spymaster is tier 3";
        case Why::NoPlace:  return "leave: no good tile";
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

inline std::string PhaseText(const Plan& plan) {
    switch (plan.Now) {
        case Phase::FindArchitect: return "I can't see the Architect on the grid";
        case Phase::MoveArchitect: return "Step 1: move the Architect from " + Temple::CellName(plan.Architect) + " to F4";
        case Phase::KillArchitect: return "Step 1: F4 is his only free spot";
        case Phase::BuildSnake:    return "Step 2: build the snake to the Architect";
        case Phase::SnakeDone:     return "Snake finished: don't kill the Architect";
    }
    return "";
}

// One line of advice below the heading.
inline std::string AdviceText(const Plan& plan) {
    const auto names = [](const std::vector<int>& cells, size_t most) {
        std::string out;
        for (size_t i = 0; i < cells.size() && i < most; ++i) out += (i ? ", " : "") + Temple::CellName(cells[i]);
        if (cells.size() > most) out += " +" + std::to_string(cells.size() - most);
        return out;
    };
    switch (plan.Now) {
        case Phase::KillArchitect:
            return plan.ArchitectReachable ? "Kill him now. He may stay where he is: then try again."
                                           : "Build a way to him, then kill him.";
        case Phase::MoveArchitect:
            if (!plan.MustFall.empty()) return "Don't kill him yet. These have to fall first: " + names(plan.MustFall, 6);
            return "Don't kill him yet. Other free spots: " + names(plan.OpenSpots, 8);
        case Phase::BuildSnake:
            if (!plan.MustFall.empty()) return "In the way, wait until they fall: " + names(plan.MustFall, 8);
            return "Don't kill the Architect any more.";
        case Phase::SnakeDone:
            return plan.BaitCount < 9 ? "Add bait: keep at least 9 spare rooms." : "Keep the bait topped up.";
        default: return "";
    }
}

// The game's grid is under this: only what to do is drawn, so the rooms stay readable.
inline void DrawOnGame(ImDrawList* dl, const Lattice& grid, const Plan& plan, const Pictures& pictures, float time) {
    const float tile = std::hypot(grid.ColStep.x, grid.ColStep.y);
    const float pulse = 0.5f + 0.5f * std::sin(time * 4.f);
    if (plan.Now == Phase::MoveArchitect || plan.Now == Phase::KillArchitect) {
        const ImVec4 purple(0.80f, 0.45f, 1.00f, 1.f);
        Quad(dl, grid.Corners(Temple::kGoal, 0.86f), Tint(purple, 0.18f), Tint(purple, 0.95f), 3.f);
        const ImVec2 at = grid.Center(Temple::kGoal);
        if (pictures.Has(Room::Architect)) pictures.Draw(dl, Room::Architect, at, tile * 0.75f, 0.55f);
        TextAt(dl, ImVec2(at.x, at.y + tile * 0.30f), tile * 0.24f, Tint(purple, 1.f), "Architect");
        for (const int c : plan.OpenSpots) Quad(dl, grid.Corners(c, 0.55f), 0, Tint(WhyColor(Why::Block), 0.55f), 1.5f);
    }
    for (const int c : plan.MustFall) {
        const auto p = grid.Corners(c, 0.80f);
        Quad(dl, p, 0, IM_COL32(255, 80, 80, 190), 2.f);
        dl->AddLine(p[0], p[2], IM_COL32(255, 80, 80, 130), 2.f);
        dl->AddLine(p[1], p[3], IM_COL32(255, 80, 80, 130), 2.f);
    }
    int number = 0;
    for (const auto& m : plan.Moves) {
        if (m.Where < 0) continue;
        ++number;
        const ImVec4 color = WhyColor(m.Reason);
        const bool next = number == 1;
        Quad(dl, grid.Corners(m.Where, 0.90f), Tint(color, next ? 0.25f + 0.20f * pulse : 0.20f), Tint(color, 1.f), next ? 4.f : 2.5f);
        const ImVec2 at = grid.Center(m.Where);
        const std::string order = std::to_string(number);
        if (pictures.Has(m.Kind)) {
            pictures.Draw(dl, m.Kind, at, tile * 0.80f, 1.f);
            const ImVec2 badge(at.x - tile * 0.36f, at.y - tile * 0.20f);
            dl->AddCircleFilled(badge, tile * 0.19f, IM_COL32(15, 15, 18, 235), 20);
            dl->AddCircle(badge, tile * 0.19f, Tint(color, 1.f), 20, 2.f);
            TextAt(dl, badge, tile * 0.28f, IM_COL32(255, 255, 255, 255), order.c_str());
        } else {
            TextAt(dl, ImVec2(at.x, at.y - tile * 0.13f), tile * 0.40f, IM_COL32(255, 255, 255, 255), order.c_str());
            TextAt(dl, ImVec2(at.x, at.y + tile * 0.20f), tile * 0.24f, Tint(color, 1.f), Temple::Info(m.Kind).Short);
        }
    }
}

// The small copy: the rooms there are, the snake to come (dim), and the numbered cards.
inline void DrawSmallBoard(ImDrawList* dl, const Lattice& grid, const Board& board, const Temple::Planner& planner, const Plan& plan,
                           const Pictures& pictures) {
    const float tile = std::hypot(grid.ColStep.x, grid.ColStep.y);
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
        const Room shown = have == Room::Empty ? want : have;
        if (pictures.Has(shown)) pictures.Draw(dl, shown, grid.Center(c), tile * 0.85f, have == Room::Empty ? 0.30f : 1.f);
        else if (*label) TextAt(dl, grid.Center(c), tile * 0.27f, text, label);
    }
    if (plan.Architect != Temple::kGoal) Quad(dl, grid.Corners(Temple::kGoal, 0.92f), 0, IM_COL32(205, 115, 255, 255), 2.f);
    for (const int c : plan.MustFall) Quad(dl, grid.Corners(c, 0.92f), 0, IM_COL32(255, 80, 80, 230), 2.f);
    int number = 0;
    for (const auto& m : plan.Moves) {
        if (m.Where < 0) continue;
        const ImVec4 color = WhyColor(m.Reason);
        Quad(dl, grid.Corners(m.Where, 0.92f), Tint(color, 0.45f), Tint(color, 1.f), 2.f);
        TextAt(dl, grid.Center(m.Where), tile * 0.50f, IM_COL32(255, 255, 255, 255), std::to_string(++number).c_str());
    }
}

// Column letters and row numbers along the two lower edges, as the grid is seen from the entrance.
inline void DrawNames(ImDrawList* dl, const Lattice& grid) {
    const float tile = std::hypot(grid.ColStep.x, grid.ColStep.y);
    for (int i = 0; i < Temple::kSize; ++i) {
        const ImVec2 a = grid.Center(Temple::At(i, Temple::kSize - 1)), b = grid.Center(Temple::At(Temple::kSize - 1, i));
        const char letter[2] = { static_cast<char>('A' + i), 0 }, digit[2] = { static_cast<char>('1' + i), 0 };
        TextAt(dl, ImVec2(a.x + grid.RowStep.x * 0.85f, a.y + grid.RowStep.y * 0.85f), tile * 0.32f, IM_COL32(190, 190, 195, 255), letter);
        TextAt(dl, ImVec2(b.x + grid.ColStep.x * 0.85f, b.y + grid.ColStep.y * 0.85f), tile * 0.32f, IM_COL32(190, 190, 195, 255), digit);
    }
}

// One line per card: its number, tile, picture and name, and below that what it is for.
inline void DrawCards(const Plan& plan, const Pictures& pictures) {
    const float line = ImGui::GetTextLineHeight(), size = line * 2.f;
    int number = 0;
    for (const auto& m : plan.Moves) {
        const auto& info = Temple::Info(m.Kind);
        const std::string lead = m.Where < 0 ? "-" : std::to_string(++number) + "  " + Temple::CellName(m.Where);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddText(ImVec2(at.x, at.y + line * 0.5f), Tint(WhyColor(m.Reason), 1.f), lead.c_str());
        const float left = line * 2.6f;
        const ImVec2 middle(at.x + left + size * 0.5f, at.y + size * 0.5f);
        if (pictures.Has(m.Kind)) pictures.Draw(dl, m.Kind, middle, size, m.Where < 0 ? 0.5f : 1.f);
        else TextAt(dl, middle, line * 0.8f, IM_COL32(200, 185, 140, 255), info.Short);
        const float text = at.x + left + size + line * 0.4f;
        const char* name = info.Tiers[0] ? info.Tiers[0] : info.Name;
        dl->AddText(ImVec2(text, at.y), IM_COL32(235, 235, 235, 255), name);
        dl->AddText(ImVec2(text, at.y + line), Tint(WhyColor(m.Reason), 0.85f), WhyText(m.Reason));
        const float wide = (std::max)(ImGui::CalcTextSize(name).x, ImGui::CalcTextSize(WhyText(m.Reason)).x);
        ImGui::Dummy(ImVec2(text - at.x + wide, size));
    }
    if (plan.Moves.empty()) ImGui::TextColored(ImVec4(0.65f, 0.65f, 0.70f, 1.f), "No room cards to place");
}

// The contents of the plan's window: the small copy on the left, the cards on the right.
inline void DrawWindow(const Board& board, const Temple::Planner& planner, const Plan& plan, const Pictures& pictures, bool withBoard) {
    ImGui::TextColored(ImVec4(1.00f, 0.84f, 0.45f, 1.f), "%s", PhaseText(plan).c_str());
    const float width = ImGui::GetFontSize() * 23.f;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width * (withBoard ? 1.8f : 1.f));
    ImGui::TextUnformatted(AdviceText(plan).c_str());
    ImGui::PopTextWrapPos();
    ImGui::TextColored(ImVec4(0.65f, 0.65f, 0.70f, 1.f), "Snake %d/%d   Spare tiles %d", plan.ChainDone, plan.ChainSize, plan.BaitCount);
    if (withBoard) {
        const float half = width / 20.f;                    // half of a tile's diagonal
        const ImVec2 at = ImGui::GetCursorScreenPos();
        Lattice grid;
        grid.Origin = ImVec2(at.x + width * 0.5f, at.y + half * 1.2f);
        grid.ColStep = ImVec2(half, half);
        grid.RowStep = ImVec2(-half, half);
        grid.Valid = true;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawSmallBoard(dl, grid, board, planner, plan, pictures);
        DrawNames(dl, grid);
        ImGui::Dummy(ImVec2(width, half * 18.6f));
        ImGui::SameLine();
    }
    ImGui::BeginGroup();
    DrawCards(plan, pictures);
    ImGui::EndGroup();
}

} // namespace TempleView
