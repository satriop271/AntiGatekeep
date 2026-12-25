// Writes down everything the game's interface shows, to learn how the Atziri temple console is built:
// the visible elements with their names, texts and places, and for the parts that look like the console
// the texts (picture names, room ids) their memory points to.
#pragma once

#include "../../../POEFixer/plugin_sdk/PluginSDK.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <ostream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace TempleDump {

inline bool PlausiblePointer(uint64_t p) {
    return p > 0x10000ull && p < 0x7FFFFFFF0000ull;
}

// The text at the start of a memory block, or "" when it holds none. Two-byte or one-byte characters.
inline std::string TextOf(const uint8_t* data, size_t size) {
    const auto readable = [](unsigned c) { return c >= 0x20 && c < 0x7F; };
    std::string wide;
    for (size_t i = 0; i + 1 < size; i += 2) {
        const unsigned c = data[i] | data[i + 1] << 8;
        if (c == 0) break;
        if (!readable(c)) { wide.clear(); break; }
        wide.push_back(static_cast<char>(c));
    }
    if (wide.size() >= 4) return wide;
    std::string narrow;
    for (size_t i = 0; i < size && data[i]; ++i) {
        if (!readable(data[i])) return {};
        narrow.push_back(static_cast<char>(data[i]));
    }
    return narrow.size() >= 6 ? narrow : std::string();
}

class Writer {
public:
    Writer(const PluginSDK::Context& ctx, std::ostream& out) : m_ctx(ctx), m_out(out) {}

    void Run() {
        Collect();
        m_out << "elements=" << m_nodes.size() << "\n";
        for (const auto& n : m_nodes) {
            m_out << std::string(static_cast<size_t>(n.Depth), ' ') << "#" << n.Index << " up=" << n.Up
                  << " kids=" << n.Kids << " type=" << n.Type << " at=(" << n.X << "," << n.Y << " " << n.W << "x" << n.H << ")";
            if (!n.Name.empty()) m_out << " name=" << n.Name;
            if (!n.Text.empty()) m_out << " text='" << n.Text << "'";
            m_out << "\n";
        }
        m_out << "\n=== TEXTS IN MEMORY ===\n";
        m_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        size_t done = 0;
        const std::vector<size_t> order = MemoryOrder();
        for (const size_t at : order) {
            if (std::chrono::steady_clock::now() > m_deadline) break;
            WriteMemory(m_nodes[at]);
            ++done;
        }
        m_out << "scanned " << done << " of " << order.size() << "\n";
    }

private:
    struct Node {
        uintptr_t Addr = 0;
        int Index = 0, Up = -1, Depth = 0, Kids = 0, Type = 0;
        float X = 0, Y = 0, W = 0, H = 0;
        std::string Name, Text;
    };
    using Block = std::vector<uint8_t>;

    static constexpr size_t kMaxNodes = 12000;
    static constexpr size_t kElementBytes = 0xA00;

    void Collect() {
        m_nodes.push_back({ m_ctx.Ui.GetGameUiRoot() });
        std::unordered_set<uintptr_t> seen;
        for (size_t at = 0; at < m_nodes.size(); ++at) {
            Node n = m_nodes[at];
            n.Index = static_cast<int>(at);
            const auto children = m_ctx.Ui.GetChildren(n.Addr);
            n.Kids = static_cast<int>(children.size());
            n.Type = m_ctx.Ui.Read(n.Addr).ElementType;
            n.Name = m_ctx.Ui.GetControlName(n.Addr);
            n.Text = OneLine(m_ctx.Ui.GetStringId(n.Addr));
            if (n.Text.empty()) n.Text = OneLine(m_ctx.Ui.GetText(n.Addr));
            m_ctx.Ui.ComputeScreenRect(n.Addr, n.X, n.Y, n.W, n.H);
            if (n.Name.find("chat") != std::string::npos || n.Name.find("Chat") != std::string::npos) {
                n.Text.clear();   // other players' words stay out of the file
                m_nodes[at] = n;
                continue;
            }
            m_nodes[at] = n;
            for (const uintptr_t child : children) {
                if (m_nodes.size() >= kMaxNodes || n.Depth >= 24) break;
                if (!child || !seen.insert(child).second || !m_ctx.Ui.IsVisible(child)) continue;
                Node next;
                next.Addr = child;
                next.Up = n.Index;
                next.Depth = n.Depth + 1;
                m_nodes.push_back(std::move(next));
            }
        }
    }

