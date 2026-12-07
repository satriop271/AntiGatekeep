// File: Plugins/ZonePathRadar/src/ZonePathRadar.cpp
//
// Zone Path Radar (SDK v6):
//   - Whole-map target discovery on area load via Terrain.GetAreaRooms() and
//     Terrain.EnumerateTgtLocations() matched against config/targets.json.
//   - Fast 8-directional A* pathing on Terrain.GetWalkableGrid().
//   - Draws pathing lines + target labels on the in-game large map.
//   - Includes a one-click "Dump Zone Rooms & TGTs" button to discover exact
//     exit patterns in any area.

#include "../../../POEFixer/plugin_sdk/PluginSDK.h"
#include "lang_en.generated.h"   // once per DLL, after PluginSDK.h

#include "LevelingGuide.h"
#include "Pathfinder.h"
#include "ZonePathSettings.h"

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace I18n = PluginSDK::I18n;

class ZonePathRadarPlugin : public PluginSDK::Plugin {
public:
    const char* GetName() const override { return "ZonePathRadar"; }
    bool        WantsOverlay() const override { return true; }

    void OnEnable(bool /*isGameAttached*/) override {
        if (ctx()->ImGuiContext) {
            ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
        }
        if (!HostCompatible()) {
            ctx()->Log.Error("ZonePathRadar: Host ABI mismatch");
            return;
        }
        m_s.Load(DirectoryPath());
        m_guide.Load(DirectoryPath());
        ctx()->Log.Info(("ZonePathRadar enabled (guide zones=" + std::to_string(m_guide.Zones().size()) + ")").c_str());
    }

    void OnDisable() override {
        m_guide.SaveProgress(DirectoryPath());
        ctx()->Overlay.SetWantsOverlayInput(false);
        m_walkable.Reset();
        m_heights.Reset();
        m_rooms = {};
        m_targets.clear();
        m_transitions.clear();
        for (auto& level : m_levels) std::vector<WalkPoint>().swap(level);
        std::vector<ImVec2>().swap(m_dots);
        m_heightFactor = 0.f;
        m_areaId.clear();
        m_areaName.clear();
        m_guideZoneIdx = -1;
        m_manualZoneIdx = -1;
        ctx()->Log.Info("ZonePathRadar disabled");
    }

    void DrawSettings() override {
        if (ctx()->ImGuiContext) {
            ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
        }

        ImGui::Checkbox(I18n::TrId("settings_draw_paths"),      &m_s.DrawPathLines);
        ImGui::Checkbox(I18n::TrId("settings_draw_labels"),     &m_s.DrawTargetLabels);
        ImGui::Checkbox(I18n::TrId("settings_auto_heuristic"),  &m_s.UseAutoHeuristic);
        ImGui::Checkbox(I18n::TrId("settings_draw_transitions"),&m_s.DrawTransitions);
        ImGui::Checkbox(I18n::TrId("settings_draw_walkable"),   &m_s.DrawWalkable);
        ImGui::SliderFloat(I18n::TrId("settings_line_thickness"), &m_s.LineThickness, 1.0f, 6.0f, "%.1f");

        ImGui::Separator();
        ImGui::ColorEdit4(I18n::TrId("color_path_line"),   &m_s.PathLineColor.x);
        ImGui::ColorEdit4(I18n::TrId("color_target_dot"),  &m_s.TargetDotColor.x);
        ImGui::ColorEdit4(I18n::TrId("color_transition"),  &m_s.TransitionColor.x);
        ImGui::ColorEdit4(I18n::TrId("color_walkable"),    &m_s.WalkableColor.x);

        ImGui::Separator();
        ImGui::Checkbox(I18n::TrId("settings_show_leveling"),   &m_s.ShowLevelingHud);
        ImGui::Checkbox(I18n::TrId("settings_lock_leveling"),   &m_s.LockLevelingHud);
        ImGui::Checkbox(I18n::TrId("settings_show_optional"),   &m_s.ShowOptionalSteps);
        ImGui::Checkbox(I18n::TrId("settings_hide_completed"),  &m_s.HideCompletedSteps);
        ImGui::SliderFloat(I18n::TrId("settings_hud_alpha"),    &m_s.LevelingHudAlpha, 0.25f, 1.0f, "%.2f");
        if (ImGui::Button(I18n::TrId("btn_reset_progress"))) {
            m_guide.ResetProgress();
            m_guide.SaveProgress(DirectoryPath());
            m_manualZoneIdx = -1;
            m_guideZoneIdx = m_guide.FindZoneForArea(m_areaName);
            m_statusMsg = I18n::Tr("status_progress_reset");
        }

        ImGui::Separator();
        if (ImGui::Button(I18n::TrId("btn_reload_targets"))) {
            m_s.LoadRules(DirectoryPath());
            m_forceRescan = true;
            m_statusMsg = I18n::TrF("status_rules_reloaded", { { "count", std::to_string(m_s.Rules.size()) } });
        }
        ImGui::SameLine();
        if (ImGui::Button(I18n::TrId("btn_dump_zone"))) {
            DumpCurrentZone();
        }

        const std::string summary = I18n::TrF("status_summary", {
            { "area",    m_areaId.empty() ? "-" : m_areaId },
            { "targets", std::to_string(m_targets.size()) },
            { "rules",   std::to_string(m_s.Rules.size()) }
        });
        ImGui::TextUnformatted(summary.c_str());
        const int activeIdx = (m_manualZoneIdx >= 0) ? m_manualZoneIdx : m_guideZoneIdx;
        const std::string matchedName =
            (activeIdx >= 0 && activeIdx < static_cast<int>(m_guide.Zones().size()))
                ? ("Act " + std::to_string(m_guide.Zones()[static_cast<size_t>(activeIdx)].Act) +
                   " - " + m_guide.Zones()[static_cast<size_t>(activeIdx)].Name)
                : "none";
        const std::string guideDiag = "Guide: " + std::to_string(m_guide.Zones().size()) +
            " zones | AreaName: \"" + m_areaName + "\" | Match: " + matchedName;
        ImGui::TextUnformatted(guideDiag.c_str());
        if (!m_statusMsg.empty()) {
            ImGui::TextUnformatted(m_statusMsg.c_str());
        }
    }

