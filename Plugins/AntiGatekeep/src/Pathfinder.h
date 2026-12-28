// File: Plugins/ZonePathRadar/src/Pathfinder.h
//
// Fast 8-directional A* pathfinder on POE2's 4-bit packed walkable grid,
// plus ASCII case-insensitive wildcard matching for room/TGT patterns.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <queue>
#include <string>
#include <vector>

namespace ZonePath {

struct GridPt {
    int x = 0;
    int y = 0;
};

inline bool WildcardMatch(const std::string& text, const std::string& pattern) {
    if (pattern.empty()) return false;
    auto lower = [](unsigned char c) -> unsigned char {
        return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c + ('a' - 'A')) : c;
    };
    size_t ti = 0, pi = 0;
    size_t starIdx = std::string::npos;
    size_t matchIdx = 0;
    while (ti < text.size()) {
        if (pi < pattern.size() && lower(static_cast<unsigned char>(pattern[pi])) ==
                                   lower(static_cast<unsigned char>(text[ti]))) {
            ++ti;
            ++pi;
        } else if (pi < pattern.size() && pattern[pi] == '*') {
            starIdx = pi++;
            matchIdx = ti;
        } else if (starIdx != std::string::npos) {
            pi = starIdx + 1;
            ti = ++matchIdx;
        } else {
            return false;
        }
    }
    while (pi < pattern.size() && pattern[pi] == '*') ++pi;
    return pi == pattern.size();
}

// POE2 packs two cells per byte: even gx = low nibble, odd gx = high nibble.
// Nibble 0 = solid wall, 1 = cliff/shootable-only edge, >= 2 = player-walkable.
inline uint8_t GetWalkableCell(const uint8_t* grid, int w, int h, size_t sizeBytes, int gx, int gy) {
    if (!grid || gx < 0 || gy < 0 || gx >= w || gy >= h) return 0;
    const size_t rowStride = static_cast<size_t>(w / 2);
    const size_t byteIdx = static_cast<size_t>(gy) * rowStride + static_cast<size_t>(gx / 2);
    if (byteIdx >= sizeBytes) return 0;
    return (gx & 1) ? static_cast<uint8_t>(grid[byteIdx] >> 4)
                    : static_cast<uint8_t>(grid[byteIdx] & 0x0F);
}

inline bool IsCellWalkable(const uint8_t* grid, int w, int h, size_t sizeBytes,
                           int gx, int gy, uint8_t minVal = 2) {
    return GetWalkableCell(grid, w, h, sizeBytes, gx, gy) >= minVal;
}

// Finds the nearest walkable cell to (gx, gy) within maxRadius cells.
inline bool SnapToWalkable(const uint8_t* grid, int w, int h, size_t sizeBytes,
                           int gx, int gy, int& outX, int& outY,
                           int maxRadius = 120, uint8_t minVal = 2) {
    if (IsCellWalkable(grid, w, h, sizeBytes, gx, gy, minVal)) {
        outX = gx;
        outY = gy;
        return true;
    }
    for (int r = 1; r <= maxRadius; ++r) {
        for (int dx = -r; dx <= r; ++dx) {
            if (IsCellWalkable(grid, w, h, sizeBytes, gx + dx, gy - r, minVal)) { outX = gx + dx; outY = gy - r; return true; }
            if (IsCellWalkable(grid, w, h, sizeBytes, gx + dx, gy + r, minVal)) { outX = gx + dx; outY = gy + r; return true; }
        }
        for (int dy = -r + 1; dy <= r - 1; ++dy) {
            if (IsCellWalkable(grid, w, h, sizeBytes, gx - r, gy + dy, minVal)) { outX = gx - r; outY = gy + dy; return true; }
            if (IsCellWalkable(grid, w, h, sizeBytes, gx + r, gy + dy, minVal)) { outX = gx + r; outY = gy + dy; return true; }
        }
    }
    return false;
}

