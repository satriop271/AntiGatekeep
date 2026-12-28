// Maps on the atlas worth coming back to: which ones are wanted, by name or by what they hold, where they were seen, and
// where they are on the screen while the game does not list them.
#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <istream>
#include <map>
#include <optional>
#include <ostream>
#include <set>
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

// A bookmarked map: its name, and the wanted things it holds.
struct Kept {
    std::string Name;
    std::vector<std::string> Contents;
    bool operator==(const Kept&) const = default;

    std::string Text() const {
        std::string contents;
        for (const auto& c : Contents) contents += (contents.empty() ? "" : ", ") + c;
        if (Name.empty() || contents.empty()) return Name + contents;
        return Name + " (" + contents + ")";
    }
};

// What to look for: parts of map names, and of the names of what a map holds.
struct Wishes { std::vector<std::string> Maps, Contents; };

// The bookmarked maps of one character. A map leaves when it is seen completed or is no longer
// wanted, not when the game stops listing it.
class Book {
public:
    const std::map<Grid, Kept>& Maps() const { return m_maps; }
    size_t Forgotten() const { return m_forgotten.size(); }
    void Clear() { m_maps.clear(); m_forgotten.clear(); }

    // Off the list, and not back on it when it is seen again.
    void Forget(const Grid& at) { if (m_maps.erase(at) > 0) m_forgotten.insert(at); }

    // What the atlas says about one map; an empty name is not known yet. `all`: it holds nothing but
    // `contents`. Without that, what was seen in it before still counts. True when the list changed.
    bool See(const Grid& at, const std::string& name, bool completed, const std::vector<std::string>& contents, bool all, const Wishes& wishes) {
        if (completed) return m_maps.erase(at) + m_forgotten.erase(at) > 0;
        if (m_forgotten.count(at)) return false;
        const auto old = m_maps.find(at);
        Kept now{ name.empty() && old != m_maps.end() ? old->second.Name : name, {} };
        if (!all && old != m_maps.end()) now.Contents = old->second.Contents;
        for (const auto& c : contents) {
            if (Wanted(c, wishes.Contents) && std::find(now.Contents.begin(), now.Contents.end(), c) == now.Contents.end()) now.Contents.push_back(c);
        }
        std::sort(now.Contents.begin(), now.Contents.end());
        if (!Wanted(now.Name, wishes.Maps) && now.Contents.empty()) return m_maps.erase(at) > 0;
        if (old != m_maps.end() && old->second == now) return false;
        m_maps[at] = std::move(now);
        return true;
    }

    bool KeepWanted(const Wishes& wishes) {
        size_t gone = 0;
        for (auto& [at, map] : m_maps) gone += std::erase_if(map.Contents, [&](const auto& c) { return !Wanted(c, wishes.Contents); });
        gone += std::erase_if(m_maps, [&](const auto& m) { return !Wanted(m.second.Name, wishes.Maps) && m.second.Contents.empty(); });
        return gone > 0;
    }

    // One map a line: x y name, then a tab and what it holds if that is why it is here. A forgotten
    // one has two tabs and an x instead.
    void Read(std::istream& in) {
        Clear();
        int x = 0, y = 0;
        std::string line;
        while (in >> x >> y && std::getline(in, line)) {
            if (line.find("\t\tx") != std::string::npos) {
                m_forgotten.insert({ x, y });
                continue;
            }
            const size_t tab = line.find('\t');
            Kept map{ Trimmed(line.substr(0, tab)), tab == std::string::npos ? std::vector<std::string>() : SplitNames(line.substr(tab + 1)) };
            if (!map.Name.empty() || !map.Contents.empty()) m_maps[{ x, y }] = std::move(map);
        }
    }

    void Write(std::ostream& out) const {
        for (const auto& [at, map] : m_maps) {
            out << at.first << " " << at.second << " " << map.Name;
            if (!map.Contents.empty()) out << "\t" << JoinNames(map.Contents);
            out << "\n";
        }
        for (const auto& at : m_forgotten) out << at.first << " " << at.second << " \t\tx\n";
    }

private:
    std::map<Grid, Kept> m_maps;
    std::set<Grid>       m_forgotten;
};