    void DrawUI() override {
        if (!HostCompatible() || !ctx()->Game.IsInGame()) {
            ctx()->Overlay.SetWantsOverlayInput(false);
            return;
        }
        if (ctx()->ImGuiContext) {
            ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
        }

        const bool gridChanged = RefreshTerrainCaches();
        const bool roomsChanged = RefreshAreaRooms();
        if (gridChanged || roomsChanged || m_forceRescan) {
            m_forceRescan = false;
            ScanAreaTargets();
        }

        // Keep Leveling HUD updated even when the large map is closed.
        RefreshAreaNameIfNeeded(gridChanged);
        DrawLevelingHud();

        const PluginSDK::MapTransform t = ctx()->Render.GetLargeMapTransform();
        if (!t.IsVisible) return;

        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        if (!dl) return;

        PluginSDK::Entity player;
        m_transitions.clear();
        if (m_s.DrawTransitions) {
            PluginSDK::Snapshot part = ctx()->Game.GetSnapshot(PluginSDK::EntityType::AreaTransition);
            player = std::move(part.Player);
            m_transitions = std::move(part.Entities);
        } else {
            player = ctx()->Entities.GetPlayer();
        }
        if (!player.IsValid) return;

        const float playerZ = player.TerrainHeight;
        const float k = HeightFactor(t);

        if (m_s.DrawWalkable) {
            DrawWalkable(dl, t, playerZ, k);
        }
        if (m_s.DrawPathLines || m_s.DrawTargetLabels) {
            UpdatePathsIfNeeded(static_cast<int>(player.GridPositionX),
                                static_cast<int>(player.GridPositionY));
            DrawTargetPaths(dl, t, playerZ, k);
        }
        if (m_s.DrawTransitions) {
            DrawTransitions(dl, playerZ);
        }
    }

    void SaveSettings() override {
        m_s.Save(DirectoryPath());
        m_guide.SaveProgress(DirectoryPath());
    }

private:
    struct TargetEntry {
        std::string Label;
        int         GridX = 0;
        int         GridY = 0;
        std::vector<ZonePath::GridPt> Path;
    };

    static constexpr int    kStep            = 4;
    static constexpr float  kMinDotSpacingPx = 12.f;
    static constexpr size_t kMaxDots         = 20000;
    static constexpr int    kLevels          = 6;
    static constexpr float  kDedupeDistSq    = 25.f * 25.f;
    static constexpr int    kRepathMoveCells = 12;