// 8-directional weighted A* on a 2x downsampled grid.
// Falls back to the closest reachable cell if the goal center sits behind
// an unwalkable doorway or on a disconnected decorative pocket. That takes a search of all there is, so
// `stoppedAt` gets that cell: the next time it can be the goal itself.
inline std::vector<GridPt> FindPath(const uint8_t* grid, int w, int h, size_t sizeBytes,
                                    int startX, int startY, int goalX, int goalY,
                                    int maxExpansions = 250000, GridPt* stoppedAt = nullptr) {
    std::vector<GridPt> result;
    if (!grid || w <= 0 || h <= 0 || sizeBytes == 0) return result;

    uint8_t minVal = 2;
    int sx = 0, sy = 0, tx = goalX, ty = goalY;
    if (!SnapToWalkable(grid, w, h, sizeBytes, startX, startY, sx, sy, 120, minVal)) {
        minVal = 1;
        if (!SnapToWalkable(grid, w, h, sizeBytes, startX, startY, sx, sy, 120, minVal)) return result;
    }
    // If goal snap fails, keep clamped (goalX, goalY) so closest-reachable fallback still works.
    if (!SnapToWalkable(grid, w, h, sizeBytes, goalX, goalY, tx, ty, 120, minVal)) {
        tx = std::clamp(goalX, 0, w - 1);
        ty = std::clamp(goalY, 0, h - 1);
    }

    constexpr int kStep = 2;
    const int cw = (w + kStep - 1) / kStep;
    const int ch = (h + kStep - 1) / kStep;
    const int total = cw * ch;
    if (total <= 0 || total > 8000000) return result;

    auto coarseWalkable = [&](int cx, int cy) -> bool {
        const int gx = cx * kStep;
        const int gy = cy * kStep;
        // Require at least 2 of the 4 cells in the 2x2 block to be walkable
        // so paths do not leak through 1-cell cliff edges or thin walls.
        int count = 0;
        if (IsCellWalkable(grid, w, h, sizeBytes, gx, gy, minVal)) ++count;
        if (IsCellWalkable(grid, w, h, sizeBytes, gx + 1, gy, minVal)) ++count;
        if (IsCellWalkable(grid, w, h, sizeBytes, gx, gy + 1, minVal)) ++count;
        if (IsCellWalkable(grid, w, h, sizeBytes, gx + 1, gy + 1, minVal)) ++count;
        return count >= 2;
    };

    const int scx = sx / kStep, scy = sy / kStep;
    const int tcx = tx / kStep, tcy = ty / kStep;
    const int startIdx = scy * cw + scx;
    const int goalIdx = tcy * cw + tcx;

    if (startIdx == goalIdx) {
        result.push_back({ sx, sy });
        result.push_back({ tx, ty });
        return result;
    }

    constexpr int32_t kInf = 0x3FFFFFFF;
    std::vector<int32_t> gScore(static_cast<size_t>(total), kInf);
    std::vector<int32_t> parent(static_cast<size_t>(total), -1);
    std::vector<uint8_t> closed(static_cast<size_t>(total), 0);

    struct Node {
        int32_t f;
        int32_t idx;
        bool operator>(const Node& o) const { return f > o.f; }
    };

    // Integer octile heuristic: orthogonal = 10, diagonal = 14.
    auto heuristic = [&](int cx, int cy) -> int32_t {
        const int dx = std::abs(cx - tcx);
        const int dy = std::abs(cy - tcy);
        const int mn = (std::min)(dx, dy);
        const int mx = (std::max)(dx, dy);
        return mn * 14 + (mx - mn) * 10;
    };

    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
    const int32_t startH = heuristic(scx, scy);
    gScore[static_cast<size_t>(startIdx)] = 0;
    open.push({ (startH * 12) / 10, startIdx });

    static constexpr int kDx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
    static constexpr int kDy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
    static constexpr int kCost[8] = { 10, 10, 10, 10, 14, 14, 14, 14 };

    int expansions = 0;
    bool found = false;
    int32_t bestIdx = startIdx;
    int32_t bestH = startH;

    while (!open.empty() && expansions < maxExpansions) {
        const Node cur = open.top();
        open.pop();
        if (closed[static_cast<size_t>(cur.idx)]) continue;
        closed[static_cast<size_t>(cur.idx)] = 1;
        if (cur.idx == goalIdx) {
            found = true;
            bestIdx = goalIdx;
            break;
        }
        ++expansions;
        const int cx = cur.idx % cw;
        const int cy = cur.idx / cw;
        const int32_t curH = heuristic(cx, cy);
        if (curH < bestH) {
            bestH = curH;
            bestIdx = cur.idx;
        }
        const int32_t curG = gScore[static_cast<size_t>(cur.idx)];

        for (int d = 0; d < 8; ++d) {
            const int nx = cx + kDx[d];
            const int ny = cy + kDy[d];
            if (nx < 0 || ny < 0 || nx >= cw || ny >= ch) continue;
            const int nIdx = ny * cw + nx;
            if (closed[static_cast<size_t>(nIdx)]) continue;
            if (nIdx != goalIdx && !coarseWalkable(nx, ny)) continue;

            const int32_t ng = curG + kCost[d];
            if (ng < gScore[static_cast<size_t>(nIdx)]) {
                gScore[static_cast<size_t>(nIdx)] = ng;
                parent[static_cast<size_t>(nIdx)] = cur.idx;
                const int32_t nh = heuristic(nx, ny);
                open.push({ ng + (nh * 12) / 10, nIdx });
            }
        }
    }

    const int32_t endIdx = found ? goalIdx : bestIdx;
    if (endIdx == startIdx) return result;

    // Reject disconnected targets (e.g. another floor in multi-floor zones like Ogham Manor)
    // instead of drawing a straight laser line across the void.
    if (!found) {
        const int ex = (endIdx % cw) * kStep;
        const int ey = (endIdx / cw) * kStep;
        const int remDx = ex - goalX;
        const int remDy = ey - goalY;
        if (remDx * remDx + remDy * remDy > 140 * 140) return result;
        if (stoppedAt) *stoppedAt = { ex, ey };
    }

    // Reconstruct path from endIdx to start, then reverse.
    std::vector<GridPt> raw;
    for (int cur = endIdx; cur != -1; cur = parent[static_cast<size_t>(cur)]) {
        raw.push_back({ (cur % cw) * kStep, (cur / cw) * kStep });
        if (cur == startIdx) break;
    }
    std::reverse(raw.begin(), raw.end());
    if (!raw.empty()) {
        raw.front() = { sx, sy };
        if (found) raw.back() = { tx, ty };
        if (raw.back().x != goalX || raw.back().y != goalY) {
            raw.push_back({ goalX, goalY });
        }
    }

    // Simplify collinear consecutive points so AddPolyline stays lightweight.
    if (raw.size() <= 2) return raw;
    result.reserve(raw.size());
    result.push_back(raw[0]);
    for (size_t i = 1; i + 1 < raw.size(); ++i) {
        const GridPt& a = result.back();
        const GridPt& b = raw[i];
        const GridPt& c = raw[i + 1];
        const int dx1 = b.x - a.x, dy1 = b.y - a.y;
        const int dx2 = c.x - b.x, dy2 = c.y - b.y;
        if (dx1 * dy2 != dy1 * dx2) {
            result.push_back(b);
        }
    }
    result.push_back(raw.back());
    return result;
}

} // namespace ZonePath