// The atlas is a flat board seen at an angle, so what is far away shrinks towards a horizon, and the
// game gives maps behind the viewer a place on the wrong side of the screen. This is the view that
// explains the places of the maps near the screen; with it a way can be planned on the board itself.
class View {
public:
    struct Seen { Grid At; Point Screen; };

    // From the maps the game places now. `before` is the view of a moment ago: as a rule the atlas has
    // only been moved since, which a few maps are enough to tell.
    static std::optional<View> Learn(const std::vector<Seen>& seen, const Point& screen, const std::optional<View>& before) {
        const Point mid{ screen.X * 0.5f, screen.Y * 0.5f };
        const auto off = [&](const Seen& s) { return (std::max)(std::abs(s.Screen.X - mid.X) / screen.X, std::abs(s.Screen.Y - mid.Y) / screen.Y); };
        std::vector<Seen> near_;
        for (const Seen& s : seen) if (off(s) < 1.f) near_.push_back(s);
        if (before) if (auto moved = Moved(near_.size() >= 4 ? near_ : seen, *before)) return moved;
        auto view = Robust(near_, mid);
        for (int round = 0; view && round < 3; ++round) {      // then with more of the maps around, where they agree
            std::vector<Seen> more;
            for (const Seen& s : seen) {
                const auto p = view->ToScreen({ static_cast<float>(s.At.first), static_cast<float>(s.At.second) });
                if (!p || off(s) > 1.5f + round) continue;
                if (std::hypot(p->X - s.Screen.X, p->Y - s.Screen.Y) < 60.f + 0.2f * std::hypot(s.Screen.X - mid.X, s.Screen.Y - mid.Y)) more.push_back(s);
            }
            if (more.size() <= near_.size()) continue;
            if (auto better = Robust(more, mid)) view = better;
        }
        return view;
    }

    // Nothing for a place behind the viewer.
    std::optional<Point> ToScreen(const Point& board) const {
        double u, v, w;
        Apply(m_to, board.X - m_shift.X, board.Y - m_shift.Y, u, v, w);
        if (w <= 1e-9) return std::nullopt;
        return Point{ static_cast<float>(u / w), static_cast<float>(v / w) };
    }

    Point ToBoard(const Point& screen) const {
        double u, v, w;
        Apply(m_back, screen.X, screen.Y, u, v, w);
        if (std::abs(w) < 1e-12) w = 1e-12;
        return { static_cast<float>(u / w) + m_shift.X, static_cast<float>(v / w) + m_shift.Y };
    }

    float Error() const { return m_error; }     // half of the maps it was learnt from are closer, in pixels

private:
    using Matrix = std::array<double, 9>;

    static void Apply(const Matrix& m, double x, double y, double& u, double& v, double& w) {
        u = m[0] * x + m[1] * y + m[2];
        v = m[3] * x + m[4] * y + m[5];
        w = m[6] * x + m[7] * y + m[8];
    }