    struct WalkPoint {
        uint16_t ix, iy;
        float    z;
    };

    static int LevelOf(unsigned ix, unsigned iy) {
        const unsigned v = ix | iy;
        int level = 0;
        while (level < kLevels - 1 && (v & (1u << level)) == 0) ++level;
        return level;
    }

    bool RefreshTerrainCaches() {
        auto current = ctx()->Terrain.GetWalkableGrid();
        if (current.Data() == m_walkable.Data()) return false;
        auto heights = ctx()->Terrain.GetHeightGrid();
        // Verify walkable pointer didn't flip between the two calls.
        if (ctx()->Terrain.GetWalkableGrid().Data() != current.Data()) return false;
        m_walkable = std::move(current);
        m_heights  = std::move(heights);
        m_areaId   = ctx()->Game.GetAreaId();
        BuildWalkPoints();
        return true;
    }

    bool RefreshAreaRooms() {
        if (!m_rooms.Supported) {
            m_rooms = ctx()->Terrain.GetAreaRooms();
            return m_rooms.Ready;
        }
        const uint64_t rev = ctx()->Terrain.GetAreaRoomsRevision();
        if (rev == m_rooms.Revision) return false;
        m_rooms = ctx()->Terrain.GetAreaRooms();
        return true;
    }

    float SampleHeight(int gx, int gy) const {
        if (!m_heights.Valid()) return 0.f;
        const int hw = m_heights.Width();
        const int hh = m_heights.Height();
        if (gx < 0 || gy < 0 || gx >= hw || gy >= hh) return 0.f;
        const float* hd = m_heights.Data();
        return hd ? hd[static_cast<size_t>(gy) * static_cast<size_t>(hw) + static_cast<size_t>(gx)] : 0.f;
    }

    void AddTargetDeduped(const std::string& label, int gx, int gy) {
        for (const auto& existing : m_targets) {
            const float dx = static_cast<float>(existing.GridX - gx);
            const float dy = static_cast<float>(existing.GridY - gy);
            if (dx * dx + dy * dy <= kDedupeDistSq) return;
        }
        TargetEntry e;
        e.Label = label;
        e.GridX = gx;
        e.GridY = gy;
        m_targets.push_back(std::move(e));
    }

    void ScanAreaTargets() {
        m_targets.clear();
        m_lastPathPlayerX = -99999;
        m_lastPathPlayerY = -99999;

        const std::string areaId = ctx()->Game.GetAreaId();
        if (!areaId.empty()) m_areaId = areaId;

        // 1. Match user rules from config/targets.json.
        std::vector<const TargetRule*> roomRules;
        std::vector<const TargetRule*> tgtRules;
        for (const auto& r : m_s.Rules) {
            if (r.Area != "*" && !ZonePath::WildcardMatch(m_areaId, r.Area)) continue;
            if (r.Kind == "room") roomRules.push_back(&r);
            else if (r.Kind == "tgt") tgtRules.push_back(&r);
        }

        if (m_rooms.Ready && !roomRules.empty()) {
            for (const auto& room : m_rooms.Rooms) {
                for (const TargetRule* r : roomRules) {
                    if (room.Matches(r->Pattern.c_str())) {
                        AddTargetDeduped(r->Label, static_cast<int>(room.GridX), static_cast<int>(room.GridY));
                        break;
                    }
                }
            }
        }

        if (!tgtRules.empty()) {
            ctx()->Terrain.EnumerateTgtLocations([&](const PluginSDK::TgtLocation& loc) {
                for (const TargetRule* r : tgtRules) {
                    if (ZonePath::WildcardMatch(loc.Path, r->Pattern)) {
                        AddTargetDeduped(r->Label, static_cast<int>(loc.X), static_cast<int>(loc.Y));
                        break;
                    }
                }
                return true;
            });
        }

        // 2. Fallback heuristic when no custom rule matched.
        if (m_targets.empty() && m_s.UseAutoHeuristic) {
            static constexpr const char* kFallbackPatterns[] = {
                "*exit*", "*transition*", "*boss*", "*arena*", "*stairs*", "*waypoint*"
            };
            if (m_rooms.Ready) {
                for (const auto& room : m_rooms.Rooms) {
                    for (const char* pat : kFallbackPatterns) {
                        if (room.Matches(pat)) {
                            AddTargetDeduped(ShortName(room.Name),
                                             static_cast<int>(room.GridX), static_cast<int>(room.GridY));
                            break;
                        }
                    }
                }
            }
            ctx()->Terrain.EnumerateTgtLocations([&](const PluginSDK::TgtLocation& loc) {
                for (const char* pat : kFallbackPatterns) {
                    if (ZonePath::WildcardMatch(loc.Path, pat)) {
                        AddTargetDeduped(ShortName(loc.Path),
                                         static_cast<int>(loc.X), static_cast<int>(loc.Y));
                        break;
                    }
                }
                return true;
            });
        }
    }

