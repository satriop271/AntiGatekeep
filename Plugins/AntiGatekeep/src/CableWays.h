// The cable between two explosives goes around walls, and the game limits the length of that way,
// not the straight distance. CableWays measures it on the walkable grid.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "Pathfinder.h"

namespace ExpPlan {

class CableWays {
public:
    static constexpr float kNone = (std::numeric_limits<float>::max)();

    // The grid has to stay valid while this is used. `ground`: the least ground a cable may lie on,
    // see GetWalkableCell. Ways longer than `longest` are not looked for.
    CableWays(const uint8_t* grid, int width, int height, size_t size, int ground, float longest)
        : m_grid(grid), m_width(width), m_height(height), m_size(size), m_ground(ground), m_longest(longest),
          m_reach(static_cast<int>(std::ceil(longest / kCell)) + 2), m_side(m_reach * 2 + 1) {
        for (int pair = 0; pair < 256; ++pair) m_free[pair] = (pair & 0x0F) >= ground && (pair >> 4) >= ground;
    }

    // How long the cable from one place to another is; kNone where it would be too long. Quick for
    // many ends (bx, by) in a row from the same start.
    float Length(float ax, float ay, float bx, float by) {
        const float straight = std::hypot(bx - ax, by - ay);
        if (straight > m_longest) return kNone;
        if (!m_started || ax != m_x || ay != m_y) Start(ax, ay);
        if (Clear(ax, ay, bx, by)) return straight;
        if (!m_searched) Search();
        // An explosive may stand on a small patch of blocked ground, such as a rock: then the cable ends beside it.
        const int x = CellOf(bx) - m_left, y = CellOf(by) - m_top;
        const int patch = Open(x, y) ? 0 : kPatch;
        float best = kNone;
        for (int dy = -patch; dy <= patch; ++dy) {
            for (int dx = -patch; dx <= patch; ++dx) {
                if (dx * dx + dy * dy > patch * patch || !Inside(x + dx, y + dy)) continue;
                const int cell = (y + dy) * m_side + x + dx;
                if (m_steps[cell] == kFar) continue;
                const Turn& turn = TurnBefore(cell);
                const float length = patch || Clear(turn.X, turn.Y, bx, by)
                    ? turn.Length + std::hypot(bx - turn.X, by - turn.Y)
                    : turn.Length + std::hypot(CenterX(cell) - turn.X, CenterY(cell) - turn.Y) + std::hypot(bx - CenterX(cell), by - CenterY(cell));
                best = (std::min)(best, length);
            }
        }
        return best <= m_longest ? best : kNone;
    }

private:
    static constexpr int   kCell = 2;           // grid cells per search cell, each way
    static constexpr int   kPatch = 5;          // search cells
    static constexpr int   kStraight = 10, kDiagonal = 14;
    static constexpr int   kLists = kDiagonal + 1;
    static constexpr int   kFar = (std::numeric_limits<int>::max)();
    static constexpr float kDetour = 1.09f;     // steps in eight directions are up to 8.2% longer than the way they make

    // The last bend of the way to a cell, and the length of the way up to there.
    struct Turn { float X = 0.f, Y = 0.f, Length = -1.f; };

    static int CellOf(float v) { return static_cast<int>(std::floor(v / kCell)); }
    float CenterX(int cell) const { return static_cast<float>((m_left + cell % m_side) * kCell) + kCell * 0.5f; }
    float CenterY(int cell) const { return static_cast<float>((m_top + cell / m_side) * kCell) + kCell * 0.5f; }
    bool Inside(int x, int y) const { return x >= 0 && y >= 0 && x < m_side && y < m_side; }

    // Notes which search cells around the start a cable may lie in: those without any wall. The grid
    // keeps two cells in a byte, which are the upper or the lower half of a search cell.
    void Start(float x, float y) {
        static_assert(kCell == 2);
        m_started = true;
        m_searched = false;
        m_x = x;
        m_y = y;
        m_left = CellOf(x) - m_reach;
        m_top = CellOf(y) - m_reach;
        m_open.assign(static_cast<size_t>(m_side) * m_side, 0);
        const int row = m_width / 2;
        const int rows = (std::min)(m_height, row ? static_cast<int>(m_size / row) : 0) / 2;
        // The outermost cells stay closed, so that the search needs no check for the edge.
        const int left = (std::max)(1, -m_left), right = (std::min)(m_side - 1, row - m_left);
        for (int cy = (std::max)(1, -m_top); cy < (std::min)(m_side - 1, rows - m_top); ++cy) {
            const uint8_t* upper = m_grid + static_cast<size_t>(m_top + cy) * 2 * row + m_left;
            uint8_t* open = &m_open[static_cast<size_t>(cy) * m_side];
            for (int cx = left; cx < right; ++cx) open[cx] = m_free[upper[cx]] & m_free[upper[cx + row]];
        }
        if (Open(m_reach, m_reach)) return;
        for (int dy = -kPatch; dy <= kPatch; ++dy) {
            for (int dx = -kPatch; dx <= kPatch; ++dx) {
                const int cx = m_reach + dx, cy = m_reach + dy;
                if (dx * dx + dy * dy <= kPatch * kPatch && cx > 0 && cy > 0 && cx < m_side - 1 && cy < m_side - 1) {
                    m_open[static_cast<size_t>(cy) * m_side + cx] = 1;
                }
            }
        }
    }