    static std::string OneLine(std::string text) {
        for (char& c : text) if (static_cast<unsigned char>(c) < 0x20) c = ' ';
        if (text.size() > 160) text.resize(160);
        return text;
    }

    // The console's 81 tiles are equally large and share a parent: groups like that come first, then
    // everything else below the same window, then the rest.
    std::vector<size_t> MemoryOrder() const {
        std::map<std::pair<int, std::pair<int, int>>, int> alike;
        const auto key = [](const Node& n) {
            return std::make_pair(n.Up, std::make_pair(static_cast<int>(n.W + 0.5f), static_cast<int>(n.H + 0.5f)));
        };
        for (const auto& n : m_nodes) if (n.W > 8.f && n.H > 8.f) ++alike[key(n)];
        std::vector<int> rank(m_nodes.size(), 3);
        std::unordered_set<int> windows;
        for (const auto& n : m_nodes) {
            const auto it = alike.find(key(n));
            if (it == alike.end() || it->second < 40 || it->second > 120) continue;
            rank[static_cast<size_t>(n.Index)] = 0;
            windows.insert(Window(n.Index));
        }
        for (const auto& n : m_nodes) {
            int& r = rank[static_cast<size_t>(n.Index)];
            if (r == 0) continue;
            if (n.Up >= 0 && rank[static_cast<size_t>(n.Up)] <= 1) r = 1;   // parts of a tile
            else if (windows.count(Window(n.Index))) r = 2;
        }
        std::vector<size_t> order;
        for (int wanted = 0; wanted <= 3; ++wanted) {
            for (size_t i = 0; i < m_nodes.size(); ++i) if (rank[i] == wanted) order.push_back(i);
        }
        return order;
    }

    int Window(int index) const {
        while (m_nodes[static_cast<size_t>(index)].Depth > 1) index = m_nodes[static_cast<size_t>(index)].Up;
        return index;
    }

    const Block& Read(uint64_t addr) {
        const auto [it, added] = m_blocks.try_emplace(addr);
        if (!added) return it->second;
        for (const size_t size : { size_t{ 0x100 }, size_t{ 0x40 } }) {
            Block block(size);
            if (!m_ctx.Memory.Read(static_cast<uintptr_t>(addr), block.data(), size)) continue;
            it->second = std::move(block);
            break;
        }
        return it->second;
    }

    static uint64_t PointerAt(const Block& block, size_t at) {
        uint64_t p = 0;
        for (size_t i = 0; i < 8; ++i) p |= static_cast<uint64_t>(block[at + i]) << (8 * i);
        return p;
    }

    void WriteMemory(const Node& n) {
        Block element(kElementBytes);
        while (!element.empty() && !m_ctx.Memory.Read(n.Addr, element.data(), element.size())) element.resize(element.size() - 0x100);
        std::string line;
        const auto add = [&](size_t at, int second, int third, const std::string& text) {
            char where[48];
            snprintf(where, sizeof(where), " [%zx", at);
            line += where;
            if (second >= 0) { snprintf(where, sizeof(where), ">%x", second); line += where; }
            if (third >= 0)  { snprintf(where, sizeof(where), ">%x", third);  line += where; }
            line += "]" + text.substr(0, 140);
        };
        for (size_t at = 0; at + 8 <= element.size(); at += 8) {
            const uint64_t p = PointerAt(element, at);
            if (!PlausiblePointer(p)) continue;
            const Block first = Read(p);
            if (first.empty()) continue;
            const std::string direct = TextOf(first.data(), first.size());
            if (!direct.empty()) { add(at, -1, -1, direct); continue; }
            for (size_t b = 0; b + 8 <= first.size() && b < 0x60; b += 8) {
                const uint64_t q = PointerAt(first, b);
                if (!PlausiblePointer(q)) continue;
                const Block second = Read(q);
                if (second.empty()) continue;
                const std::string text = TextOf(second.data(), second.size());
                if (!text.empty()) { add(at, static_cast<int>(b), -1, text); continue; }
                for (size_t c = 0; c + 8 <= second.size() && c < 0x20; c += 8) {
                    const uint64_t r = PointerAt(second, c);
                    if (!PlausiblePointer(r)) continue;
                    const Block& third = Read(r);
                    if (third.empty()) continue;
                    const std::string deep = TextOf(third.data(), third.size());
                    // Three steps away nearly everything is noise; keep what can name a picture or a room.
                    if (deep.find('/') != std::string::npos || deep.find("Incursion") != std::string::npos) {
                        add(at, static_cast<int>(b), static_cast<int>(c), deep);
                    }
                }
            }
        }
        m_out << "#" << n.Index << line << "\n";
    }

