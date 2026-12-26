// Reads the temple part of the atlas passive tree while it is open: how many points are spent, and
// how much its small passives take off what the temple loses. The game shows neither anywhere else.
#pragma once

#include "TempleDump.h"
#include "TemplePlanner.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>

namespace TempleAtlas {

using Points = Temple::AtlasPoints;

class Reader {
public:
    // Looks once a second. True when the tree is open and could be read.
    bool Update(const PluginSDK::Context& ctx, Points& out) {
        const auto now = std::chrono::steady_clock::now();
        if (now < m_next) return false;
        m_next = now + std::chrono::seconds(1);
        for (const uintptr_t panel : ctx.Ui.GetChildren(ctx.Ui.GetGameUiRoot())) {
            if (!panel || !ctx.Ui.IsVisible(panel)) continue;
            for (const uintptr_t tree : ctx.Ui.GetChildren(panel)) {
                if (tree && ctx.Ui.IsVisible(tree) && ReadTree(ctx, tree, out)) return true;
            }
        }
        return false;
    }

private:
    // Places in the elements' memory, from a dump on Dec 26 2026.
    static constexpr size_t kTreeId = 0x328, kNodeId = 0x2C8, kNodeFrame = 0x608;
    static constexpr size_t kFewestNodes = 30;

    // The text three pointers away. The second and third step are `then` and `last` bytes in.
    static std::string TextAt(const PluginSDK::Context& ctx, uintptr_t element, size_t at, size_t then, size_t last) {
        uint64_t p = 0, q = 0;
        std::array<uint8_t, 0x100> text{};
        if (!ctx.Memory.Read(element + at, &p, sizeof(p)) || !TempleDump::PlausiblePointer(p)) return {};
        if (!ctx.Memory.Read(static_cast<uintptr_t>(p) + then, &q, sizeof(q)) || !TempleDump::PlausiblePointer(q)) return {};
        if (!ctx.Memory.Read(static_cast<uintptr_t>(q) + last, &p, sizeof(p)) || !TempleDump::PlausiblePointer(p)) return {};
        if (!ctx.Memory.Read(static_cast<uintptr_t>(p), text.data(), text.size())) return {};
        return TempleDump::TextOf(text.data(), text.size());
    }

    static bool ReadTree(const PluginSDK::Context& ctx, uintptr_t tree, Points& out) {
        const auto parts = ctx.Ui.GetChildren(tree);
        if (parts.size() < kFewestNodes || !TextAt(ctx, tree, kTreeId, 0, 0).starts_with("AtlasIncursion")) return false;
        Points seen;
        int taken = 0, calming = 0;
        for (const uintptr_t part : parts) {
            if (!part) continue;
            const std::string id = TextAt(ctx, part, kNodeId, 0, 0);
            if (id.starts_with("AtlasIncursion")) {
                calming += id.starts_with("AtlasIncursionSmall");
                // A taken passive has only its lit frame left, the others list the unlit one first.
                if (!TextAt(ctx, part, kNodeFrame, 8, 8).ends_with("Active.dds")) continue;
                ++taken;
                seen.Calm += id.starts_with("AtlasIncursionSmall");
                continue;
            }
            for (const uintptr_t label : ctx.Ui.GetChildren(part)) {
                std::string text = ctx.Ui.GetStringId(label);
                if (text.empty()) text = ctx.Ui.GetText(label);
                int spent = 0, total = 0;
                char rest = 0;
                if (sscanf(text.c_str(), "%d/%d%c", &spent, &total, &rest) != 2 || spent < 0 || total < 1 || spent > total) continue;
                seen.Spent = spent;
                seen.Total = total;
            }
        }
        if (seen.Spent < 0) return false;
        // One more than the points spent is fine: the choice below Atziri's Assets has a frame of its own.
        if (seen.Spent == seen.Total) seen.Calm = calming;
        else if (taken < seen.Spent || taken > seen.Spent + 1) seen.Calm = 0;     // the frames mean something else now
        out = seen;
        return true;
    }

    std::chrono::steady_clock::time_point m_next{};
};

} // namespace TempleAtlas