    static std::string ShortName(const std::string& path) {
        const size_t slash = path.find_last_of("/\\");
        std::string name = (slash == std::string::npos) ? path : path.substr(slash + 1);
        const size_t dot = name.find_last_of('.');
        if (dot != std::string::npos) name.resize(dot);
        return name;
    }

    void UpdatePathsIfNeeded(int playerX, int playerY) {
        if (!m_walkable.Valid() || m_targets.empty()) return;
        const int dx = playerX - m_lastPathPlayerX;
        const int dy = playerY - m_lastPathPlayerY;
        const auto now = std::chrono::steady_clock::now();
        const bool movedEnough = (dx * dx + dy * dy) >= (kRepathMoveCells * kRepathMoveCells);
        const bool firstRun = (m_lastPathPlayerX == -99999);
        if (!firstRun && (!movedEnough || (now - m_lastPathTime) < std::chrono::milliseconds(250))) {
            return;
        }
        m_lastPathPlayerX = playerX;
        m_lastPathPlayerY = playerY;
        m_lastPathTime = now;

        const uint8_t* grid = m_walkable.Data();
        const int w = m_walkable.Width();
        const int h = m_walkable.Height();
        const size_t sz = m_walkable.SizeBytes();

        for (auto& target : m_targets) {
            target.Path = ZonePath::FindPath(grid, w, h, sz, playerX, playerY, target.GridX, target.GridY);
        }
    }

    ImVec2 ProjectGrid(const PluginSDK::MapTransform& t, float gx, float gy, float z,
                       float playerZ, float k) const {
        const float dX = gx - t.PlayerGridX;
        const float dY = gy - t.PlayerGridY;
        const float sx = t.CenterX + t.ScaleX * (dX - dY);
        const float sy = t.CenterY + t.ScaleY * ((z - playerZ) * k - (dX + dY));
        return ImVec2(sx, sy);
    }

    void DrawTargetPaths(ImDrawList* dl, const PluginSDK::MapTransform& t, float playerZ, float k) {
        if (!std::isfinite(t.ScaleX) || !std::isfinite(t.ScaleY) ||
            t.ScaleX == 0.f || t.ScaleY == 0.f) return;

        const ImU32 lineCol = ImGui::ColorConvertFloat4ToU32(m_s.PathLineColor);
        const ImU32 dotCol  = ImGui::ColorConvertFloat4ToU32(m_s.TargetDotColor);
        const ImU32 bgCol   = IM_COL32(0, 0, 0, 210);

        std::vector<ImVec2> screenPts;
        for (const auto& target : m_targets) {
            if (m_s.DrawPathLines && target.Path.size() >= 2) {
                screenPts.clear();
                screenPts.reserve(target.Path.size());
                for (const auto& pt : target.Path) {
                    const float z = SampleHeight(pt.x, pt.y);
                    screenPts.push_back(ProjectGrid(t, static_cast<float>(pt.x),
                                                    static_cast<float>(pt.y), z, playerZ, k));
                }
                dl->AddPolyline(screenPts.data(), static_cast<int>(screenPts.size()),
                                lineCol, ImDrawFlags_None, m_s.LineThickness);
            }

            const float tz = SampleHeight(target.GridX, target.GridY);
            const ImVec2 pos = ProjectGrid(t, static_cast<float>(target.GridX),
                                           static_cast<float>(target.GridY), tz, playerZ, k);
            dl->AddCircleFilled(pos, 5.f, dotCol);

            if (m_s.DrawTargetLabels && !target.Label.empty()) {
                const ImVec2 txtPos(pos.x + 8.f, pos.y - 7.f);
                dl->AddText(ImVec2(txtPos.x + 1.f, txtPos.y + 1.f), bgCol, target.Label.c_str());
                dl->AddText(txtPos, dotCol, target.Label.c_str());
            }
        }
    }