    const PluginSDK::Context& m_ctx;
    std::ostream& m_out;
    std::vector<Node> m_nodes;
    std::unordered_map<uint64_t, Block> m_blocks;
    std::chrono::steady_clock::time_point m_deadline;
};

// The bare contents of a few elements: every filled 8-byte slot, with the first text it leads to.
class Raw {
public:
    Raw(const PluginSDK::Context& ctx, std::ostream& out)
        : m_ctx(ctx), m_out(out), m_deadline(std::chrono::steady_clock::now() + std::chrono::seconds(3)) {}

    // levels: how many steps of what it points to are written out too.
    void Element(const std::string& name, uintptr_t addr, size_t size, int levels) {
        m_out << "=== " << name << "\n";
        Write(addr, size, levels, 0);
    }

private:
    std::vector<uint64_t> Slots(uint64_t addr, size_t size) const {
        std::vector<uint64_t> slots;
        for (; size >= 0x20; size /= 2) {
            slots.resize(size / 8);
            if (m_ctx.Memory.Read(static_cast<uintptr_t>(addr), slots.data(), size)) return slots;
        }
        return {};
    }

    std::string Text(uint64_t addr, int levels) const {
        const auto slots = Slots(addr, 0x80);
        if (slots.empty()) return {};
        std::string text = TextOf(reinterpret_cast<const uint8_t*>(slots.data()), slots.size() * 8);
        for (size_t i = 0; i < slots.size() && i < 8 && text.empty() && levels > 0; ++i) {
            if (PlausiblePointer(slots[i])) text = Text(slots[i], levels - 1);
        }
        return text.substr(0, 90);
    }

    void Write(uint64_t addr, size_t size, int levels, int depth) {
        if (std::chrono::steady_clock::now() > m_deadline || !m_seen.insert(addr).second) return;
        const auto slots = Slots(addr, size);
        const std::string indent(static_cast<size_t>(depth) * 2, ' ');
        char line[64];
        for (size_t i = 0; i < slots.size(); ++i) {
            if (!slots[i]) continue;
            snprintf(line, sizeof(line), "+%zx %llx", i * 8, static_cast<unsigned long long>(slots[i]));
            m_out << indent << line;
            const bool pointer = PlausiblePointer(slots[i]);
            const std::string text = pointer ? Text(slots[i], 2) : std::string();
            if (!text.empty()) m_out << " '" << text << "'";
            m_out << "\n";
            if (!pointer || levels <= 0) continue;
            // Begin, end and end of storage: a list, written out whole.
            const bool list = i + 2 < slots.size() && slots[i] < slots[i + 1] && slots[i + 1] <= slots[i + 2] && slots[i + 1] - slots[i] <= 0x4000;
            if (list) Write(slots[i], static_cast<size_t>(slots[i + 1] - slots[i]), levels, depth + 1);
            else if (text.empty() || text.find("Incursion") != std::string::npos) Write(slots[i], 0x100, levels - 1, depth + 1);
        }
    }

    const PluginSDK::Context& m_ctx;
    std::ostream& m_out;
    std::chrono::steady_clock::time_point m_deadline;
    std::unordered_set<uint64_t> m_seen;
};

} // namespace TempleDump