    static Matrix Times(const Matrix& a, const Matrix& b) {
        Matrix c{};
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) for (int k = 0; k < 3; ++k) c[i * 3 + j] += a[i * 3 + k] * b[k * 3 + j];
        return c;
    }

    static float Median(std::vector<float> v) {
        std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
        return v[v.size() / 2];
    }

    // The view of before, moved along the board; none if that does not explain the places, as after a zoom.
    static std::optional<View> Moved(const std::vector<Seen>& seen, const View& before) {
        if (seen.size() < 3) return std::nullopt;
        std::vector<float> dx, dy, apart;
        for (const Seen& s : seen) {
            const Point at = before.ToBoard(s.Screen);
            dx.push_back(s.At.first - at.X);
            dy.push_back(s.At.second - at.Y);
        }
        const float x = Median(dx), y = Median(dy);
        for (size_t i = 0; i < dx.size(); ++i) apart.push_back(std::hypot(dx[i] - x, dy[i] - y));
        if (Median(apart) > (std::max)(1.f, before.m_spread * 1.5f)) return std::nullopt;
        View view = before;
        view.m_shift = { before.m_shift.X + x, before.m_shift.Y + y };
        return view;
    }

    static std::optional<View> Robust(const std::vector<Seen>& seen, const Point& mid) {
        auto view = Solve(seen, mid);
        if (!view) return view;
        // Once more without those that do not fit: a map behind the viewer, or one not laid out.
        std::vector<float> off = view->Errors(seen);
        const float limit = Median(off) * 3.f + 2.f;
        std::vector<Seen> good;
        for (size_t i = 0; i < seen.size(); ++i) if (off[i] <= limit) good.push_back(seen[i]);
        if (good.size() < seen.size()) if (auto better = Solve(good, mid)) view = better;
        view->m_error = Median(view->Errors(good));
        std::vector<float> spread;
        for (const Seen& s : good) {
            const Point at = view->ToBoard(s.Screen);
            spread.push_back(std::hypot(at.X - s.At.first, at.Y - s.At.second));
        }
        view->m_spread = Median(spread);
        return view;
    }

    std::vector<float> Errors(const std::vector<Seen>& seen) const {
        std::vector<float> off;
        for (const Seen& s : seen) {
            const auto p = ToScreen({ static_cast<float>(s.At.first), static_cast<float>(s.At.second) });
            off.push_back(p ? std::hypot(p->X - s.Screen.X, p->Y - s.Screen.Y) : 1e6f);
        }
        return off;
    }

    // Least squares for the eight numbers of a perspective view.
    static std::optional<View> Solve(const std::vector<Seen>& seen, const Point& mid) {
        if (seen.size() < 6) return std::nullopt;
        const double n = static_cast<double>(seen.size());
        double mx = 0.0, my = 0.0, size = 0.0;
        for (const Seen& s : seen) { mx += s.At.first / n; my += s.At.second / n; }
        for (const Seen& s : seen) size += std::hypot(s.At.first - mx, s.At.second - my) / n;
        if (size < 1e-6) return std::nullopt;
        const double scale = (std::max)(mid.X, 1.f);
        std::vector<double> weight(seen.size(), 1.0);
        std::array<double, 8> h{};
        for (int round = 0; round < 4; ++round) {
            double a[8][9]{};
            for (size_t i = 0; i < seen.size(); ++i) {
                const double x = (seen[i].At.first - mx) / size, y = (seen[i].At.second - my) / size;
                const double u = (seen[i].Screen.X - mid.X) / scale, v = (seen[i].Screen.Y - mid.Y) / scale;
                const double rows[2][9] = { { x, y, 1, 0, 0, 0, -u * x, -u * y, u }, { 0, 0, 0, x, y, 1, -v * x, -v * y, v } };
                for (const auto& row : rows) for (int r = 0; r < 8; ++r) for (int c = 0; c < 9; ++c) a[r][c] += weight[i] * row[r] * row[c];
            }
            for (int c = 0; c < 8; ++c) {
                a[c][c] += 1e-9 * n;
                int best = c;
                for (int r = c + 1; r < 8; ++r) if (std::abs(a[r][c]) > std::abs(a[best][c])) best = r;
                if (std::abs(a[best][c]) < 1e-12) return std::nullopt;
                std::swap(a[c], a[best]);
                for (int r = 0; r < 8; ++r) {
                    if (r == c) continue;
                    const double f = a[r][c] / a[c][c];
                    for (int k = c; k < 9; ++k) a[r][k] -= f * a[c][k];
                }
            }
            for (int i = 0; i < 8; ++i) h[i] = a[i][8] / a[i][i];
            // What counts is the error on the screen, and less so far from it.
            for (size_t i = 0; i < seen.size(); ++i) {
                const double x = (seen[i].At.first - mx) / size, y = (seen[i].At.second - my) / size;
                const double w = (std::max)(0.05, std::abs(h[6] * x + h[7] * y + 1.0));
                const double far_ = 1.0 + std::hypot(seen[i].Screen.X - mid.X, seen[i].Screen.Y - mid.Y) / scale;
                weight[i] = 1.0 / (w * w * far_ * far_);
            }
        }
        const Matrix board{ 1 / size, 0, -mx / size, 0, 1 / size, -my / size, 0, 0, 1 };
        const Matrix onto{ scale, 0, mid.X, 0, scale, mid.Y, 0, 0, 1 };
        View view;
        view.m_to = Times(onto, Times({ h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7], 1.0 }, board));
        const Matrix& m = view.m_to;
        const double det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
        if (!std::isfinite(det) || std::abs(det) < 1e-12) return std::nullopt;
        view.m_back = { (m[4] * m[8] - m[5] * m[7]) / det, (m[2] * m[7] - m[1] * m[8]) / det, (m[1] * m[5] - m[2] * m[4]) / det,
                        (m[5] * m[6] - m[3] * m[8]) / det, (m[0] * m[8] - m[2] * m[6]) / det, (m[2] * m[3] - m[0] * m[5]) / det,
                        (m[3] * m[7] - m[4] * m[6]) / det, (m[1] * m[6] - m[0] * m[7]) / det, (m[0] * m[4] - m[1] * m[3]) / det };
        return view;
    }

    Matrix m_to{}, m_back{};
    Point  m_shift;             // how far the atlas has been moved since this was learnt
    float  m_error = 0.f, m_spread = 0.f;
};