    void DrawTransitions(ImDrawList* dl, float playerZ) {
        const ImU32 col = ImGui::ColorConvertFloat4ToU32(m_s.TransitionColor);
        for (const auto& e : m_transitions) {
            if (!e.IsValid) continue;
            float sx = 0.f, sy = 0.f;
            if (ctx()->Render.GridToLargeMap(e.GridPositionX, e.GridPositionY,
                                             e.TerrainHeight - playerZ, sx, sy)) {
                dl->AddCircleFilled(ImVec2(sx, sy), 5.f, col);
            }
        }
    }

    void DumpCurrentZone() {
        const std::filesystem::path outPath = DirectoryPath() / "config" / "zone_dump.txt";
        std::error_code ec;
        std::filesystem::create_directories(outPath.parent_path(), ec);
        std::ofstream out(outPath);
        if (!out.is_open()) {
            m_statusMsg = I18n::Tr("status_dump_failed");
            return;
        }

        const PluginSDK::Entity player = ctx()->Entities.GetPlayer();
        const float px = player.IsValid ? player.GridPositionX : 0.f;
        const float py = player.IsValid ? player.GridPositionY : 0.f;
        const std::string areaId = ctx()->Game.GetAreaId();

        out << "AreaId: " << areaId << "\n";
        out << "PlayerGrid: (" << px << ", " << py << ")\n\n";

        struct DumpRow { float dist; float x; float y; std::string name; };

        std::vector<DumpRow> roomRows;
        const auto rooms = ctx()->Terrain.GetAreaRooms();
        if (rooms.Ready) {
            for (const auto& r : rooms.Rooms) {
                const float d = std::hypot(r.GridX - px, r.GridY - py);
                roomRows.push_back({ d, r.GridX, r.GridY, r.Name });
            }
        }
        std::sort(roomRows.begin(), roomRows.end(), [](const DumpRow& a, const DumpRow& b) {
            return a.dist < b.dist;
        });

        out << "=== ROOMS (" << roomRows.size() << ", nearest first) ===\n";
        for (const auto& r : roomRows) {
            out << std::fixed << std::setprecision(1)
                << "dist=" << r.dist << " grid=(" << r.x << "," << r.y << ") " << r.name << "\n";
        }

        std::vector<DumpRow> tgtRows;
        ctx()->Terrain.EnumerateTgtLocations([&](const PluginSDK::TgtLocation& loc) {
            const float d = std::hypot(loc.X - px, loc.Y - py);
            tgtRows.push_back({ d, loc.X, loc.Y, loc.Path });
            return true;
        });
        std::sort(tgtRows.begin(), tgtRows.end(), [](const DumpRow& a, const DumpRow& b) {
            return a.dist < b.dist;
        });

        out << "\n=== TGT LOCATIONS (" << tgtRows.size() << ", nearest first) ===\n";
        for (const auto& r : tgtRows) {
            out << std::fixed << std::setprecision(1)
                << "dist=" << r.dist << " grid=(" << r.x << "," << r.y << ") " << r.name << "\n";
        }

        ctx()->Log.Info(("ZonePathRadar: dumped zone to " + outPath.string()).c_str());
        m_statusMsg = I18n::TrF("status_dump_ok", {
            { "rooms", std::to_string(roomRows.size()) },
            { "tgts",  std::to_string(tgtRows.size()) }
        });
    }

    void BuildWalkPoints() {
        for (auto& level : m_levels) level.clear();
        if (!m_walkable.Valid()) return;
        const uint8_t* grid = m_walkable.Data();
        const int w = m_walkable.Width();
        const int h = m_walkable.Height();
        const size_t sizeBytes = m_walkable.SizeBytes();
        if (!grid || w <= 0 || h <= 0 || sizeBytes == 0) return;
        if (w / kStep > 0xFFFF || h / kStep > 0xFFFF) return;

        for (int gy = 0; gy < h; gy += kStep) {
            for (int gx = 0; gx < w; gx += kStep) {
                if (!ZonePath::IsCellWalkable(grid, w, h, sizeBytes, gx, gy)) continue;
                const float z = SampleHeight(gx, gy);
                const unsigned ix = static_cast<unsigned>(gx / kStep);
                const unsigned iy = static_cast<unsigned>(gy / kStep);
                m_levels[LevelOf(ix, iy)].push_back(
                    { static_cast<uint16_t>(ix), static_cast<uint16_t>(iy), z });
            }
        }
    }

