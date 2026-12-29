// A test, not a feature: does the game client hold the modifiers of an unidentified item?
// Writes down what the client holds for unidentified items in the backpack, and once more after they were
// identified, to config/item_record.txt. The two records are compared outside the game.
#pragma once

#include "../../../POEFixer/plugin_sdk/PluginSDK.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ItemRecord {

class Recorder {
public:
    // Every frame. Looks at the backpack once a second and spends at most a few milliseconds on a record.
    void Update(const PluginSDK::Context& ctx, const std::filesystem::path& file) {
        const auto now = Clock::now();
        if (m_walking) { Walk(ctx, now + std::chrono::milliseconds(4)); return; }
        if (now - m_looked < std::chrono::seconds(1)) return;
        m_looked = now;
        ctx.Inventory.Scan(kBackpack);
        const auto items = ctx.Inventory.GetItems(kBackpack);
        for (const auto& item : items) {
            if (!item.Address || item.IsCurrency) continue;
            const std::pair<int, int> slot{ item.SlotX, item.SlotY };
            const auto known = m_items.find(slot);
            const bool same = known != m_items.end() && known->second.Path == item.Path && known->second.ItemLevel == item.ItemLevel;
            if (!item.IsIdentified) {
                if (same && known->second.State != Tracked::After) continue;
                if (m_records >= kMaxRecords) continue;
                m_items[slot] = { item.Path, item.ItemLevel, Tracked::Before, false };
                Begin(ctx, file, item, "BEFORE");
                return;
            }
            if (!same || known->second.State != Tracked::Before) continue;
            // One more look later: the client may still be taking in what the server sent.
            if (!std::exchange(known->second.Seen, true)) continue;
            known->second.State = Tracked::After;
            Begin(ctx, file, item, "AFTER");
            return;
        }
        for (auto it = m_items.begin(); it != m_items.end();) {
            bool there = false;
            for (const auto& item : items) there = there || (item.SlotX == it->first.first && item.SlotY == it->first.second);
            it = there ? std::next(it) : m_items.erase(it);
        }
    }

    // What to tell the player, or "" when there is nothing to do.
    std::string Message() const {
        if (m_walking) return "Item test: recording, please wait...";
        if (Clock::now() - m_wrote > std::chrono::seconds(30)) return {};
        int waiting = 0;
        for (const auto& [slot, item] : m_items) waiting += item.State == Tracked::Before;
        if (waiting > 0) return "Item test: " + std::to_string(waiting) + " recorded. Identify now, in the same slot.";
        if (m_after > 0) return "Item test: done, " + std::to_string(m_after) + " identified and recorded.";
        return {};
    }

    void Clear() {
        m_items.clear();
        m_queue.clear();
        m_seen.clear();
        m_out.close();
        m_walking = false;
        m_records = m_after = 0;
    }

private:
    using Clock = std::chrono::steady_clock;
    struct Tracked {
        enum Stage { Before, After };
        std::string Path;
        int ItemLevel = 0;
        Stage State = Before;
        bool Seen = false;
    };
    struct Step { uint64_t Addr = 0; int Depth = 0; uint64_t From = 0; size_t At = 0; size_t Size = 0; };

    static constexpr int kBackpack = 1;
    static constexpr int kMaxRecords = 40;
    static constexpr size_t kMaxBlocks = 3000;
    static constexpr std::uintmax_t kMaxFile = 150u * 1024u * 1024u;
    static constexpr int kMaxDepth = 4;

    static bool Plausible(uint64_t p) { return p > 0x10000ull && p < 0x7FFFFFFF0000ull && (p & 7) == 0; }