struct Box {
    Point Min, Max;
    bool Has(const Point& p) const { return p.X >= Min.X && p.X < Max.X && p.Y >= Min.Y && p.Y < Max.Y; }
};

inline float Apart(const Point& a, const Point& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

// The part of the screen with nothing of the game's own over the atlas: beside its buttons on the
// left and right, below the acts, above flasks, skills and the soldiers.
inline Box FreePart(const Point& screen) { return { { screen.X * 0.16f, screen.Y * 0.15f }, { screen.X * 0.84f, screen.Y * 0.79f } }; }

// One pull at the atlas: press at From, let go at To. Length is how far that moves it, on the board.
struct Pull { Point From, To; float Length = 0.f; };

// Towards `target`, a place on the board, never past it. Starts on a free spot: away from maps,
// outside `window`, our own list, and not where a pull did nothing before (`bad`).
inline std::optional<Pull> PullTowards(const View& view, const Point& target, const Point& screen, const std::vector<Point>& maps,
                                       const Box& window, const std::vector<Point>& bad) {
    const Point mid{ screen.X * 0.5f, screen.Y * 0.5f }, here = view.ToBoard(mid);
    const float left = Apart(here, target);
    const Box room = FreePart(screen);
    // The farthest place on the way there that can be taken hold of.
    Point hold = mid;
    for (float step = 0.f; step <= 1.f; step += 0.002f) {
        const auto p = view.ToScreen({ here.X + (target.X - here.X) * step, here.Y + (target.Y - here.Y) * step });
        if (!p || !room.Has(*p)) break;
        hold = *p;
    }
    if (Apart(hold, mid) < 25.f) return std::nullopt;
    std::optional<Pull> best;
    float bestFree = -1.f;
    for (int i = -8; i <= 8; ++i) {
        for (int j = -8; j <= 8; ++j) {
            const Point from{ hold.X + screen.X * 0.025f * i, hold.Y + screen.Y * 0.03f * j };
            if (!room.Has(from) || window.Has(from)) continue;
            float free = 90.f;                            // more room than this is no better
            for (const Point& m : maps) free = (std::min)(free, Apart(m, from));
            if (std::any_of(bad.begin(), bad.end(), [&](const Point& b) { return Apart(b, from) < 110.f; })) continue;
            // Across to the other side, as far as there is room and way left.
            const Point way{ (mid.X - hold.X) * 2.f, (mid.Y - hold.Y) * 2.f }, start = view.ToBoard(from);
            for (float part = 1.f; part >= 0.2f; part -= 0.05f) {
                const Point to{ from.X + way.X * part, from.Y + way.Y * part };
                if (!room.Has(to) || window.Has(to)) continue;
                const Point end = view.ToBoard(to);
                const Point there{ here.X + start.X - end.X, here.Y + start.Y - end.Y };
                const float gain = left - Apart(there, target), length = Apart(start, end);
                if (length > left * 1.02f || gain <= 0.f) continue;
                const float worth = free + 60.f * gain / left + 90.f * part;
                if (worth > bestFree) {
                    bestFree = worth;
                    best = Pull{ from, to, length };
                }
                break;
            }
        }
    }
    return best;
}

} // namespace Atlas
