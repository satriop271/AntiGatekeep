// Maps on the atlas worth coming back to: which ones are wanted by name, where they were seen, and
// where they are on the screen while the game does not list them.
#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <istream>
#include <map>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

namespace Atlas {

using Grid = std::pair<int, int>;     // a map's place on the atlas; it never changes
struct Point { float X = 0.f, Y = 0.f; };

inline std::string Lower(std::string text) {
    for (char& c : text) if (static_cast<unsigned char>(c) < 0x80) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

inline std::string Trimmed(const std::string& text) {
    const size_t from = text.find_first_not_of(" \t\r\n"), to = text.find_last_not_of(" \t\r\n");
    return from == std::string::npos ? std::string() : text.substr(from, to - from + 1);
}

// The wanted names as kept in the settings: parts of map names with a ; between them.
inline std::vector<std::string> SplitNames(const std::string& text) {
    std::vector<std::string> names;
    for (size_t at = 0; at <= text.size();) {
        const size_t end = (std::min)(text.find(';', at), text.size());
        const std::string name = Trimmed(text.substr(at, end - at));
        if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
        at = end + 1;
    }
    return names;
}

inline std::string JoinNames(const std::vector<std::string>& names) {
    std::string text;
    for (const auto& name : names) text += (text.empty() ? "" : ";") + name;
    return text;
}

inline bool Wanted(const std::string& map, const std::vector<std::string>& names) {
    const std::string low = Lower(map);
    return !map.empty() && std::any_of(names.begin(), names.end(), [&](const auto& n) { return low.find(Lower(n)) != std::string::npos; });
}

// The bookmarked maps of one character. A map leaves when it is seen completed or its name is no
// longer wanted, not when the game stops listing it.
class Book {
public:
    const std::map<Grid, std::string>& Maps() const { return m_maps; }
    void Clear() { m_maps.clear(); }

    // What the atlas says about one map. True when the list changed.
    bool See(const Grid& at, const std::string& name, bool completed, const std::vector<std::string>& names) {
        if (completed) return m_maps.erase(at) > 0;
        if (name.empty()) return false;       // not known yet: says nothing about the map kept here
        if (!Wanted(name, names)) return m_maps.erase(at) > 0;
        std::string& kept = m_maps[at];
        if (kept == name) return false;
        kept = name;
        return true;
    }

    bool KeepWanted(const std::vector<std::string>& names) {
        return std::erase_if(m_maps, [&](const auto& m) { return !Wanted(m.second, names); }) > 0;
    }

    void Read(std::istream& in) {
        m_maps.clear();
        int x = 0, y = 0;
        std::string name;
        while (in >> x >> y && std::getline(in, name)) {
            name = Trimmed(name);
            if (!name.empty()) m_maps[{ x, y }] = name;
        }
    }

    void Write(std::ostream& out) const {
        for (const auto& [at, name] : m_maps) out << at.first << " " << at.second << " " << name << "\n";
    }

private:
    std::map<Grid, std::string> m_maps;
};

// From places on the atlas to places on the screen, learnt from the maps the game shows right now.
// The game moves each map a little off its place in the grid, so this is only about right: good
// enough to move the view there, after which the map itself says where it is.
class Projection {
public:
    struct Seen { Grid At; Point Screen; };

    static std::optional<Projection> Learn(const std::vector<Seen>& seen) {
        auto fit = Solve(seen);
        if (!fit) return std::nullopt;
        // Once more without those far off: an element that is not laid out has a place that means nothing.
        std::vector<float> off = fit->Errors(seen);
        std::vector<float> sorted = off;
        std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
        const float limit = sorted[sorted.size() / 2] * 4.f + 1.f;
        std::vector<Seen> good;
        for (size_t i = 0; i < seen.size(); ++i) if (off[i] <= limit) good.push_back(seen[i]);
        if (good.size() < seen.size()) if (auto better = Solve(good)) fit = better;
        off = fit->Errors(good);
        std::nth_element(off.begin(), off.begin() + off.size() / 2, off.end());
        fit->m_error = off[off.size() / 2];
        return fit;
    }

    Point Of(const Grid& at) const {
        const double x = at.first - m_midX, y = at.second - m_midY;
        return { static_cast<float>(m_x[0] * x + m_x[1] * y + m_x[2]), static_cast<float>(m_y[0] * x + m_y[1] * y + m_y[2]) };
    }

    float Error() const { return m_error; }   // how far off half of the maps are, in pixels

private:
    static std::optional<Projection> Solve(const std::vector<Seen>& seen) {
        if (seen.size() < 3) return std::nullopt;
        Projection p;
        const double n = static_cast<double>(seen.size());
        double sx = 0.0, sy = 0.0;
        for (const Seen& s : seen) {
            p.m_midX += s.At.first / n;
            p.m_midY += s.At.second / n;
            sx += s.Screen.X / n;
            sy += s.Screen.Y / n;
        }
        double xx = 0.0, xy = 0.0, yy = 0.0, xu = 0.0, yu = 0.0, xv = 0.0, yv = 0.0;
        for (const Seen& s : seen) {
            const double x = s.At.first - p.m_midX, y = s.At.second - p.m_midY, u = s.Screen.X - sx, v = s.Screen.Y - sy;
            xx += x * x; xy += x * y; yy += y * y;
            xu += x * u; yu += y * u; xv += x * v; yv += y * v;
        }
        const double det = xx * yy - xy * xy;
        if (det <= 1e-6 * (xx + yy) * (xx + yy)) return std::nullopt;     // all on one line
        p.m_x[0] = (xu * yy - yu * xy) / det;
        p.m_x[1] = (yu * xx - xu * xy) / det;
        p.m_x[2] = sx;
        p.m_y[0] = (xv * yy - yv * xy) / det;
        p.m_y[1] = (yv * xx - xv * xy) / det;
        p.m_y[2] = sy;
        return p;
    }

    std::vector<float> Errors(const std::vector<Seen>& seen) const {
        std::vector<float> off;
        for (const Seen& s : seen) {
            const Point p = Of(s.At);
            off.push_back(std::hypot(p.X - s.Screen.X, p.Y - s.Screen.Y));
        }
        return off;
    }

    double m_midX = 0.0, m_midY = 0.0;
    double m_x[3]{}, m_y[3]{};
    float  m_error = 0.f;
};

// One pull at the atlas that brings `target` towards the middle of the screen: press at From, let go at To.
struct Pull { Point From, To; };

struct Box {
    Point Min, Max;
    bool Has(const Point& p) const { return p.X >= Min.X && p.X < Max.X && p.Y >= Min.Y && p.Y < Max.Y; }
};

// Starts on a free spot, away from maps and outside `window`, our own list.
inline Pull PullTowards(const Point& target, const Point& screen, const std::vector<Point>& maps, const Box& window) {
    const Point mid{ screen.X * 0.5f, screen.Y * 0.5f };
    Point way{ mid.X - target.X, mid.Y - target.Y };
    const float shrink = (std::min)(1.f, (std::min)(screen.X * 0.5f / (std::max)(1.f, std::abs(way.X)),
                                                   screen.Y * 0.5f / (std::max)(1.f, std::abs(way.Y))));
    way = { way.X * shrink, way.Y * shrink };
    const Box room{ { screen.X * 0.15f, screen.Y * 0.15f }, { screen.X * 0.85f, screen.Y * 0.85f } };
    Pull best{ { mid.X - way.X * 0.5f, mid.Y - way.Y * 0.5f }, { mid.X + way.X * 0.5f, mid.Y + way.Y * 0.5f } };
    float bestRoom = -1.f;
    for (int i = -5; i <= 5; ++i) {
        for (int j = -5; j <= 5; ++j) {
            const Point from{ mid.X - way.X * 0.5f + screen.X * 0.03f * i, mid.Y - way.Y * 0.5f + screen.Y * 0.03f * j };
            const Point to{ from.X + way.X, from.Y + way.Y };
            if (!room.Has(from) || !room.Has(to) || window.Has(from) || window.Has(to)) continue;
            float free = 1e9f;
            for (const Point& m : maps) free = (std::min)(free, std::hypot(m.X - from.X, m.Y - from.Y));
            if (free > bestRoom) {
                bestRoom = free;
                best = { from, to };
            }
        }
    }
    return best;
}

} // namespace Atlas