    bool Open(int x, int y) const { return Inside(x, y) && m_open[static_cast<size_t>(y) * m_side + x]; }

    // Whether the straight line between two places lies on open cells.
    bool Clear(float ax, float ay, float bx, float by) const {
        const int steps = static_cast<int>(std::ceil(std::hypot(bx - ax, by - ay)));
        for (int i = 0; i <= steps; ++i) {
            const float t = steps ? static_cast<float>(i) / static_cast<float>(steps) : 0.f;
            if (!Open(CellOf(ax + (bx - ax) * t) - m_left, CellOf(ay + (by - ay) * t) - m_top)) return false;
        }
        return true;
    }

    // The shortest ways in eight directions from the start to all cells within the longest way.
    void Search() {
        m_searched = true;
        const size_t cells = static_cast<size_t>(m_side) * m_side;
        m_steps.assign(cells, kFar);
        m_from.assign(cells, -1);
        m_turns.assign(cells, Turn{});
        const int limit = static_cast<int>(m_longest * kDetour / kCell * kStraight);
        // A list per length, used again once the search is past it: far quicker than a sorted queue.
        for (auto& list : m_waiting) list.clear();
        const int start = m_reach * m_side + m_reach;
        m_steps[start] = 0;
        m_turns[start] = { m_x, m_y, 0.f };
        m_waiting[0].push_back(start);
        const uint8_t* open = m_open.data();
        for (int at = 0, empty = 0; at <= limit && empty < kLists; ++at) {
            auto& list = m_waiting[at % kLists];
            empty = list.empty() ? empty + 1 : 0;
            for (const int cell : list) {
                if (m_steps[cell] != at) continue;
                const auto go = [&](int next, int steps) {
                    if (steps >= m_steps[next] || steps > limit) return;
                    m_steps[next] = steps;
                    m_from[next] = cell;
                    m_waiting[steps % kLists].push_back(next);
                };
                const bool left = open[cell - 1], right = open[cell + 1], up = open[cell - m_side], down = open[cell + m_side];
                if (left) go(cell - 1, at + kStraight);
                if (right) go(cell + 1, at + kStraight);
                if (up) go(cell - m_side, at + kStraight);
                if (down) go(cell + m_side, at + kStraight);
                // Not through a corner.
                if (up && left && open[cell - m_side - 1]) go(cell - m_side - 1, at + kDiagonal);
                if (up && right && open[cell - m_side + 1]) go(cell - m_side + 1, at + kDiagonal);
                if (down && left && open[cell + m_side - 1]) go(cell + m_side - 1, at + kDiagonal);
                if (down && right && open[cell + m_side + 1]) go(cell + m_side + 1, at + kDiagonal);
            }
            list.clear();
        }
    }

    // Pulls the way to a cell taut, as the game does with the cable.
    const Turn& TurnBefore(int cell) {
        m_trail.clear();
        while (m_turns[cell].Length < 0.f) {
            m_trail.push_back(cell);
            cell = m_from[cell];
        }
        for (; !m_trail.empty(); m_trail.pop_back()) {
            const int next = m_trail.back();
            const Turn& before = m_turns[cell];
            const float x = CenterX(cell), y = CenterY(cell);
            m_turns[next] = Clear(before.X, before.Y, CenterX(next), CenterY(next))
                ? before : Turn{ x, y, before.Length + std::hypot(x - before.X, y - before.Y) };
            cell = next;
        }
        return m_turns[cell];
    }

    const uint8_t* m_grid;
    int            m_width, m_height;
    size_t         m_size;
    int            m_ground;
    float          m_longest;
    int            m_reach, m_side;       // search cells from the start to the edge; from edge to edge
    bool           m_started = false, m_searched = false;
    float          m_x = 0.f, m_y = 0.f;  // where the cables start
    int            m_left = 0, m_top = 0;
    uint8_t              m_free[256];         // for two cells of the grid
    std::vector<uint8_t> m_open;
    std::vector<int>     m_steps, m_from, m_trail;
    std::vector<Turn>    m_turns;
    std::vector<int>     m_waiting[kLists];
};

}  // namespace ExpPlan