    float HeightFactor(const PluginSDK::MapTransform& t) {
        constexpr float kProbeZ = 1000.f;
        float ax = 0.f, ay = 0.f, bx = 0.f, by = 0.f;
        if (ctx()->Render.GridToLargeMap(t.PlayerGridX, t.PlayerGridY, 0.f, ax, ay) &&
            ctx()->Render.GridToLargeMap(t.PlayerGridX, t.PlayerGridY, kProbeZ, bx, by) &&
            ax == t.CenterX && ay == t.CenterY && bx == t.CenterX) {
            const float f = (by - ay) / (kProbeZ * t.ScaleY);
            if (std::isfinite(f)) m_heightFactor = f;
        }
        if (m_heightFactor == 0.f) {
            const float conv = ctx()->Terrain.GetWorldToGridConvertor();
            if (conv > 0.f) m_heightFactor = 1.f / conv;
        }
        return m_heightFactor;
    }

    void RefreshAreaNameIfNeeded(bool gridChanged) {
        const auto now = std::chrono::steady_clock::now();
        if (!gridChanged && !m_areaName.empty() &&
            (now - m_lastAreaCheck) < std::chrono::milliseconds(500)) {
            return;
        }
        m_lastAreaCheck = now;
        const auto snap = ctx()->Game.GetSnapshot(PluginSDK::EntityType::AreaTransition);
        if (!snap.CurrentAreaName.empty() && snap.CurrentAreaName != m_areaName) {
            m_areaName = snap.CurrentAreaName;
            m_manualZoneIdx = -1;
            m_guideZoneIdx = m_guide.FindZoneForArea(m_areaName);
        }
    }