    void Begin(const PluginSDK::Context& ctx, const std::filesystem::path& file, const PluginSDK::InventoryItem& item, const char* when) {
        std::error_code ec;
        const std::uintmax_t written = std::filesystem::file_size(file, ec);
        m_out.open(file, !ec && written > kMaxFile ? std::ios::trunc : std::ios::app);
        if (!m_out.is_open()) return;
        ++m_records;
        if (when[0] == 'A') ++m_after;
        const PluginSDK::ItemMods mods = ctx.Inventory.ReadItemMods(item.Address);
        m_out << "\n=== " << when << " slot=" << item.SlotX << "," << item.SlotY << " addr=" << std::hex << item.Address << std::dec
              << " path=" << item.Path << " base='" << item.BaseTypeName << "' unique='" << item.UniqueName << "' rarity=" << item.Rarity
              << " ilvl=" << item.ItemLevel << " req=" << item.RequiredLevel << " identified=" << item.IsIdentified << " ===\n"
              << "summary valid=" << mods.Valid << " identified=" << mods.IsIdentified << " rarity=" << mods.Rarity
              << " req=" << mods.RequiredLevel << " crafted=" << mods.CraftedModCount << "\n";
        const auto write = [&](const char* kind, const std::vector<PluginSDK::Mod>& list) {
            m_out << kind << " count=" << list.size() << "\n";
            for (const auto& m : list) {
                m_out << "  id=" << m.Id << " stat=" << m.StatKey << " affix='" << m.AffixName << "' hash=" << std::hex << m.Hash32
                      << std::dec << " v0=" << m.Value0 << " v1=" << m.Value1 << "\n";
            }
        };
        write("implicit", mods.ImplicitMods);
        write("explicit", mods.ExplicitMods);
        write("enchant", mods.EnchantMods);
        write("hellscape", mods.HellscapeMods);
        write("crucible", mods.CrucibleMods);
        m_out << "aggregated";
        for (const auto& [stat, value] : ctx.Inventory.ReadItemAggregatedStats(item.Address)) m_out << " " << stat << "=" << value;
        m_out << "\n";

        m_base = ctx.Memory.GetBaseAddress();
        m_size = ctx.Memory.GetModuleSize();
        m_queue.clear();
        m_seen.clear();
        m_blocks = 0;
        m_walking = true;
        // The item's parts first, the one with the modifiers before the others: the walk has a limit.
        uint64_t list[2]{};
        if (ctx.Memory.Read(item.Address + 0x10, list, sizeof(list)) && Plausible(list[0]) && list[1] > list[0] && list[1] - list[0] <= 64 * 8) {
            std::vector<uint64_t> parts(static_cast<size_t>((list[1] - list[0]) / 8));
            if (ctx.Memory.Read(static_cast<uintptr_t>(list[0]), parts.data(), parts.size() * 8)) {
                for (const uint64_t part : parts) {
                    if (!Plausible(part)) continue;
                    const PluginSDK::Mods read = ctx.Components.ReadMods(static_cast<uintptr_t>(part));
                    const bool holdsMods = read.Valid && read.ItemLevel == item.ItemLevel && read.Rarity == item.Rarity;
                    m_out << "part " << std::hex << part << std::dec << (holdsMods ? " MODS" : "") << "\n";
                    Step step{ part, 1, item.Address, 0, holdsMods ? size_t{ 0x1000 } : size_t{ 0x400 } };
                    if (!m_seen.insert(part).second) continue;
                    if (holdsMods) m_queue.push_front(step); else m_queue.push_back(step);
                }
            }
        }
        if (m_seen.insert(item.Address).second) m_queue.push_back({ item.Address, 1, 0, 0, 0x400 });
    }

    // One line per block: its depth, address and where it was found, then every 8 bytes that are not zero.
    void Walk(const PluginSDK::Context& ctx, Clock::time_point until) {
        while (!m_queue.empty() && m_blocks < kMaxBlocks) {
            if (Clock::now() > until) return;
            const Step step = m_queue.front();
            m_queue.pop_front();
            std::vector<uint64_t> block(step.Size / 8);
            while (!block.empty() && !ctx.Memory.Read(static_cast<uintptr_t>(step.Addr), block.data(), block.size() * 8)) block.resize(block.size() / 2);
            if (block.empty()) continue;
            ++m_blocks;
            char text[64];
            std::snprintf(text, sizeof(text), "B %d %llx %llx+%zx %zx", step.Depth, static_cast<unsigned long long>(step.Addr),
                          static_cast<unsigned long long>(step.From), step.At, block.size() * 8);
            std::string line = text;
            for (size_t i = 0; i < block.size(); ++i) {
                if (!block[i]) continue;
                std::snprintf(text, sizeof(text), " %zx:%llx", i * 8, static_cast<unsigned long long>(block[i]));
                line += text;
                const uint64_t p = block[i];
                if (step.Depth >= kMaxDepth || !Plausible(p) || (p >= m_base && p < m_base + m_size)) continue;
                if (m_seen.insert(p).second) m_queue.push_back({ p, step.Depth + 1, step.Addr, i * 8, step.Depth == 1 ? size_t{ 0x400 } : size_t{ 0x200 } });
            }
            m_out << line << "\n";
        }
        m_out << "=== END blocks=" << m_blocks << " left=" << m_queue.size() << " ===\n";
        m_out.close();
        m_walking = false;
        m_wrote = Clock::now();
    }

    std::map<std::pair<int, int>, Tracked> m_items;
    std::deque<Step> m_queue;
    std::unordered_set<uint64_t> m_seen;
    std::ofstream m_out;
    Clock::time_point m_looked{}, m_wrote{};
    uint64_t m_base = 0, m_size = 0;
    size_t m_blocks = 0;
    int m_records = 0, m_after = 0;
    bool m_walking = false;
};

} // namespace ItemRecord