    void DrawLevelingHud() {
        if (!m_s.ShowLevelingHud) {
            ctx()->Overlay.SetWantsOverlayInput(false);
            return;
        }
        if (!m_guide.Loaded()) {
            m_guide.Load(DirectoryPath());
            if (!m_guide.Loaded()) {
                ctx()->Overlay.SetWantsOverlayInput(false);
                return;
            }
        }
        const int activeIdx = (m_manualZoneIdx >= 0) ? m_manualZoneIdx : m_guideZoneIdx;
        if (activeIdx < 0 || activeIdx >= static_cast<int>(m_guide.Zones().size())) {
            ctx()->Overlay.SetWantsOverlayInput(false);
            return;
        }

        const bool interactive = !m_s.LockLevelingHud || ctx()->Game.IsMenuVisible();
        ctx()->Overlay.SetWantsOverlayInput(!m_s.LockLevelingHud);

        const LevelingZone& zone = m_guide.Zones()[static_cast<size_t>(activeIdx)];
        ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoTitleBar |
                                 ImGuiWindowFlags_NoSavedSettings;
        if (!interactive) {
            flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove;
        }

        ImGui::SetNextWindowPos(ImVec2(24.f, 120.f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(320.f, 0.f), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(m_s.LevelingHudAlpha);

        if (ImGui::Begin("##ZonePathLevelingHud", nullptr, flags)) {
            const std::string header = "Act " + std::to_string(zone.Act) + " - " + zone.Name;
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "%s", header.c_str());

            if (interactive) {
                ImGui::SameLine();
                if (ImGui::SmallButton("<##zprev") && activeIdx > 0) {
                    m_manualZoneIdx = activeIdx - 1;
                }
                ImGui::SameLine();
                if (ImGui::SmallButton(">##znext") &&
                    activeIdx + 1 < static_cast<int>(m_guide.Zones().size())) {
                    m_manualZoneIdx = activeIdx + 1;
                }
                if (m_manualZoneIdx >= 0 && m_guideZoneIdx >= 0) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Sync##zsync")) {
                        m_manualZoneIdx = -1;
                    }
                }
            }
            ImGui::Separator();

            bool progressDirty = false;
            for (const auto& step : zone.Steps) {
                if (step.Optional && !m_s.ShowOptionalSteps) continue;
                bool done = m_guide.IsCompleted(step.Id);
                if (done && m_s.HideCompletedSteps) continue;

                ImGui::PushID(step.Id.c_str());
                if (interactive) {
                    if (ImGui::Checkbox("##chk", &done)) {
                        m_guide.SetCompleted(step.Id, done);
                        progressDirty = true;
                    }
                    ImGui::SameLine();
                } else {
                    ImGui::TextUnformatted(done ? "[x]" : "[ ]");
                    ImGui::SameLine();
                }

                if (step.Optional) {
                    ImGui::TextColored(ImVec4(0.65f, 0.65f, 0.70f, 1.0f), "[Opt]");
                    ImGui::SameLine();
                }

                const ImVec4 textCol = done ? ImVec4(0.50f, 0.55f, 0.50f, 0.85f)
                                            : ImVec4(0.95f, 0.95f, 0.95f, 1.0f);
                ImGui::PushStyleColor(ImGuiCol_Text, textCol);
                ImGui::TextWrapped("%s", step.Text.c_str());
                ImGui::PopStyleColor();

                if (!step.Reward.empty()) {
                    ImGui::Indent(22.f);
                    ImGui::TextColored(ImVec4(0.45f, 0.95f, 0.55f, 1.0f), "+ %s", step.Reward.c_str());
                    ImGui::Unindent(22.f);
                }
                ImGui::PopID();
            }

            if (progressDirty) {
                m_guide.SaveProgress(DirectoryPath());
            }
        }
        ImGui::End();
    }

    void DrawWalkable(ImDrawList* dl, const PluginSDK::MapTransform& t, float playerZ, float k) {
        if (!std::isfinite(t.ScaleX) || !std::isfinite(t.ScaleY) ||
            t.ScaleX == 0.f || t.ScaleY == 0.f) return;
        const float spacing = kStep * std::hypot(t.ScaleX, t.ScaleY);
        const ImVec2 clipMin = dl->GetClipRectMin();
        const ImVec2 clipMax = dl->GetClipRectMax();

        m_dots.clear();
        for (int level = kLevels - 1; level >= 0; --level) {
            if (spacing * static_cast<float>(1u << level) < kMinDotSpacingPx) break;
            const size_t before = m_dots.size();
            for (const WalkPoint& p : m_levels[level]) {
                const ImVec2 pos = ProjectGrid(t, static_cast<float>(p.ix * kStep),
                                               static_cast<float>(p.iy * kStep), p.z, playerZ, k);
                if (pos.x < clipMin.x - 2.f || pos.x > clipMax.x ||
                    pos.y < clipMin.y - 2.f || pos.y > clipMax.y) continue;
                m_dots.push_back(pos);
            }
            if (m_dots.size() > kMaxDots) {
                m_dots.resize(before);
                break;
            }
        }

        const ImU32 color = ImGui::ColorConvertFloat4ToU32(m_s.WalkableColor);
        for (const ImVec2& d : m_dots) {
            dl->AddRectFilled(d, ImVec2(d.x + 2.f, d.y + 2.f), color, 0.0f, ImDrawFlags_StrokeLegacy);
        }
    }

    ZonePathSettings                      m_s;
    LevelingGuide                         m_guide;
    PluginSDK::WalkableGridHandle         m_walkable;
    PluginSDK::HeightGridHandle           m_heights;
    PluginSDK::AreaRooms                  m_rooms;
    std::string                           m_areaId;
    std::string                           m_areaName;
    std::string                           m_statusMsg;
    int                                   m_guideZoneIdx    = -1;
    int                                   m_manualZoneIdx   = -1;
    std::chrono::steady_clock::time_point m_lastAreaCheck{};
    std::vector<TargetEntry>              m_targets;
    std::vector<PluginSDK::Entity>        m_transitions;
    std::vector<WalkPoint>                m_levels[kLevels];
    std::vector<ImVec2>                   m_dots;
    float                                 m_heightFactor    = 0.f;
    int                                   m_lastPathPlayerX = -99999;
    int                                   m_lastPathPlayerY = -99999;
    std::chrono::steady_clock::time_point m_lastPathTime{};
    bool                                  m_forceRescan     = false;
};

extern "C" PLUGIN_API PluginSDK::Plugin* CreatePlugin() {
    return new ZonePathRadarPlugin();
}

extern "C" PLUGIN_API void DestroyPlugin(PluginSDK::Plugin* p) {
    delete p;
}

POEFIXER_PLUGIN_INFO(
    "ZonePathRadar",
    "Zone Path Radar",
    "1.0.0",
    "Custom",
    "Draws full-map A* pathing lines to zone exits, rooms and TGT targets on the large map.")
