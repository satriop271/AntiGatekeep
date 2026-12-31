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

#include "AtlasBookmarks.h"
#include "AtlasContent.h"
#include "AtlasMouse.h"
#include "CableWays.h"
#include "ExpeditionChests.h"
#include "ExpeditionPlanner.h"
#include "ExpeditionRecipes.h"
#include "ExpeditionRerolls.h"
#include "IconTexture.h"
#include "LevelingGuide.h"
#include "ManaWindow.h"
#include "Pathfinder.h"
#include "SettingsWidgets.h"
#include "Strongbox.h"
#include "TempleAtlas.h"
#include "TempleDump.h"
#include "TemplePlanner.h"
#include "TempleReader.h"
#include "TempleView.h"
#include "WispInfo.h"
#include "ExpeditionRelics.h"
#include "ExpeditionRunes.h"
#include "ZonePathSettings.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>
#include <sstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <tuple>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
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
        if (!m_s.ExpWeightsKnown) m_s.ImportExpeditionProfile(DirectoryPath());
        m_guide.Load(DirectoryPath(), m_s.GuideFile);
        if (m_guide.Loaded()) m_s.GuideFile = m_guide.ActiveGuideFile();
        LoadTimerState();
        ctx()->Log.Info(("ZonePathRadar enabled (guide=" + m_s.GuideFile +
                         ", zones=" + std::to_string(m_guide.Zones().size()) + ")").c_str());
    }

    void OnDisable() override {
        m_guide.SaveProgress(DirectoryPath());
        SaveTimerState();
        ctx()->Overlay.SetWantsOverlayInput(false);
        KeepGameInFront(false);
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
        m_charName.clear();
        m_charKey.clear();
        m_playerLevel = 0;
        m_areaLevel = 0;
        m_lastVendorCheckedLevel = 0;
        m_lastFlaskTier = 0;
        m_lastFlaskAct = 0;
        m_questDropCollected = false;
        m_guideZoneIdx = -1;
        m_manualZoneIdx = -1;
        m_vendorWasOpen = false;
        m_isTownOrHideout = false;
        m_isEndgame = false;
        m_rituals.clear();
        m_abysses.clear();
        m_breaches.clear();
        RequestWispScan(false);
        if (m_sleepingDumpPending) ctx()->Overlay.SetEntityScanFlags(0);
        m_sleepingDumpPending = false;
        m_wispAreas.clear();
        m_boxAreas.clear();
        m_seenDeliShards.clear();
        m_expeditions.clear();
        m_runeshapes.clear();
        m_runeshapePos.clear();
        m_runeshapeOffers.clear();
        m_toggledRuneshapes.clear();
        ClearExpedition();
        m_atlasMouse.Wait();
        m_atlasTrip.reset();
        m_atlasOpen = m_atlasLoaded = false;
        ctx()->Log.Info("ZonePathRadar disabled");
    }

    void DrawSettings() override {
        if (ctx()->ImGuiContext) {
            ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
        }

        const Ui::Theme theme;
        ImGui::PushID("AntiGatekeep");
        DrawSettingsHeader();
        if (ImGui::BeginTabBar("##tabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
            const auto tab = [](const char* label, auto&& draw) {
                if (!ImGui::BeginTabItem(label)) return;
                draw();
                ImGui::EndTabItem();
            };
            tab(I18n::TrId("tab_map"),        [&] { DrawMapTab(); });
            tab(I18n::TrId("tab_endgame"),    [&] { DrawEndgameTab(); });
            tab(I18n::TrId("tab_radar"),      [&] { DrawRadarTab(); });
            tab(I18n::TrId("tab_expedition"), [&] { DrawExpeditionTab(); });
            tab(I18n::TrId("tab_atlas"),      [&] { DrawAtlasTab(); });
            tab(I18n::TrId("tab_temple"),     [&] { DrawTempleTab(); });
            tab(I18n::TrId("tab_temple_plan"), [&] { DrawTemplePlanTab(); });
            tab(I18n::TrId("tab_campaign"),   [&] { DrawCampaignTab(); });
            tab(I18n::TrId("tab_tools"),      [&] { DrawToolsTab(); });
            ImGui::EndTabBar();
        }
        ImGui::PopID();
    }

    void DrawUI() override {
        Timed("whole frame", [&] { DrawFrame(); });
    }

    bool InExpeditionLogbook() const { return ZonePath::WildcardMatch(m_areaId, "*ExpeditionLogBook*"); }

    void DrawFrame() {
        KeepGameInFront(std::exchange(m_takesMouse, false));
        if (!HostCompatible()) {
            ctx()->Overlay.SetWantsOverlayInput(false);
            return;
        }
        // Tick before IsInGame() so loading screens & char-select keep ticking while PoE2 is focused.
        TickSpeedrunTimer();
        if (!ctx()->Game.IsInGame()) {
            ctx()->Overlay.SetWantsOverlayInput(false);
            return;
        }
        if (ctx()->ImGuiContext) {
            ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
        }

        AppendSleepingDumpWhenReady();
        UpdateManaWindow();

        bool gridChanged = false, roomsChanged = false;
        Timed("terrain", [&] { gridChanged = RefreshTerrainCaches(); });
        Timed("rooms", [&] { roomsChanged = RefreshAreaRooms(); });
        if (gridChanged || roomsChanged || m_forceRescan) {
            m_forceRescan = false;
            Timed("area targets", [&] { ScanAreaTargets(); });
        }

        // Keep Leveling HUD, Status Mini-HUD, League HUD, and Runeshape HUD updated even when large map is closed.
        RefreshAreaNameIfNeeded(gridChanged);
        Timed("Remnants", [&] { RefreshRuneshapes(gridChanged); });
        if (OverlayHidden()) {
            UpdateHidden();
            return;
        }
        Timed("leveling guide", [&] { DrawLevelingHud(); });
        Timed("status", [&] { DrawStatusMiniHud(); });
        Timed("league rewards", [&] { DrawLeagueRewardHud(); });
        Timed("Expedition window", [&] { DrawExpeditionWindow(); });
        if (!InExpeditionLogbook()) Timed("temple", [&] { DrawTemplePlan(); });
        DrawManaWindow();
        Timed("atlas", [&] { DrawAtlasBookmarks(); });
        Timed("vendor", [&] { CheckVendorWindowAndApplyRegex(); });

        RequestWispScan((m_s.ShowWisps || m_s.ShowStrongboxes) && !m_isTownOrHideout);

        // Hide pathing lines in town/hideout.
        if (m_isTownOrHideout) return;

        // Exclude The Fortress (ChayulaLeague_Tower) from map dots/lines.
        if (ZonePath::WildcardMatch(m_areaId, "*ChayulaLeague*") ||
            ZonePath::WildcardMatch(m_areaId, "*Fortress*")) return;

        if (m_s.ShowWisps || m_s.ShowStrongboxes) {
            LoadWispIconsOnce();
            if (m_s.ShowStrongboxes) Timed("strongboxes", [&] { UpdateStrongboxes(); });
            Timed("wisps", [&] { UpdateWisps(); });
            DrawStrongboxesOnMinimap();
            DrawWispsOnMinimap();
            Timed("strongbox list", [&] { DrawStrongboxHud(); });
        }

        Timed("Remnants on the minimap", [&] { DrawRuneshapesOnMinimap(); });

        if (m_s.ShowExpeditionPlanner) {
            Timed("Expedition plan", [&] { UpdateExpeditionPlan(); });
            if (ImDrawList* bgDl = ImGui::GetBackgroundDrawList()) {
                if (m_s.ShowExpChestsGround) DrawChestsOnGround(bgDl);
                if (m_s.ShowExpWorldRing) DrawExpeditionWorldRings(bgDl);
                if (m_s.ShowExpChestsMinimap) DrawChestsOnMinimap(bgDl);
                if (m_s.ShowExpMinimapNext) DrawExpeditionNextOnMinimap(bgDl);
                Timed("game's reward list", [&] { WatchGameList(); });
                DrawSuggestedReward(bgDl);
            }
        }

        const PluginSDK::MapTransform t = ctx()->Render.GetLargeMapTransform();
        if (!t.IsVisible) return;

        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        if (!dl) return;

        PluginSDK::Entity player;
        m_transitions.clear();
        m_waypoints.clear();
        m_checkpoints.clear();
        if (m_s.DrawTransitions || m_s.DrawPathLines) {
            PluginSDK::Snapshot part = ActiveSnapshot(PluginSDK::EntityType::AreaTransition);
            player = std::move(part.Player);
            m_transitions = std::move(part.Entities);
        } else {
            player = ctx()->Entities.GetPlayer();
        }
        if (!player.IsValid) return;

        // Collect live Waypoint, Checkpoint, Ritual, Abyss, Breach/Delirium & Expedition entities.
        m_rituals.clear();
        m_abysses.clear();
        m_breaches.clear();
        m_expeditions.clear();
        {
            const bool inAbyssDepths = ZonePath::WildcardMatch(m_areaId, "*Abyss*");
            const bool inExpeditionLogbook = InExpeditionLogbook();
            // Grand Expeditions have none of the other leagues.
            const bool wantRituals = !inExpeditionLogbook && (m_s.ShowRitualDot || m_s.ShowRitualLine);
            const bool wantAbysses = !inExpeditionLogbook && !inAbyssDepths && (m_s.ShowAbyssDot || m_s.ShowAbyssLine);
            const bool wantBreaches = !inExpeditionLogbook && (m_s.ShowBreachDot || m_s.ShowBreachLine);
            std::vector<PluginSDK::Entity> rawAbyss;
            std::vector<PluginSDK::Entity> rawExpedition;
            auto isExpeditionNpcPath = [](const std::wstring& p) {
                return p.find(L"Expedition") != std::wstring::npos ||
                       p.find(L"Dannig") != std::wstring::npos ||
                       p.find(L"Tujen") != std::wstring::npos ||
                       p.find(L"Gwennen") != std::wstring::npos ||
                       p.find(L"Rog") != std::wstring::npos;
            };
            auto addDedup = [](std::vector<PluginSDK::Entity>& dst, PluginSDK::Entity&& e) {
                for (const auto& ex : dst) {
                    const float dx = ex.GridPositionX - e.GridPositionX;
                    const float dy = ex.GridPositionY - e.GridPositionY;
                    if (dx * dx + dy * dy < 30.f * 30.f) return;
                }
                dst.push_back(std::move(e));
            };
            auto scanType = [&](PluginSDK::EntityType et) {
                PluginSDK::Snapshot s = ActiveSnapshot(et);
                for (auto& e : s.Entities) {
                    if (!e.IsValid) continue;
                    const auto& p = e.Path;
                    if (et == PluginSDK::EntityType::OtherImportant &&
                        (p.find(L"Waypoint") != std::wstring::npos || p.find(L"waypoint") != std::wstring::npos)) {
                        m_waypoints.push_back(std::move(e));
                    } else if (et == PluginSDK::EntityType::OtherImportant &&
                               (p.find(L"Checkpoint") != std::wstring::npos || p.find(L"CheckPoint") != std::wstring::npos ||
                                p.find(L"checkpoint") != std::wstring::npos)) {
                        m_checkpoints.push_back(std::move(e));
                    } else if (wantRituals &&
                               (p.find(L"Ritual") != std::wstring::npos || p.find(L"ritual") != std::wstring::npos)) {
                        addDedup(m_rituals, std::move(e));
                    } else if (wantAbysses &&
                               (p.find(L"Abyss") != std::wstring::npos || p.find(L"abyss") != std::wstring::npos)) {
                        rawAbyss.push_back(std::move(e));
                    } else if (wantBreaches &&
                               (p.find(L"Breach") != std::wstring::npos || p.find(L"breach") != std::wstring::npos ||
                                p.find(L"DeliriumMirrored") != std::wstring::npos ||
                                p.find(L"DeliriumShard") != std::wstring::npos ||
                                ((p.find(L"Delirium") != std::wstring::npos || p.find(L"Affliction") != std::wstring::npos) &&
                                 p.find(L"Initiator") != std::wstring::npos))) {
                        addDedup(m_breaches, std::move(e));
                    } else if (!inExpeditionLogbook && (m_s.ShowExpeditionDot || m_s.ShowExpeditionLine) &&
                               (et == PluginSDK::EntityType::ExpeditionMarker ||
                                (et == PluginSDK::EntityType::NPC && isExpeditionNpcPath(p)) ||
                                p.find(L"Expedition") != std::wstring::npos)) {
                        rawExpedition.push_back(std::move(e));
                    }
                }
            };
            scanType(PluginSDK::EntityType::OtherImportant);
            const bool wantLeagues = wantRituals || wantAbysses || wantBreaches ||
                                     (!inExpeditionLogbook && (m_s.ShowExpeditionDot || m_s.ShowExpeditionLine));
            if (wantLeagues) {
                scanType(PluginSDK::EntityType::Shrine);
                scanType(PluginSDK::EntityType::Renderable);
            }
            if (!inExpeditionLogbook && (m_s.ShowExpeditionDot || m_s.ShowExpeditionLine)) {
                scanType(PluginSDK::EntityType::NPC);
                scanType(PluginSDK::EntityType::ExpeditionMarker);
            }
            // Persist discovered colored Delirium shards for the whole map so they don't vanish
            // when you walk out of PoE 2's ~150-cell entity network bubble.
            if (wantBreaches) {
                auto isSpecialShard = [](const std::wstring& p) {
                    return p.find(L"DeliriumMirrored") != std::wstring::npos ||
                           p.find(L"DeliriumShard") != std::wstring::npos;
                };
                for (const auto& e : m_breaches) {
                    if (!isSpecialShard(e.Path)) continue;
                    bool found = false;
                    for (auto& cached : m_seenDeliShards) {
                        const float dx = cached.GridPositionX - e.GridPositionX;
                        const float dy = cached.GridPositionY - e.GridPositionY;
                        if (dx * dx + dy * dy < 30.f * 30.f) {
                            cached = e;
                            found = true;
                            break;
                        }
                    }
                    if (!found) m_seenDeliShards.push_back(e);
                }
                // Drop a cached shard only if player is right next to it (<70 cells) and it despawned.
                m_seenDeliShards.erase(
                    std::remove_if(m_seenDeliShards.begin(), m_seenDeliShards.end(), [&](const PluginSDK::Entity& c) {
                        const float pdx = c.GridPositionX - player.GridPositionX;
                        const float pdy = c.GridPositionY - player.GridPositionY;
                        if (pdx * pdx + pdy * pdy > 70.f * 70.f) return false;
                        for (const auto& live : m_breaches) {
                            if (!isSpecialShard(live.Path)) continue;
                            const float dx = live.GridPositionX - c.GridPositionX;
                            const float dy = live.GridPositionY - c.GridPositionY;
                            if (dx * dx + dy * dy < 30.f * 30.f) return false;
                        }
                        return true;
                    }),
                    m_seenDeliShards.end());
                // Re-inject out-of-bubble cached shards into m_breaches for drawing.
                for (const auto& cached : m_seenDeliShards) {
                    PluginSDK::Entity copy = cached;
                    addDedup(m_breaches, std::move(copy));
                }
            }
            // Cluster connected Abyss fissure nodes (<=160 grid cells apart) into 1 marker per Abyss.
            if (!rawAbyss.empty()) {
                std::vector<bool> visited(rawAbyss.size(), false);
                constexpr float kClusterDistSq = 160.f * 160.f;
                for (size_t i = 0; i < rawAbyss.size(); ++i) {
                    if (visited[i]) continue;
                    std::vector<size_t> q = { i };
                    visited[i] = true;
                    size_t bestIdx = i;
                    float bestD2 = (rawAbyss[i].GridPositionX - player.GridPositionX) * (rawAbyss[i].GridPositionX - player.GridPositionX) +
                                   (rawAbyss[i].GridPositionY - player.GridPositionY) * (rawAbyss[i].GridPositionY - player.GridPositionY);
                    for (size_t head = 0; head < q.size(); ++head) {
                        const auto& cur = rawAbyss[q[head]];
                        for (size_t j = 0; j < rawAbyss.size(); ++j) {
                            if (visited[j]) continue;
                            const float dx = cur.GridPositionX - rawAbyss[j].GridPositionX;
                            const float dy = cur.GridPositionY - rawAbyss[j].GridPositionY;
                            if (dx * dx + dy * dy <= kClusterDistSq) {
                                visited[j] = true;
                                q.push_back(j);
                                const float pdx = rawAbyss[j].GridPositionX - player.GridPositionX;
                                const float pdy = rawAbyss[j].GridPositionY - player.GridPositionY;
                                const float d2 = pdx * pdx + pdy * pdy;
                                if (d2 < bestD2) {
                                    bestD2 = d2;
                                    bestIdx = j;
                                }
                            }
                        }
                    }
                    m_abysses.push_back(std::move(rawAbyss[bestIdx]));
                }
            }
            // Cluster Expedition nodes (<=250 grid cells) into 1 dot per encounter, preferring NPC -> Detonator -> nearest.
            if (!rawExpedition.empty()) {
                auto expPriority = [](const PluginSDK::Entity& e) -> int {
                    if (e.EntityType == PluginSDK::EntityType::NPC) return 2;
                    if (e.Path.find(L"Detonator") != std::wstring::npos) return 1;
                    return 0;
                };
                std::vector<bool> visited(rawExpedition.size(), false);
                constexpr float kExpClusterDistSq = 250.f * 250.f;
                for (size_t i = 0; i < rawExpedition.size(); ++i) {
                    if (visited[i]) continue;
                    std::vector<size_t> q = { i };
                    visited[i] = true;
                    size_t bestIdx = i;
                    int bestPrio = expPriority(rawExpedition[i]);
                    float bestD2 = (rawExpedition[i].GridPositionX - player.GridPositionX) * (rawExpedition[i].GridPositionX - player.GridPositionX) +
                                   (rawExpedition[i].GridPositionY - player.GridPositionY) * (rawExpedition[i].GridPositionY - player.GridPositionY);
                    for (size_t head = 0; head < q.size(); ++head) {
                        const auto& cur = rawExpedition[q[head]];
                        for (size_t j = 0; j < rawExpedition.size(); ++j) {
                            if (visited[j]) continue;
                            const float dx = cur.GridPositionX - rawExpedition[j].GridPositionX;
                            const float dy = cur.GridPositionY - rawExpedition[j].GridPositionY;
                            if (dx * dx + dy * dy <= kExpClusterDistSq) {
                                visited[j] = true;
                                q.push_back(j);
                                const int prio = expPriority(rawExpedition[j]);
                                const float pdx = rawExpedition[j].GridPositionX - player.GridPositionX;
                                const float pdy = rawExpedition[j].GridPositionY - player.GridPositionY;
                                const float d2 = pdx * pdx + pdy * pdy;
                                if (prio > bestPrio || (prio == bestPrio && d2 < bestD2)) {
                                    bestPrio = prio;
                                    bestD2 = d2;
                                    bestIdx = j;
                                }
                            }
                        }
                    }
                    m_expeditions.push_back(std::move(rawExpedition[bestIdx]));
                }
            }
        }

        RefineTargetsWithTransitions();

        const float playerZ = player.TerrainHeight;
        const float k = HeightFactor(t);

        if (m_s.DrawWalkable) {
            DrawWalkable(dl, t, playerZ, k);
        }
        if (m_s.DrawPathLines || m_s.DrawTargetLabels) {
            Timed("paths", [&] { UpdatePathsIfNeeded(static_cast<int>(player.GridPositionX), static_cast<int>(player.GridPositionY)); });
            DrawTargetPaths(dl, t, playerZ, k);
        }
        if (m_s.DrawTransitions) {
            DrawTransitions(dl, playerZ);
        }
        DrawWaypoints(dl, playerZ);
        Timed("league markers", [&] {
            DrawEndgameLeagueMarkers(dl, t, static_cast<int>(player.GridPositionX), static_cast<int>(player.GridPositionY), playerZ, k);
        });
        Timed("monsters", [&] { DrawMonsterRadar(dl, playerZ); });
        DrawStrongboxesOnMap(dl, playerZ);
        DrawWisps(dl, playerZ);
        if (m_s.ShowExpeditionPlanner && m_s.ShowExpChestsOnMap) {
            DrawChestRings(dl, 2.5f, [&](const ExpMark& m, float& x, float& y) { return ctx()->Render.GridToLargeMap(m.X, m.Y, m.Z - playerZ, x, y); });
        }
        DrawExpeditionPlanOnMap(dl, playerZ);
        DrawRuneshapesOnMap(dl, playerZ);   // over the route, so that no reward is covered
    }

    void SaveSettings() override {
        m_s.Save(DirectoryPath());
        m_guide.SaveProgress(DirectoryPath());
        SaveTimerState();
    }

private:
    enum class StaticLeagueKind : uint8_t {
        None = 0,
        LeagueChest,
        StoneCircle,
        Expedition,
        VaalTemple
    };

    struct TargetEntry {
        std::string Label;
        std::string RawName;
        std::string StepId;
        CampaignCategory FallbackCat = CampaignCategory::OptionalSide;
        bool        HasExplicitCat = false;
        int         GridX = 0;
        int         GridY = 0;
        bool        SnappedToTransition = false;
        bool        IsWaypoint = false;
        StaticLeagueKind LeagueKind = StaticLeagueKind::None;
        std::vector<ZonePath::GridPt> Path;
        bool        Unreachable = false;    // no way was found, which takes the longest to find out
        ZonePath::GridPt Short{ -1, -1 };   // or only one to this cell near it
    };

    static constexpr int    kStep            = 4;
    static constexpr float  kMinDotSpacingPx = 12.f;
    static constexpr size_t kMaxDots         = 20000;
    static constexpr int    kLevels          = 6;
    static constexpr float  kDedupeDistSq    = 25.f * 25.f;
    static constexpr int    kRepathMoveCells = 6;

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
        m_seenDeliShards.clear();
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

    ImVec4 ColorForCategory(CampaignCategory cat) const {
        switch (cat) {
            case CampaignCategory::NextZone:          return m_s.NextZoneColor;
            case CampaignCategory::RequiredObjective: return m_s.RequiredObjColor;
            case CampaignCategory::OptionalSide:      return m_s.OptionalSideColor;
            case CampaignCategory::Completed:         return m_s.CompletedColor;
        }
        return m_s.OptionalSideColor;
    }

    CampaignCategory GuessFallbackCategory(const std::string& label, const std::string& rawName) const {
        if (ZonePath::WildcardMatch(label, "*next*") || ZonePath::WildcardMatch(label, "*exit*") ||
            ZonePath::WildcardMatch(rawName, "*exit*")) {
            return CampaignCategory::NextZone;
        }
        if (ZonePath::WildcardMatch(label, "*waypoint*") || ZonePath::WildcardMatch(rawName, "*waypoint*") ||
            ZonePath::WildcardMatch(rawName, "*tree_of_souls*") || ZonePath::WildcardMatch(rawName, "*quest*") ||
            ZonePath::WildcardMatch(rawName, "*altar*")) {
            return CampaignCategory::RequiredObjective;
        }
        if (ZonePath::WildcardMatch(label, "*boss*") || ZonePath::WildcardMatch(label, "*arena*") ||
            ZonePath::WildcardMatch(rawName, "*boss*") || ZonePath::WildcardMatch(rawName, "*arena*")) {
            // Check if the current zone has any required (non-optional) kill/boss step.
            if (m_guideZoneIdx >= 0 && m_guideZoneIdx < static_cast<int>(m_guide.Zones().size())) {
                bool hasReqKill = false;
                bool hasOptKill = false;
                for (const auto& s : m_guide.Zones()[static_cast<size_t>(m_guideZoneIdx)].Steps) {
                    if (ZonePath::WildcardMatch(s.Text, "*kill*") || ZonePath::WildcardMatch(s.Text, "*boss*")) {
                        if (s.Optional) hasOptKill = true;
                        else hasReqKill = true;
                    }
                }
                if (hasOptKill && !hasReqKill) return CampaignCategory::OptionalSide;
            }
            return CampaignCategory::RequiredObjective;
        }
        return CampaignCategory::OptionalSide;
    }

    static bool ParseExplicitCategory(const std::string& cat, CampaignCategory& out) {
        if (cat == "next")     { out = CampaignCategory::NextZone; return true; }
        if (cat == "main")     { out = CampaignCategory::RequiredObjective; return true; }
        if (cat == "optional") { out = CampaignCategory::OptionalSide; return true; }
        return false;
    }

    void AddTargetDeduped(const std::string& label, const std::string& rawName, int gx, int gy,
                          const std::string& explicitCat = {}, StaticLeagueKind leagueKind = StaticLeagueKind::None) {
        for (const auto& existing : m_targets) {
            const float dx = static_cast<float>(existing.GridX - gx);
            const float dy = static_cast<float>(existing.GridY - gy);
            if (dx * dx + dy * dy <= kDedupeDistSq) return;
        }
        TargetEntry e;
        e.Label       = label;
        e.RawName     = rawName;
        e.HasExplicitCat = ParseExplicitCategory(explicitCat, e.FallbackCat);
        if (!e.HasExplicitCat) {
            e.FallbackCat = GuessFallbackCategory(label, rawName);
        }
        if (const LevelingStep* step = m_guide.MatchStepForTarget(m_guideZoneIdx, label, rawName)) {
            e.StepId = step->Id;
        }
        e.GridX = gx;
        e.GridY = gy;
        e.IsWaypoint = ZonePath::WildcardMatch(rawName, "*waypoint*") ||
                       ZonePath::WildcardMatch(label, "*waypoint*");
        e.LeagueKind = leagueKind;
        m_targets.push_back(std::move(e));
    }

    static bool IsLikelyPoiRoom(const std::string& path) {
        // Match explicit POI keywords on filename only (never blanket */Unique/* which
        // spams decorative rooms like summoning_*, bone_glyph_*, loreobject_*, unique_01).
        const std::string fname = ShortName(path);
        static constexpr const char* kPoi[] = {
            "*exit*", "*entrance*", "*transition*",
            "*boss*", "*arena*", "*waypoint*", "*stairs*", "*portal*",
            "*altar*", "*shrine*", "*trial*", "*encounter*", "*quest*", "*tree_of_souls*"
        };
        for (const char* pat : kPoi) {
            if (ZonePath::WildcardMatch(fname, pat)) return true;
        }
        return false;
    }

    static bool IsFillerRoom(const std::string& path) {
        // Never treat explicit Fill/Overlay/Jut folders, checkpoints, or structural
        // hallway tiles (e.g. Bossleadup_St_2, Bossleadup_Cnr_1) as POIs.
        static constexpr const char* kHardSkip[] = {
            "*/Fill/*", "*/Fills/*", "*/Overlay/*", "*/Overlays/*", "*/Jut/*",
            "*checkpoint*", "*leadup*",
            "*_st_*", "*_cc_*", "*_cv_*", "*_cnr_*", "*_tri_*", "*_end_*", "*_quad_*",
            "*/St_*", "*/Tri_*", "*/Cnr_*", "*/Cc_*", "*/Cv_*"
        };
        for (const char* pat : kHardSkip) {
            if (ZonePath::WildcardMatch(path, pat)) return true;
        }
        // Protect real exits/bosses/arenas/stairs by FILENAME only (never parent folders like BossPath/).
        const std::string fname = ShortName(path);
        static constexpr const char* kProtected[] = {
            "*boss*", "*arena*", "*exit*", "*entrance*", "*stairs*", "*waypoint*"
        };
        for (const char* pat : kProtected) {
            if (ZonePath::WildcardMatch(fname, pat)) return false;
        }
        static constexpr const char* kSkip[] = {
            "*fill*", "*overlay*", "*lore*", "*statue*", "*summoning*", "*glyph*",
            "*connection*", "*connector*", "*bridge*", "*river*",
            "*source*", "*sink*", "*/Road/*", "*road_overlay*", "*wall*",
            "*corridor*", "*hallway*", "*corner*", "*straight*",
            "*junction*", "*deadend*", "*blank*", "*tree_root*",
            "*outloop*", "*jut_*", "*curve*", "*flow*",
            "*stream*", "*cliff*", "*shallow*", "*fence*", "*ledge*",
            "*concave*", "*convex*", "*alleyway*"
        };
        for (const char* pat : kSkip) {
            if (ZonePath::WildcardMatch(path, pat)) return true;
        }
        return false;
    }

    static std::string PrettyRoomLabel(const std::string& path) {
        std::string s = ShortName(path);
        for (char& c : s) {
            if (c == '_' || c == '-') c = ' ';
        }
        // Capitalize first letter of each word.
        bool cap = true;
        for (char& c : s) {
            if (c == ' ') {
                cap = true;
            } else if (cap && c >= 'a' && c <= 'z') {
                c = static_cast<char>(c - ('a' - 'A'));
                cap = false;
            } else {
                cap = false;
            }
        }
        return s;
    }

    void ScanAreaTargets() {
        m_targets.clear();
        m_markerWays.clear();
        m_lastPathPlayerX = -99999;
        m_lastPathPlayerY = -99999;

        const std::string areaId = ctx()->Game.GetAreaId();
        if (!areaId.empty()) m_areaId = areaId;

        // 1. Match area-specific rules first, then global "*" rules from config/targets.json.
        std::vector<const TargetRule*> specificRoomRules;
        std::vector<const TargetRule*> globalRoomRules;
        std::vector<const TargetRule*> tgtRules;
        for (const auto& r : m_s.Rules) {
            const bool isGlobal = (r.Area == "*");
            if (!isGlobal && !ZonePath::WildcardMatch(m_areaId, r.Area)) continue;
            if (r.Kind == "room") {
                if (isGlobal) globalRoomRules.push_back(&r);
                else specificRoomRules.push_back(&r);
            } else if (r.Kind == "tgt") {
                tgtRules.push_back(&r);
            }
        }

        if (m_rooms.Ready) {
            // Detect full-map injected League encounter rooms (Conquerors chest, Stone Circle,
            // Expedition) only in normal maps — never in league-tileset zones (e.g. Abyssal Depths,
            // Breach Tower) where >=50% of the zone's own rooms live under */Leagues/*.
            size_t leagueTilesetRooms = 0;
            for (const auto& room : m_rooms.Rooms) {
                if (ZonePath::WildcardMatch(room.Name, "*/Leagues/*")) ++leagueTilesetRooms;
            }
            const bool isLeagueTilesetZone = !m_rooms.Rooms.empty() &&
                                             (leagueTilesetRooms * 2 >= m_rooms.Rooms.size());
            if (!isLeagueTilesetZone) {
                for (const auto& room : m_rooms.Rooms) {
                    if (IsFillerRoom(room.Name)) continue;
                    const char* lbl = nullptr;
                    StaticLeagueKind kind = StaticLeagueKind::None;
                    if (ZonePath::WildcardMatch(room.Name, "*/Leagues/Conquerors/*")) {
                        lbl = "League Chest";
                        kind = StaticLeagueKind::LeagueChest;
                    } else if (ZonePath::WildcardMatch(room.Name, "*/Leagues/StoneCircle/*")) {
                        lbl = "Stone Circle";
                        kind = StaticLeagueKind::StoneCircle;
                    } else if (ZonePath::WildcardMatch(room.Name, "*/Leagues/Expedition/*")) {
                        lbl = "Expedition";
                        kind = StaticLeagueKind::Expedition;
                    } else if (ZonePath::WildcardMatch(room.Name, "*/Leagues/Incursion/*")) {
                        lbl = "Vaal Temple";
                        kind = StaticLeagueKind::VaalTemple;
                    }
                    if (lbl) {
                        AddTargetDeduped(lbl, room.Name, static_cast<int>(room.GridX), static_cast<int>(room.GridY), {}, kind);
                    }
                }
            }

            // Pass A: area-specific rules.
            for (const auto& room : m_rooms.Rooms) {
                for (const TargetRule* r : specificRoomRules) {
                    if (room.Matches(r->Pattern.c_str())) {
                        AddTargetDeduped(r->Label, room.Name, static_cast<int>(room.GridX), static_cast<int>(room.GridY), r->Category);
                        break;
                    }
                }
            }

            // Pass B: global room rules only when no area-specific rules exist and this is not
            // a league-tileset zone (e.g. Expedition Logbooks, Abyssal Depths, Breach Tower).
            if (specificRoomRules.empty() && !isLeagueTilesetZone) {
                for (const auto& room : m_rooms.Rooms) {
                    if (IsFillerRoom(room.Name)) continue;
                    const std::string fname = ShortName(room.Name);
                    for (const TargetRule* r : globalRoomRules) {
                        const bool hasSlash = (r->Pattern.find('/') != std::string::npos);
                        const bool matched = hasSlash
                            ? room.Matches(r->Pattern.c_str())
                            : ZonePath::WildcardMatch(fname, r->Pattern);
                        if (matched) {
                            AddTargetDeduped(PrettyRoomLabel(room.Name), room.Name,
                                             static_cast<int>(room.GridX), static_cast<int>(room.GridY));
                            break;
                        }
                    }
                }
            }

            // Pass C: allowlist-only auto-detection (POI keywords or campaign-guide
            // step match) so new biomes never spam generic cave/terrain rooms.
            // Skip in league-tileset zones (Expedition Logbooks, Abyssal Depths, Breach Tower).
            if (specificRoomRules.empty() && !isLeagueTilesetZone && m_s.UseAutoHeuristic) {
                for (const auto& room : m_rooms.Rooms) {
                    if (IsFillerRoom(room.Name)) continue;
                    const std::string nice = PrettyRoomLabel(room.Name);
                    const bool matchesGuide =
                        m_guide.MatchStepForTarget(m_guideZoneIdx, nice, "") != nullptr;
                    if (IsLikelyPoiRoom(room.Name) || matchesGuide) {
                        AddTargetDeduped(nice, room.Name,
                                         static_cast<int>(room.GridX), static_cast<int>(room.GridY));
                    }
                }
            }
        }

        if (!tgtRules.empty()) {
            ctx()->Terrain.EnumerateTgtLocations([&](const PluginSDK::TgtLocation& loc) {
                for (const TargetRule* r : tgtRules) {
                    if (ZonePath::WildcardMatch(loc.Path, r->Pattern)) {
                        AddTargetDeduped(r->Label, loc.Path, static_cast<int>(loc.X), static_cast<int>(loc.Y));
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

    // Once an AreaTransition entity enters range, lock the nearest matching room
    // target onto the exact doorway coordinates so the dot & path end at the door.
    void RefineTargetsWithTransitions() {
        if (m_transitions.empty() || m_targets.empty()) return;
        constexpr float kSnapRangeSq = 150.f * 150.f;
        bool changed = false;
        for (auto& target : m_targets) {
            if (target.SnappedToTransition) continue;
            // Only snap exits / side-zone entrances, never boss/quest rooms.
            if (target.FallbackCat == CampaignCategory::RequiredObjective) continue;
            const PluginSDK::Entity* best = nullptr;
            float bestDistSq = kSnapRangeSq;
            for (const auto& tr : m_transitions) {
                if (!tr.IsValid) continue;
                const float dx = tr.GridPositionX - static_cast<float>(target.GridX);
                const float dy = tr.GridPositionY - static_cast<float>(target.GridY);
                const float d2 = dx * dx + dy * dy;
                if (d2 < bestDistSq) {
                    bestDistSq = d2;
                    best = &tr;
                }
            }
            if (best) {
                target.GridX = static_cast<int>(best->GridPositionX);
                target.GridY = static_cast<int>(best->GridPositionY);
                target.SnappedToTransition = true;
                changed = true;
            }
        }
        if (changed) {
            m_lastPathPlayerX = -99999; // trigger immediate repath to exact doorway
        }
    }

    // Looks for the ways again once the player has moved. A target out of reach costs up to 40 ms, so the
    // targets are spread over frames, and those out of reach are tried again only from farther on.
    void UpdatePathsIfNeeded(int playerX, int playerY) {
        if (!m_walkable.Valid() || m_targets.empty()) return;
        const auto farFrom = [&](int x, int y, int cells) {
            const int dx = playerX - x, dy = playerY - y;
            return dx * dx + dy * dy >= cells * cells;
        };
        const auto now = std::chrono::steady_clock::now();
        const bool firstRun = m_lastPathPlayerX == -99999;
        if (firstRun || (m_pathNext >= m_targets.size() && farFrom(m_lastPathPlayerX, m_lastPathPlayerY, kRepathMoveCells) &&
                         now - m_lastPathTime >= std::chrono::milliseconds(250))) {
            m_pathRetry = firstRun || farFrom(m_pathRetryX, m_pathRetryY, 60);
            if (m_pathRetry) {
                m_pathRetryX = playerX;
                m_pathRetryY = playerY;
            }
            m_lastPathPlayerX = playerX;
            m_lastPathPlayerY = playerY;
            m_lastPathTime = now;
            m_pathNext = 0;
        }

        auto staticLeagueNeedsLine = [&](StaticLeagueKind kind) {
            switch (kind) {
                case StaticLeagueKind::LeagueChest: return m_s.DrawMechanicLine;
                case StaticLeagueKind::StoneCircle: return m_s.ShowStoneCircleLine;
                case StaticLeagueKind::Expedition:  return m_s.ShowExpeditionLine;
                case StaticLeagueKind::VaalTemple:  return m_s.ShowVaalTempleLine;
                default: return false;
            }
        };
        while (m_pathNext < m_targets.size() && std::chrono::steady_clock::now() - now < std::chrono::milliseconds(4)) {
            TargetEntry& target = m_targets[m_pathNext++];
            if (target.IsWaypoint ||
                (target.LeagueKind != StaticLeagueKind::None && !staticLeagueNeedsLine(target.LeagueKind))) {
                target.Path.clear();
                continue;
            }
            if (target.Unreachable && !m_pathRetry) continue;
            const auto way = [&](int x, int y, ZonePath::GridPt* stoppedAt) {
                return ZonePath::FindPath(m_walkable.Data(), m_walkable.Width(), m_walkable.Height(), m_walkable.SizeBytes(),
                                          playerX, playerY, x, y, 250000, stoppedAt);
            };
            if (target.Short.x >= 0 && !m_pathRetry) {
                target.Path = way(target.Short.x, target.Short.y, nullptr);
                if (!target.Path.empty()) target.Path.push_back({ target.GridX, target.GridY });
                continue;
            }
            target.Short = { -1, -1 };
            target.Path = way(target.GridX, target.GridY, &target.Short);
            target.Unreachable = target.Path.empty();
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

        const ImU32 bgCol = IM_COL32(0, 0, 0, 210);

        std::vector<ImVec2> screenPts;
        for (const auto& target : m_targets) {
            if (target.IsWaypoint) {
                if (!m_s.DrawWaypoints) continue;
                const float tz = SampleHeight(target.GridX, target.GridY);
                const ImVec2 pt = ProjectGrid(t, static_cast<float>(target.GridX), static_cast<float>(target.GridY), tz, playerZ, k);
                const ImU32 wpCol = ImGui::ColorConvertFloat4ToU32(m_s.WaypointColor);
                dl->AddCircleFilled(pt, m_s.DotRadius + 2.0f, IM_COL32(0, 0, 0, 220), 14);
                dl->AddCircleFilled(pt, m_s.DotRadius, wpCol, 14);
                if (m_s.DrawTargetLabels) {
                    const char* lbl = "WP";
                    const ImVec2 ts = ImGui::CalcTextSize(lbl);
                    const ImVec2 tp(pt.x - ts.x * 0.5f, pt.y - ts.y - m_s.DotRadius - 4.f);
                    dl->AddRectFilled(ImVec2(tp.x - 4.f, tp.y - 2.f),
                                      ImVec2(tp.x + ts.x + 4.f, tp.y + ts.y + 2.f), bgCol, 3.f);
                    dl->AddText(tp, wpCol, lbl);
                }
                continue;
            }
            if (target.LeagueKind != StaticLeagueKind::None) {
                bool showDot = false, showLine = false;
                ImVec4 baseCol = m_s.MechanicColor;
                switch (target.LeagueKind) {
                    case StaticLeagueKind::LeagueChest:
                        showDot = m_s.ShowMechanic; showLine = m_s.DrawMechanicLine; baseCol = m_s.MechanicColor; break;
                    case StaticLeagueKind::StoneCircle:
                        showDot = m_s.ShowStoneCircleDot; showLine = m_s.ShowStoneCircleLine; baseCol = m_s.StoneCircleColor; break;
                    case StaticLeagueKind::Expedition:
                        showDot = m_s.ShowExpeditionDot; showLine = m_s.ShowExpeditionLine; baseCol = m_s.ExpeditionColor; break;
                    case StaticLeagueKind::VaalTemple:
                        showDot = m_s.ShowVaalTempleDot; showLine = m_s.ShowVaalTempleLine; baseCol = m_s.VaalTempleColor; break;
                    default: break;
                }
                if (!showDot && !showLine) continue;
                const ImU32 col = ImGui::ColorConvertFloat4ToU32(baseCol);
                ImVec4 lv = baseCol;
                lv.w = std::clamp(lv.w * m_s.LineAlpha, 0.05f, 1.0f);
                const ImU32 lineCol = ImGui::ColorConvertFloat4ToU32(lv);
                if (m_s.DrawPathLines && showLine && target.Path.size() >= 2) {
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
                if (showDot) {
                    const float tz = SampleHeight(target.GridX, target.GridY);
                    const ImVec2 pos = ProjectGrid(t, static_cast<float>(target.GridX),
                                                   static_cast<float>(target.GridY), tz, playerZ, k);
                    dl->AddCircleFilled(pos, m_s.DotRadius + 2.0f, bgCol, 14);
                    dl->AddCircleFilled(pos, m_s.DotRadius, col, 14);
                    if (m_s.DrawTargetLabels && !target.Label.empty()) {
                        const ImVec2 txtPos(pos.x + m_s.DotRadius + 3.f, pos.y - 7.f);
                        dl->AddText(ImVec2(txtPos.x + 1.f, txtPos.y + 1.f), bgCol, target.Label.c_str());
                        dl->AddText(txtPos, col, target.Label.c_str());
                    }
                }
                continue;
            }
            CampaignCategory cat = target.FallbackCat;
            if (const LevelingStep* step = m_guide.FindStepById(m_guideZoneIdx, target.StepId)) {
                const CampaignCategory stepCat = m_guide.ClassifyStep(*step);
                if (stepCat == CampaignCategory::Completed || !target.HasExplicitCat) {
                    cat = stepCat;
                }
            }
            if (cat == CampaignCategory::Completed && m_s.HideCompletedSteps) continue;

            const ImVec4 baseCol = ColorForCategory(cat);
            const ImU32 col = ImGui::ColorConvertFloat4ToU32(baseCol);
            ImVec4 lineVec = baseCol;
            lineVec.w = std::clamp(lineVec.w * m_s.LineAlpha, 0.05f, 1.0f);
            const ImU32 lineCol = ImGui::ColorConvertFloat4ToU32(lineVec);

            const bool allowLine = m_s.DrawPathLines && (!m_isEndgame || m_s.ShowMapBossLine);
            if (allowLine && target.Path.size() >= 2) {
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
            dl->AddCircleFilled(pos, m_s.DotRadius, col);

            if (m_s.DrawTargetLabels && !target.Label.empty()) {
                const ImVec2 txtPos(pos.x + m_s.DotRadius + 3.f, pos.y - 7.f);
                dl->AddText(ImVec2(txtPos.x + 1.f, txtPos.y + 1.f), bgCol, target.Label.c_str());
                dl->AddText(txtPos, col, target.Label.c_str());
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
                dl->AddCircleFilled(ImVec2(sx, sy), m_s.DotRadius, col);
            }
        }
    }

    void DrawWaypoints(ImDrawList* dl, float playerZ) const {
        const ImU32 bgCol = IM_COL32(0, 0, 0, 220);
        if (m_s.DrawWaypoints && !m_waypoints.empty()) {
            const ImU32 wpCol = ImGui::ColorConvertFloat4ToU32(m_s.WaypointColor);
            for (const auto& wp : m_waypoints) {
                float sx = 0.f, sy = 0.f;
                if (!ctx()->Render.GridToLargeMap(wp.GridPositionX, wp.GridPositionY,
                                                  wp.TerrainHeight - playerZ, sx, sy)) continue;
                const ImVec2 pt(sx, sy);
                dl->AddCircleFilled(pt, m_s.DotRadius + 2.0f, bgCol, 14);
                dl->AddCircleFilled(pt, m_s.DotRadius, wpCol, 14);
                if (m_s.DrawTargetLabels) {
                    const char* lbl = "WP";
                    const ImVec2 ts = ImGui::CalcTextSize(lbl);
                    const ImVec2 tp(pt.x - ts.x * 0.5f, pt.y - ts.y - m_s.DotRadius - 4.f);
                    dl->AddRectFilled(ImVec2(tp.x - 4.f, tp.y - 2.f),
                                      ImVec2(tp.x + ts.x + 4.f, tp.y + ts.y + 2.f), bgCol, 3.f);
                    dl->AddText(tp, wpCol, lbl);
                }
            }
        }
        if (m_s.DrawCheckpoints && !m_checkpoints.empty()) {
            const ImU32 cpCol = ImGui::ColorConvertFloat4ToU32(m_s.CheckpointColor);
            for (const auto& cp : m_checkpoints) {
                float sx = 0.f, sy = 0.f;
                if (!ctx()->Render.GridToLargeMap(cp.GridPositionX, cp.GridPositionY,
                                                  cp.TerrainHeight - playerZ, sx, sy)) continue;
                const ImVec2 pt(sx, sy);
                dl->AddCircleFilled(pt, m_s.DotRadius + 1.4f, bgCol, 12);
                dl->AddCircleFilled(pt, (std::max)(2.5f, m_s.DotRadius - 0.5f), cpCol, 12);
                if (m_s.DrawTargetLabels) {
                    const char* lbl = "CP";
                    const ImVec2 ts = ImGui::CalcTextSize(lbl);
                    const ImVec2 tp(pt.x - ts.x * 0.5f, pt.y - ts.y - m_s.DotRadius - 3.f);
                    dl->AddRectFilled(ImVec2(tp.x - 3.f, tp.y - 1.f),
                                      ImVec2(tp.x + ts.x + 3.f, tp.y + ts.y + 1.f), bgCol, 3.f);
                    dl->AddText(tp, cpCol, lbl);
                }
            }
        }
    }

    struct MarkerWay {
        std::vector<ZonePath::GridPt>         Path;
        int                                   FromX = 0;
        int                                   FromY = 0;
        std::chrono::steady_clock::time_point At{};
    };

    // The way to a marker, looked for again once the player has moved, a few each frame. A map can have
    // dozens of them, and each takes milliseconds.
    const std::vector<ZonePath::GridPt>& WayTo(int x, int y, int playerX, int playerY, std::chrono::steady_clock::time_point until) {
        MarkerWay& way = m_markerWays[{ x, y }];
        const auto now = std::chrono::steady_clock::now();
        const int dx = playerX - way.FromX, dy = playerY - way.FromY;
        const int step = way.Path.empty() ? 40 : kRepathMoveCells;
        const auto wait = std::chrono::milliseconds((std::max)(size_t{250}, m_markerWays.size() * 30));   // so that all get their turn
        const bool isNew = way.At == std::chrono::steady_clock::time_point{};
        if (now >= until || (!isNew && (dx * dx + dy * dy < step * step || now - way.At < wait))) return way.Path;
        way.FromX = playerX;
        way.FromY = playerY;
        way.At = now;
        way.Path = ZonePath::FindPath(m_walkable.Data(), m_walkable.Width(), m_walkable.Height(), m_walkable.SizeBytes(),
                                      playerX, playerY, x, y, 60000);
        return way.Path;
    }

    void DrawEndgameLeagueMarkers(ImDrawList* dl, const PluginSDK::MapTransform& t,
                                  int playerX, int playerY, float playerZ, float k) {
        const ImU32 bgCol = IM_COL32(0, 0, 0, 220);
        const auto budget = std::chrono::steady_clock::now() + std::chrono::milliseconds(4);
        auto drawGroup = [&](const std::vector<PluginSDK::Entity>& list,
                             bool showDot, bool showLine,
                             const ImVec4& color, const char* defaultLabel,
                             bool useBreachDeliSubLabels = false) {
            if ((!showDot && !showLine) || list.empty()) return;
            const ImU32 dotCol = ImGui::ColorConvertFloat4ToU32(color);
            ImVec4 lv = color;
            lv.w = std::clamp(lv.w * m_s.LineAlpha, 0.05f, 1.0f);
            const ImU32 lineCol = ImGui::ColorConvertFloat4ToU32(lv);
            std::vector<ImVec2> screenPts;
            for (const auto& e : list) {
                const char* label = defaultLabel;
                if (useBreachDeliSubLabels) {
                    if (e.Path.find(L"DeliriumMirroredBoss") != std::wstring::npos ||
                        e.Path.find(L"DeliriumShardBoss") != std::wstring::npos) label = "Deli Boss";
                    else if (e.Path.find(L"DeliriumShardElite") != std::wstring::npos) label = "Deli Elite";
                    else if (e.Path.find(L"DeliriumMirrored") != std::wstring::npos ||
                             e.Path.find(L"DeliriumShard") != std::wstring::npos) label = "Deli Shard";
                    else if (e.Path.find(L"Initiator") != std::wstring::npos) label = "Deli Mirror";
                }
                if (showLine && m_s.DrawPathLines && m_walkable.Valid()) {
                    const auto& path = WayTo(static_cast<int>(e.GridPositionX), static_cast<int>(e.GridPositionY), playerX, playerY, budget);
                    if (path.size() >= 2) {
                        screenPts.clear();
                        screenPts.reserve(path.size());
                        for (const auto& p : path) {
                            const float z = SampleHeight(p.x, p.y);
                            screenPts.push_back(ProjectGrid(t, static_cast<float>(p.x), static_cast<float>(p.y), z, playerZ, k));
                        }
                        dl->AddPolyline(screenPts.data(), static_cast<int>(screenPts.size()),
                                        lineCol, ImDrawFlags_None, m_s.LineThickness);
                    }
                }
                if (showDot) {
                    float sx = 0.f, sy = 0.f;
                    if (!ctx()->Render.GridToLargeMap(e.GridPositionX, e.GridPositionY,
                                                      e.TerrainHeight - playerZ, sx, sy)) continue;
                    const ImVec2 pt(sx, sy);
                    dl->AddCircleFilled(pt, m_s.DotRadius + 2.0f, bgCol, 14);
                    dl->AddCircleFilled(pt, m_s.DotRadius, dotCol, 14);
                    if (m_s.DrawTargetLabels) {
                        const ImVec2 ts = ImGui::CalcTextSize(label);
                        const ImVec2 tp(pt.x - ts.x * 0.5f, pt.y - ts.y - m_s.DotRadius - 4.f);
                        dl->AddRectFilled(ImVec2(tp.x - 4.f, tp.y - 2.f),
                                          ImVec2(tp.x + ts.x + 4.f, tp.y + ts.y + 2.f), bgCol, 3.f);
                        dl->AddText(tp, dotCol, label);
                    }
                }
            }
        };
        drawGroup(m_rituals,     m_s.ShowRitualDot,     m_s.ShowRitualLine,     m_s.RitualColor,     "Ritual");
        drawGroup(m_abysses,     m_s.ShowAbyssDot,      m_s.ShowAbyssLine,      m_s.AbyssColor,      "Abyss");
        drawGroup(m_breaches,    m_s.ShowBreachDot,     m_s.ShowBreachLine,     m_s.BreachColor,     "Breach", true);
        drawGroup(m_expeditions, m_s.ShowExpeditionDot, m_s.ShowExpeditionLine, m_s.ExpeditionColor, "Expedition");
    }

    void DrawMonsterRadar(ImDrawList* dl, float playerZ) {
        if (!m_s.ShowRareMonsters && !m_s.ShowUniqueMonsters && !m_s.ShowMagicMonsters) return;
        const PluginSDK::Snapshot snap = ActiveSnapshot(PluginSDK::EntityType::Monster);
        if (snap.Entities.empty()) return;

        struct MobDot { float x, y, z; int rarity; };
        std::vector<MobDot> magicDots, rareDots, uniqueDots;
        for (const auto& e : snap.Entities) {
            if (!e.IsValid) continue;
            if (e.CurrentHP <= 0) continue;
            if (e.EntityState == PluginSDK::EntityState::Useless ||
                e.EntityState == PluginSDK::EntityState::MonsterFriendly ||
                e.EntityState == PluginSDK::EntityState::PinnacleBossHidden) continue;
            if (e.Rarity == 3 && m_s.ShowUniqueMonsters) {
                uniqueDots.push_back({ e.GridPositionX, e.GridPositionY, e.TerrainHeight, 3 });
            } else if (e.Rarity == 2 && m_s.ShowRareMonsters) {
                rareDots.push_back({ e.GridPositionX, e.GridPositionY, e.TerrainHeight, 2 });
            } else if (e.Rarity == 1 && m_s.ShowMagicMonsters) {
                magicDots.push_back({ e.GridPositionX, e.GridPositionY, e.TerrainHeight, 1 });
            }
        }

        const ImU32 bgCol = IM_COL32(0, 0, 0, 220);
        auto drawList = [&](const std::vector<MobDot>& list, const ImVec4& color, float radius) {
            if (list.empty()) return;
            const ImU32 col = ImGui::ColorConvertFloat4ToU32(color);
            for (const auto& m : list) {
                float sx = 0.f, sy = 0.f;
                if (!ctx()->Render.GridToLargeMap(m.x, m.y, m.z - playerZ, sx, sy)) continue;
                const ImVec2 pt(sx, sy);
                dl->AddCircleFilled(pt, radius + 1.8f, bgCol, 12);
                dl->AddCircleFilled(pt, radius, col, 12);
            }
        };
        drawList(magicDots,  m_s.MagicMonsterColor,  (std::max)(2.5f, m_s.MonsterDotRadius - 1.0f));
        drawList(rareDots,   m_s.RareMonsterColor,   m_s.MonsterDotRadius);
        drawList(uniqueDots, m_s.UniqueMonsterColor, m_s.MonsterDotRadius + 1.5f);
    }

    struct WispDot {
        float X = 0.f, Y = 0.f, Z = 0.f;
        Wisp::Info Info;
        std::chrono::steady_clock::time_point LastSeen{};
        bool WasActive = false;   // its "active" state has been 1
        bool Gone = false;        // that state ended: it went into a monster or a strongbox
    };

    // While wisps are shown the host is asked for the entities it calls Useless and leaves out by
    // default: it files a wisp there, as nothing can target it.
    void RequestWispScan(bool on) {
        if (on == m_wispScanOn) return;
        m_wispScanOn = on;
        ctx()->Overlay.SetIncludeSleepingEntities(on);
    }

    // The entities of a type without those that only the wisp scan asks for.
    PluginSDK::Snapshot ActiveSnapshot(PluginSDK::EntityType type) const {
        PluginSDK::Snapshot s = ctx()->Game.GetSnapshot(type);
        std::erase_if(s.Entities, [](const PluginSDK::Entity& e) {
            return e.IsSleeping || e.EntityState == PluginSDK::EntityState::Useless;
        });
        return s;
    }

    // The named states of an entity's state machine, e.g. a wisp's { "active", 1 }. Empty when the
    // game's layout is not the expected one (state definitions 0xC0 apart, each starting with its name).
    std::vector<std::pair<std::string, uint64_t>> ReadNamedStates(const PluginSDK::Entity& e) const {
        std::vector<std::pair<std::string, uint64_t>> states;
        if (!e.Components.HasStateMachine()) return states;
        const auto sm = ctx()->Components.ReadStateMachine(e.Components.StateMachine);
        if (!sm.Valid || !sm.StatesPtr || sm.StatesCount <= 0 || sm.StatesCount > 32) return states;
        const auto& mem = ctx()->Memory;
        uintptr_t defs = 0;
        if (!mem.Read(sm.StatesPtr + 0x10, &defs, sizeof(defs)) || !defs) return states;
        for (int i = 0; i < sm.StatesCount; ++i) {
            // The game's std::string: 16 inline characters or a pointer, then length and capacity.
            struct { char Text[16]; uint64_t Size; uint64_t Capacity; } raw{};
            const uintptr_t at = defs + static_cast<uintptr_t>(i) * 0xC0;
            if (!mem.Read(at, &raw, sizeof(raw)) || raw.Size == 0 || raw.Size > 64 || raw.Capacity < raw.Size) return {};
            std::string name(static_cast<size_t>(raw.Size), '\0');
            if (raw.Capacity < 16) {
                if (raw.Size > 15) return {};
                std::memcpy(name.data(), raw.Text, name.size());
            } else {
                uintptr_t text = 0;
                std::memcpy(&text, raw.Text, sizeof(text));
                if (!text || !mem.Read(text, name.data(), name.size())) return {};
            }
            for (char ch : name) {
                if (ch < 0x20 || ch > 0x7E) return {};
            }
            uint64_t value = 0;
            if (!ctx()->Sekhema.GetStateMachineValue(e.Components.StateMachine, i, value)) return {};
            states.emplace_back(std::move(name), value);
        }
        return states;
    }

    struct BoxDot {
        float X = 0.f, Y = 0.f, Z = 0.f;
        const char* Name = "Strongbox";
        int  Rarity = 0;
        bool Opened = false;
        Wisp::Info Spirit;   // IsWisp: the Azmeri spirit that went into it
    };

    // The ids of an entity's mods and buffs, where a spirit inside a strongbox may be named.
    std::vector<std::string> ReadModAndBuffIds(const PluginSDK::Entity& e) const {
        std::vector<std::string> ids;
        for (auto& m : ctx()->Components.EnumerateMonsterMods(e.Components.OMP)) ids.push_back(std::move(m.Id));
        if (e.Components.HasBuffs()) {
            for (auto& b : ctx()->Components.EnumerateBuffs(e.Components.Buffs)) ids.push_back(std::move(b.Name));
        }
        return ids;
    }

    // Strongboxes stand still, so four reads a second are enough. Like the wisps they are only
    // reported near the player and are remembered per area instance.
    void UpdateStrongboxes() {
        const auto now = std::chrono::steady_clock::now();
        if (now - m_lastBoxScan < std::chrono::milliseconds(250)) return;
        m_lastBoxScan = now;
        const PluginSDK::Snapshot s = ctx()->Game.GetSnapshot(PluginSDK::EntityType::Chest);
        auto& boxes = m_boxAreas[s.CurrentAreaHash.empty() ? m_areaId : s.CurrentAreaHash];
        for (const auto& e : s.Entities) {
            if (!e.IsValid || e.IsSleeping || !Strongbox::IsStrongbox(e.Path)) continue;
            BoxDot& box = boxes[e.Id];
            box.X = e.GridPositionX;
            box.Y = e.GridPositionY;
            box.Z = e.TerrainHeight;
            box.Name = Strongbox::NameOf(e.Path);
            box.Rarity = e.Rarity;
            box.Opened = e.IsChestOpened || e.EntityState == PluginSDK::EntityState::Useless;
            if (box.Opened || box.Spirit.IsWisp) continue;
            for (const auto& id : ReadModAndBuffIds(e)) {
                Wisp::Info spirit = Strongbox::SpiritFromId(id);
                if (!spirit.IsWisp) continue;
                box.Spirit = std::move(spirit);
                break;
            }
        }
        if (m_boxAreas.size() > 16) {
            std::erase_if(m_boxAreas, [&](const auto& area) { return area.first != m_wispAreaKey; });
        }
    }

    // A wisp that ended right beside a closed strongbox went into it.
    void AssignSpiritToStrongbox(const WispDot& w) {
        const auto area = m_boxAreas.find(m_wispAreaKey);
        if (area == m_boxAreas.end()) return;
        BoxDot* nearest = nullptr;
        float best = 30.f;
        for (auto& [id, box] : area->second) {
            const float d = std::hypot(box.X - w.X, box.Y - w.Y);
            if (box.Opened || d >= best) continue;
            best = d;
            nearest = &box;
        }
        if (nearest) nearest->Spirit = w.Info;
    }

    static ImVec4 RarityColor(int rarity) {
        switch (rarity) {
            case 1:  return ImVec4(0.53f, 0.60f, 1.00f, 1.f);
            case 2:  return ImVec4(1.00f, 0.92f, 0.35f, 1.f);
            case 3:  return ImVec4(1.00f, 0.55f, 0.20f, 1.f);
            default: return ImVec4(0.88f, 0.88f, 0.88f, 1.f);
        }
    }

    // A small chest in the box's rarity color, under the picture of the spirit inside it.
    void DrawStrongboxIcon(ImDrawList* dl, const ImVec2& pt, float r, const BoxDot& box) const {
        const ImU32 col = ImGui::ColorConvertFloat4ToU32(RarityColor(box.Rarity));
        const ImVec2 a(pt.x - r * 1.3f, pt.y - r * 0.9f), b(pt.x + r * 1.3f, pt.y + r * 0.9f);
        dl->AddRectFilled(ImVec2(a.x - 2.f, a.y - 2.f), ImVec2(b.x + 2.f, b.y + 2.f), IM_COL32(0, 0, 0, 220), 2.f);
        dl->AddRectFilled(a, b, IM_COL32(88, 54, 28, 255), 1.5f);
        dl->AddRect(a, b, col, 1.5f, ImDrawFlags_None, 1.6f);
        dl->AddLine(ImVec2(a.x, pt.y - r * 0.2f), ImVec2(b.x, pt.y - r * 0.2f), col, 1.4f);
        dl->AddCircleFilled(ImVec2(pt.x, pt.y), (std::max)(1.2f, r * 0.24f), col, 8);
        if (box.Spirit.IsWisp) {
            WispDot w;
            w.Info = box.Spirit;
            w.LastSeen = std::chrono::steady_clock::now();
            DrawWispIcon(dl, ImVec2(pt.x, pt.y - r * 2.7f), r, w);
        }
    }

    const std::unordered_map<uint32_t, BoxDot>* CurrentStrongboxes() const {
        if (!m_s.ShowStrongboxes) return nullptr;
        const auto area = m_boxAreas.find(m_wispAreaKey);
        return area == m_boxAreas.end() ? nullptr : &area->second;
    }

    void DrawStrongboxesOnMap(ImDrawList* dl, float playerZ) const {
        const auto* boxes = CurrentStrongboxes();
        if (!boxes) return;
        for (const auto& [id, box] : *boxes) {
            float sx = 0.f, sy = 0.f;
            if (box.Opened || !ctx()->Render.GridToLargeMap(box.X, box.Y, box.Z - playerZ, sx, sy)) continue;
            const float r = m_s.WispIconSize;
            DrawStrongboxIcon(dl, ImVec2(sx, sy), r, box);
            if (!m_s.ShowStrongboxNames) continue;
            const std::string spirit = box.Spirit.IsWisp ? box.Spirit.Name : std::string();
            float y = sy + r * 0.9f + 5.f;
            auto line = [&](const char* text, ImU32 col) {
                const ImVec2 ts = ImGui::CalcTextSize(text);
                const ImVec2 tp(sx - ts.x * 0.5f, y);
                dl->AddRectFilled(ImVec2(tp.x - 4.f, tp.y - 1.f), ImVec2(tp.x + ts.x + 4.f, tp.y + ts.y + 1.f),
                                  IM_COL32(0, 0, 0, 220), 3.f);
                dl->AddText(tp, col, text);
                y += ts.y + 2.f;
            };
            line(box.Name, ImGui::ColorConvertFloat4ToU32(RarityColor(box.Rarity)));
            if (!spirit.empty()) line(spirit.c_str(), ImGui::ColorConvertFloat4ToU32(WispColor(box.Spirit.Kind)));
        }
    }

    void DrawStrongboxesOnMinimap() const {
        const auto* boxes = CurrentStrongboxes();
        if (!boxes) return;
        const PluginSDK::MapTransform t = ctx()->Render.GetMiniMapTransform();
        if (!t.IsVisible || m_miniMapHalf.x <= 0.f || m_miniMapHalf.y <= 0.f) return;
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        if (!dl) return;
        for (const auto& [id, box] : *boxes) {
            float sx = 0.f, sy = 0.f;
            if (box.Opened || !ctx()->Render.GridToMiniMap(box.X, box.Y, box.Z - m_wispPlayerZ, sx, sy)) continue;
            if (std::abs(sx - t.CenterX) > m_miniMapHalf.x || std::abs(sy - t.CenterY) > m_miniMapHalf.y) continue;
            DrawStrongboxIcon(dl, ImVec2(sx, sy), (std::max)(3.0f, m_s.WispIconSize * 0.6f), box);
        }
    }

    // The title line of a HUD window, as last drawn. While playing the windows let every click through
    // to the game; only the title takes the mouse, so that the window can be dragged by it.
    struct HudTitle {
        ImVec2 Min{};
        ImVec2 Max{};
        std::vector<std::pair<ImVec2, ImVec2>> Parts;   // other places in the window that take the mouse
        bool   Held = false;
        bool   Over = false;
    };

    static bool MouseIn(const ImVec2& min, const ImVec2& max) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        return mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y;
    }

    // Whether the mouse is on the title or drags it; asks for the mouse if so.
    bool GrabTitle(HudTitle& title) {
        const ImGuiIO& io = ImGui::GetIO();
        const bool inside = MouseIn(title.Min, title.Max) ||
                            std::any_of(title.Parts.begin(), title.Parts.end(), [](const auto& p) { return MouseIn(p.first, p.second); });
        // A button that went down in the game stays the game's, as when the player walks with it held.
        const bool pressed = ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000) != 0;
        const bool over = inside && (title.Over || !pressed);
        title.Over = over;
        const bool dropped = title.Held && !io.MouseDown[0];
        if (!io.MouseDown[0]) title.Held = false;
        else if (over && ImGui::IsMouseClicked(0)) title.Held = true;   // the mouse may outrun the window
        if (dropped) m_s.Save(DirectoryPath());
        const bool grabbed = over || title.Held;
        if (grabbed || !m_s.LockLevelingHud) ctx()->Overlay.SetWantsOverlayInput(true);
        m_takesMouse |= grabbed;
        return grabbed;
    }

    // Windows brings a window to the front when it is clicked. For the overlay that means the game
    // loses the keyboard, and the overlay may hide. While the mouse is on one of our windows the
    // overlay takes the click without that. Not with PoeFixer's menu open, where one may type.
    void KeepGameInFront(bool on) {
        on = on && !ctx()->Game.IsMenuVisible();
        if (!on && !m_overlayWindow) return;
        if (on && !IsWindow(m_overlayWindow)) m_overlayWindow = OverlayWindow();
        if (!m_overlayWindow) return;
        // PoeFixer changes the styles of this window as well, so look each time.
        const LONG_PTR style = GetWindowLongPtrW(m_overlayWindow, GWL_EXSTYLE);
        const LONG_PTR wanted = on ? style | WS_EX_NOACTIVATE : style & ~static_cast<LONG_PTR>(WS_EX_NOACTIVATE);
        if (IsWindow(m_overlayWindow) && style != wanted) SetWindowLongPtrW(m_overlayWindow, GWL_EXSTYLE, wanted);
        if (!on) m_overlayWindow = nullptr;
    }

    // PoeFixer's overlay: the see-through window of this thread that covers the middle of the game.
    // None if it already never comes to the front, as then there is nothing to change or put back.
    HWND OverlayWindow() const {
        struct Search { POINT Middle{}; HWND Found = nullptr; } search;
        RECT game{};
        if (!GetWindowRect(ctx()->Game.GetGameWindow(), &game)) return nullptr;
        search.Middle = { (game.left + game.right) / 2, (game.top + game.bottom) / 2 };
        EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM data) -> BOOL {
            auto& found = *reinterpret_cast<Search*>(data);
            const LONG_PTR style = GetWindowLongPtrW(window, GWL_EXSTYLE);
            RECT area{};
            if (!IsWindowVisible(window) || !(style & WS_EX_LAYERED) || !GetWindowRect(window, &area) ||
                !PtInRect(&area, found.Middle)) return TRUE;
            if (!(style & WS_EX_NOACTIVATE)) found.Found = window;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&search));
        return search.Found;
    }

    // Called right after the last item of the title line.
    static void EndTitle(HudTitle& title, bool lit) {
        const ImVec2 corner = ImGui::GetWindowPos();
        title.Parts.clear();
        title.Min = corner;
        title.Max = ImVec2(corner.x + ImGui::GetWindowWidth(), ImGui::GetItemRectMax().y + 3.f);
        if (lit) ImGui::GetWindowDrawList()->AddRectFilled(title.Min, title.Max, IM_COL32(255, 255, 255, 28), 3.f);
    }

    // The closed strongboxes found so far: an arrow pointing the way it is on the map, the distance
    // in grid cells, the box and the spirit inside it. Boxes with a spirit come first.
    void DrawStrongboxHud() {
        if (!m_s.ShowStrongboxes || !m_s.ShowStrongboxHud) return;
        const bool interactive = !m_s.LockLevelingHud || ctx()->Game.IsMenuVisible();
        struct Row { float Dist; const BoxDot* Box; };
        std::vector<Row> rows;
        if (const auto* boxes = CurrentStrongboxes()) {
            for (const auto& [id, box] : *boxes) {
                if (box.Opened) continue;
                rows.push_back({ std::hypot(box.X - m_wispPlayerGrid.x, box.Y - m_wispPlayerGrid.y), &box });
            }
        }
        if (rows.empty() && !interactive) return;
        std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
            if (a.Box->Spirit.IsWisp != b.Box->Spirit.IsWisp) return a.Box->Spirit.IsWisp;
            return a.Dist < b.Dist;
        });
        const bool onTitle = GrabTitle(m_strongboxTitle);

        ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                 ImGuiWindowFlags_NoSavedSettings;
        if (!interactive && !onTitle) flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove;
        ImGui::SetNextWindowPos(ImVec2(m_s.StrongboxHudPosX, m_s.StrongboxHudPosY), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(m_s.StrongboxHudAlpha);
        if (ImGui::Begin("##AntiGatekeepStrongboxHud", nullptr, flags)) {
            if (interactive || onTitle) {
                const ImVec2 pos = ImGui::GetWindowPos();
                m_s.StrongboxHudPosX = pos.x;
                m_s.StrongboxHudPosY = pos.y;
            }
            ImGui::SetWindowFontScale(m_s.StrongboxHudScale);
            ImGui::TextColored(ImVec4(1.00f, 0.84f, 0.45f, 1.f), "Strongboxes (%d)", static_cast<int>(rows.size()));
            EndTitle(m_strongboxTitle, onTitle);
            for (const Row& row : rows) {
                const float h = ImGui::GetTextLineHeight();
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const float dx = row.Box->X - m_wispPlayerGrid.x;
                const float dy = row.Box->Y - m_wispPlayerGrid.y;
                ImVec2 dir(dx - dy, -(dx + dy) * 0.8f);   // as the map is drawn
                const float len = std::hypot(dir.x, dir.y);
                const ImVec2 c(at.x + h * 0.5f, at.y + h * 0.5f);
                if (len > 0.01f) {
                    dir = ImVec2(dir.x / len, dir.y / len);
                    const float r = h * 0.45f;
                    ImGui::GetWindowDrawList()->AddTriangleFilled(
                        ImVec2(c.x + dir.x * r, c.y + dir.y * r),
                        ImVec2(c.x - dir.x * r - dir.y * r * 0.7f, c.y - dir.y * r + dir.x * r * 0.7f),
                        ImVec2(c.x - dir.x * r + dir.y * r * 0.7f, c.y - dir.y * r - dir.x * r * 0.7f),
                        IM_COL32(255, 255, 255, 230));
                }
                ImGui::Dummy(ImVec2(h, h));
                ImGui::SameLine();
                ImGui::Text("%4.0f", row.Dist);
                ImGui::SameLine();
                ImGui::TextColored(RarityColor(row.Box->Rarity), "%s", row.Box->Name);
                if (row.Box->Spirit.IsWisp) {
                    ImGui::SameLine();
                    ImGui::TextColored(WispColor(row.Box->Spirit.Kind), "+ %s", row.Box->Spirit.Name.c_str());
                }
            }
        }
        ImGui::End();
    }

    // Mana is read every frame, since it can dip below the line for a moment only; the buff, which
    // says whether the support is in use, ten times a second.
    void UpdateManaWindow() {
        if (!m_s.ShowManaWindow) return;
        const auto now = std::chrono::steady_clock::now();
        const float seconds = std::chrono::duration<float>(now - m_manaWindowTime).count();
        m_manaWindowTime = now;
        const PluginSDK::Entity player = ctx()->Entities.GetPlayer();
        const PluginSDK::Life life = player.Components.Life ? ctx()->Components.ReadLife(player.Components.Life) : PluginSDK::Life{};
        const bool known = life.Valid && life.Mana.Valid;
        m_manaWindow.Update(known ? life.Mana.Current : 0, known ? life.Mana.Total : 0, seconds, m_s.ManaWindowSeconds);
        if (now - m_manaBuffTime < std::chrono::milliseconds(100)) return;
        m_manaBuffTime = now;
        m_manaBuffOn = false;
        if (!player.Components.HasBuffs()) return;
        for (const auto& buff : ctx()->Components.EnumerateBuffs(player.Components.Buffs)) {
            if (buff.Name.rfind(ManaWindow::kBuffName, 0) == 0) { m_manaBuffOn = true; break; }
        }
    }

    // The seconds left, only while there are any. With the menu open an example can be dragged.
    void DrawManaWindow() {
        if (!m_s.ShowManaWindow) return;
        const bool placing = ctx()->Game.IsMenuVisible();
        const float left = m_manaBuffOn ? m_manaWindow.Left() : 0.f;
        if (left <= 0.f && !placing) return;
        const float shown = left > 0.f ? left : m_s.ManaWindowSeconds;
        ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing;
        if (!placing) flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove;
        ImGui::SetNextWindowPos(ImVec2(m_s.ManaWindowPosX, m_s.ManaWindowPosY), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.55f);
        if (ImGui::Begin("##AntiGatekeepManaWindow", nullptr, flags)) {
            if (placing) {
                const ImVec2 pos = ImGui::GetWindowPos();
                m_s.ManaWindowPosX = pos.x;
                m_s.ManaWindowPosY = pos.y;
            }
            ImGui::SetWindowFontScale(m_s.ManaWindowScale);
            const ImVec4 color = shown > 1.f ? ImVec4(0.45f, 0.75f, 1.f, 1.f) : ImVec4(1.f, 0.45f, 0.35f, 1.f);
            ImGui::TextColored(color, "%.1f", shown);
            const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
            const float part = (std::min)(1.f, shown / m_s.ManaWindowSeconds);
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(min.x, max.y), ImVec2(min.x + (max.x - min.x) * part, max.y + 3.f),
                                                      ImGui::ColorConvertFloat4ToU32(color));
        }
        ImGui::End();
    }

    // While the Temple Console is open: where each room card goes, on the game's grid and as a list.
    std::filesystem::path TempleSeenPath() const { return DirectoryPath() / "config" / "temple_seen.txt"; }

    // Plans for the temple last seen, again when that or a setting it depends on has changed.
    // What the user wants to build: one of the guide's snakes, or the layout from their own link.
    Temple::Layout TempleLayout() const {
        const auto goal = static_cast<Temple::Goal>(m_s.TempleGoal);
        Temple::Board own;
        if (goal != Temple::Goal::Own) return Temple::GuideLayout(goal);
        return Temple::ReadLink(m_s.TempleLink, own) ? Temple::LayoutOf(own) : Temple::GuideLayout(Temple::Goal::Lock);
    }

    // A plan with the temple it is for.
    struct TemplePlanned {
        Temple::Board   Tiles;
        Temple::Planner Maker;
        Temple::Plan    Steps;
        TemplePlanned(const Temple::Board& tiles, Temple::Layout layout) : Tiles(tiles), Maker(tiles, std::move(layout)) {}
    };

    // A plan can take longer than a frame may, so it is worked out beside the drawing. Until it is ready
    // the one before stays. Only values go in and out: nothing there reads the game.
    void PlanTemple() {
        if (!m_templeSeen) return;
        if (m_templeGoal != m_s.TempleGoal || m_templeLink != m_s.TempleLink || m_templeMedallions != m_s.TempleUseMedallions) {
            m_templeGoal = m_s.TempleGoal;
            m_templeLink = m_s.TempleLink;
            m_templeMedallions = m_s.TempleUseMedallions;
            m_templeStale = true;
        }
        if (m_templeJob.valid() && m_templeJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready) m_templePlanned = m_templeJob.get();
        if (!m_templeStale || m_templeJob.valid()) return;
        m_templeStale = false;
        m_templeJob = std::async(std::launch::async, [tiles = m_templeBoard, layout = TempleLayout(), calm = m_s.TempleCalm, locked = m_templeLocked,
                                                      cards = m_templeCards, held = m_templeMedallions ? m_templeHeld : Temple::Medallions{}] {
            auto made = std::make_shared<TemplePlanned>(tiles, layout);
            made->Maker.SetCalm(calm);
            made->Maker.SetLocked(locked);
            made->Steps = made->Maker.Run(cards, held);
            return made;
        });
    }

    void LoadTemplePictures() {
        if (m_templePictures.Image || m_templePicturesTried) return;
        m_templePicturesTried = true;
        m_templePictures.Image = static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(
            IconTexture::Load(ctx()->D3DDevice, DirectoryPath() / "resources" / "temple_rooms.png")));
    }

    void DrawTemplePlan() {
        if (!m_s.ShowTemplePlanner) return;
        TempleAtlas::Points points{ m_s.TemplePoints, m_s.TemplePointsTotal, m_s.TempleCalm };
        const TempleAtlas::Points before = points;
        bool pointsRead = false;
        Timed("temple: atlas tree", [&] { pointsRead = m_templeAtlas.Update(*ctx(), points); });
        if (pointsRead && points != before) {
            m_s.TemplePoints = points.Spent;
            m_s.TemplePointsTotal = points.Total;
            m_s.TempleCalm = points.Calm;
            m_s.Save(DirectoryPath());
            m_templeStale = true;        // plans with what the passives take off
        }
        Timed("temple: console", [&] { m_temple.Update(*ctx()); });
        const TempleReader::State& temple = m_temple.Now();
        if (!temple.Open) return;
        if (temple.Readable && (!m_templeSeen || m_templeBoard != temple.Tiles || m_templeCards != temple.Cards || m_templeHeld != temple.Held)) {
            m_templeLocked = m_templeSeen && m_templePlanned ? Temple::LockedNow(m_templeLocked, m_templePlanned->Steps, m_templeBoard, temple.Tiles, m_templeHeld.Protect, temple.Held.Protect)
                                          : std::vector<int>{};
            m_templeSeen = true;
            m_templeSeenTried = true;
            m_templeBoard = temple.Tiles;
            m_templeCards = temple.Cards;
            m_templeHeld = temple.Held;
            m_templeStale = true;
            std::ofstream(TempleSeenPath(), std::ios::trunc) << Temple::WriteSeen(m_templeBoard, m_templeCards, m_templeHeld);
        }
        Timed("temple: plan", [&] { PlanTemple(); });
        if (!m_templePlanned) return;
        LoadTemplePictures();
        const float now = static_cast<float>(ImGui::GetTime());
        if (temple.Readable && temple.Grid.Valid) {
            // The same step lights up when the mouse is on the card in the game's list.
            const int card = m_templeFocus.empty() ? m_temple.CardAt(ImGui::GetIO().MousePos) : -1;
            for (const auto& move : m_templePlanned->Steps.Moves) if (card >= 0 && move.Card == card && move.Where >= 0) m_templeFocus = { move.Where };
            if (ImDrawList* dl = ImGui::GetBackgroundDrawList()) {
                TempleView::DrawOnGame(dl, temple.Grid, m_templePlanned->Steps, m_templePictures, m_templeFocus, now, m_s.ShowTempleLoose);
            }
        }
        if (!m_s.ShowTempleSteps) { m_templeFocus.clear(); return; }

        const bool interactive = !m_s.LockLevelingHud || ctx()->Game.IsMenuVisible();
        const bool onTitle = GrabTitle(m_templeTitle);
        ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings;
        if (!interactive && !onTitle) flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove;
        ImGui::SetNextWindowPos(ImVec2(m_s.TempleHudPosX, m_s.TempleHudPosY), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.88f);
        if (ImGui::Begin("##AntiGatekeepTemple", nullptr, flags)) {
            if (interactive || onTitle) {
                const ImVec2 pos = ImGui::GetWindowPos();
                m_s.TempleHudPosX = pos.x;
                m_s.TempleHudPosY = pos.y;
            }
            ImGui::SetWindowFontScale(m_s.TempleHudScale);
            ImGui::TextColored(ImVec4(1.00f, 0.84f, 0.45f, 1.f), "Atziri's Temple");
            EndTitle(m_templeTitle, onTitle);
            if (temple.Readable) m_templeFocus = TempleView::DrawWindow(m_templePlanned->Tiles, m_templePlanned->Maker, m_templePlanned->Steps, m_templePictures, m_templeFocus, now, m_s.ShowTempleMap, m_s.ShowTempleLoose, points);
            else ImGui::TextUnformatted("The game changed: I can't read the rooms any more.");
            // Kept on the screen when it is wider than the room it was put in.
            const ImVec2 pos = ImGui::GetWindowPos(), size = ImGui::GetWindowSize(), screen = ImGui::GetIO().DisplaySize;
            const ImVec2 inside((std::max)(0.f, (std::min)(pos.x, screen.x - size.x)), (std::max)(0.f, (std::min)(pos.y, screen.y - size.y)));
            if (!m_templeTitle.Held && !ImGui::IsMouseDown(0) && (inside.x != pos.x || inside.y != pos.y)) ImGui::SetWindowPos(inside);
        }
        ImGui::End();
    }

    // ---- Atlas bookmarks: maps wanted by name, kept until they are completed ----

    std::filesystem::path AtlasBookPath() const {
        if (!m_charKey.empty()) return DirectoryPath() / "config" / "chars" / m_charKey / "atlas_bookmarks.txt";
        return DirectoryPath() / "config" / "atlas_bookmarks.txt";
    }

    void SaveAtlasBook() const {
        std::error_code ec;
        std::filesystem::create_directories(AtlasBookPath().parent_path(), ec);
        std::ofstream out(AtlasBookPath(), std::ios::trunc);
        m_atlasBook.Write(out);
    }

    // What was read and done, in config/atlas_log.txt: the way to find out why a map is missing or not reached.
    // Runs a part of the frame. One that took long is written to config/slow_log.txt, at most every ten
    // seconds with the worst since: PoeFixer switches off a plugin that keeps slowing it down.
    template <class Work>
    void Timed(const char* part, Work&& work) {
        const auto start = std::chrono::steady_clock::now();
        work();
        const auto now = std::chrono::steady_clock::now();
        const float ms = std::chrono::duration<float, std::milli>(now - start).count();
        if (ms < 20.f) return;
        SlowPart& slow = m_slow[part];
        ++slow.Times;
        slow.Worst = (std::max)(slow.Worst, ms);
        if (now - slow.Logged < std::chrono::seconds(10)) return;
        std::ofstream out(DirectoryPath() / "config" / "slow_log.txt", m_slowLines == 0 ? std::ios::trunc : std::ios::app);
        if (++m_slowLines > 2000) m_slowLines = 0;
        const std::time_t t = std::time(nullptr);
        char line[160]{}, clock[16]{};
        if (const std::tm* tm = std::localtime(&t)) std::strftime(clock, sizeof(clock), "%H:%M:%S", tm);
        std::snprintf(line, sizeof(line), "%s  %s: %d x slow, worst %.0f ms, ", clock, part, slow.Times, slow.Worst);
        out << line << m_areaId << "\n";
        slow = { 0, 0.f, now };
    }

    void LogAtlas(const std::string& text) {
        std::ofstream out(DirectoryPath() / "config" / "atlas_log.txt", m_atlasLogLines == 0 ? std::ios::trunc : std::ios::app);
        if (++m_atlasLogLines > 3000) m_atlasLogLines = 0;
        const std::time_t t = std::time(nullptr);
        char clock[16]{};
        if (const std::tm* tm = std::localtime(&t)) std::strftime(clock, sizeof(clock), "%H:%M:%S", tm);
        out << clock << "  " << text << "\n";
    }

    struct AtlasSpot {
        Atlas::Point At;
        float        Radius = 0.f;
        bool         Listed = false;    // the game has it on the atlas now; otherwise the place is worked out
        bool         Ahead = false;     // At means something: it is not behind the viewer
        float        Away = -1.f;       // from the middle of the screen, in the atlas's own steps
        Atlas::Point Way;               // which way it is on the screen, one long
    };

    Atlas::Wishes AtlasWishes() const { return { Atlas::SplitNames(m_s.AtlasWatch), Atlas::SplitNames(m_s.AtlasContents) }; }

    // What the maps hold, some of them each frame, since it takes several reads a map.
    void ReadAtlasContents(const std::vector<Atlas::Grid>& grids, const std::vector<uintptr_t>& elements) {
        const auto read = [&](uint64_t from, void* to, size_t size) { return ctx()->Memory.Read(static_cast<uintptr_t>(from), to, size); };
        for (int budget = 40; budget > 0 && !grids.empty(); --budget) {
            if (m_atlasNextContent >= grids.size()) {
                m_atlasNextContent = 0;
                ++m_atlasContentRounds;
                return;
            }
            const size_t i = m_atlasNextContent++;
            Atlas::Content content = m_atlasContentReader.Read(elements[i], grids[i].first, grids[i].second, read);
            if (!content.Right) continue;
            Atlas::Content& kept = m_atlasContents[grids[i]];
            if (!content.Drawn) {                             // without its icons it may hold more than can be told now
                for (auto& name : kept.Names) {
                    if (std::find(content.Names.begin(), content.Names.end(), name) == content.Names.end()) content.Names.push_back(std::move(name));
                }
            }
            kept = std::move(content);
        }
    }

    // Reads all maps twice a second, their places each frame. False while the atlas is closed.
    bool UpdateAtlas() {
        const uintptr_t panel = ctx()->Atlas.GetPanel();
        if (!panel || !ctx()->Ui.IsVisible(panel)) {
            m_atlasOpen = false;
            return false;
        }
        const auto now = std::chrono::steady_clock::now();
        const bool opened = !m_atlasOpen;
        m_atlasOpen = true;
        if (m_atlasChar != m_charKey || !m_atlasLoaded) {
            m_atlasChar = m_charKey;
            m_atlasLoaded = true;
            m_atlasNames.clear();
            m_atlasContents.clear();
            std::ifstream in(AtlasBookPath());
            m_atlasBook.Read(in);
        }
        if (opened) {
            m_atlasTries.clear();
            m_atlasNextContent = 0;
            m_atlasContentRounds = 0;
            m_atlasLogAt = now + std::chrono::seconds(3);     // once the names are read
        }
        if (opened || now >= m_atlasNextRead) {
            m_atlasNextRead = now + std::chrono::milliseconds(500);
            const Atlas::Wishes wishes = AtlasWishes();
            bool changed = m_atlasBook.KeepWanted(wishes);
            m_atlasReady.clear();
            int budget = 200;                                 // names are slow to read
            for (const auto& node : ctx()->Atlas.Nodes()) {
                const Atlas::Grid at{ node.gridX, node.gridY };
                const bool completed = (node.flags & 2) != 0 || (node.mapState & 2) != 0;
                if ((node.flags & 1) != 0) m_atlasReady.insert(at);
                auto name = m_atlasNames.find(at);
                if (name == m_atlasNames.end() && node.uiAddress && budget > 0 && m_atlasTries[at] < 4) {
                    --budget;
                    ++m_atlasTries[at];
                    std::string read = ctx()->Atlas.GetNodeName(node.uiAddress);
                    if (!read.empty()) name = m_atlasNames.emplace(at, std::move(read)).first;
                }
                const auto content = m_atlasContents.find(at);
                const bool read = content != m_atlasContents.end();
                changed |= m_atlasBook.See(at, name == m_atlasNames.end() ? std::string() : name->second, completed,
                                           read ? content->second.Names : std::vector<std::string>(), read && content->second.Drawn, wishes);
            }
            if (changed) SaveAtlasBook();
        }

        // The elements of the maps move in memory all the time, so they are asked for anew each frame.
        std::vector<Atlas::Grid> grids;
        std::vector<uintptr_t> elements;
        for (const auto& node : ctx()->Atlas.Nodes(PSDK_ATLAS_NODE_BASIC)) {
            if (!node.uiAddress) continue;
            grids.push_back({ node.gridX, node.gridY });
            elements.push_back(node.uiAddress);
        }
        ReadAtlasContents(grids, elements);
        const auto rects = ctx()->Ui.ComputeScreenRects(elements);
        std::vector<Atlas::View::Seen> seen;
        std::map<Atlas::Grid, std::pair<Atlas::Point, float>> placed;     // the bookmarked maps the game has a place for
        m_atlasDots.clear();
        for (size_t i = 0; i < rects.size(); ++i) {
            const auto& r = rects[i];
            if (!r.ok || r.w <= 0.f || r.h <= 0.f) continue;
            const Atlas::Point at{ r.x + r.w * 0.5f, r.y + r.h * 0.5f };
            seen.push_back({ grids[i], at });
            m_atlasDots.push_back(at);
            if (m_atlasBook.Maps().count(grids[i])) placed[grids[i]] = { at, (std::max)(r.w, r.h) * 0.5f };
        }
        const Atlas::Point screen{ ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y }, mid{ screen.X * 0.5f, screen.Y * 0.5f };
        if (opened) m_atlasView.reset();
        // Learnt anew now and then, while enough maps are in view: the first look may have been during a zoom.
        const auto inView = std::count_if(seen.begin(), seen.end(), [&](const auto& m) { return Atlas::Box{ {}, screen }.Has(m.Screen); });
        if (!m_atlasTrip && inView >= 12 && now >= m_atlasNextView) {
            m_atlasNextView = now + std::chrono::seconds(2);
            if (auto fresh = Atlas::View::Learn(seen, screen, std::nullopt)) m_atlasView = fresh;
        }
        m_atlasView = Atlas::View::Learn(seen, screen, m_atlasView);
        std::map<Atlas::Grid, AtlasSpot> spots;
        for (const auto& [at, map] : m_atlasBook.Maps()) {
            if (!m_atlasView) break;
            const Atlas::Point board{ static_cast<float>(at.first), static_cast<float>(at.second) }, here = m_atlasView->ToBoard(mid);
            AtlasSpot& spot = spots[at];
            spot.Away = Atlas::Apart(here, board);
            const auto place = m_atlasView->ToScreen(board);
            const auto own = placed.find(at);
            spot.Listed = own != placed.end();
            if (place) {
                spot.Ahead = true;
                spot.At = *place;
                // The game's own place is exact, but only means something near where the map must be.
                if (spot.Listed && Atlas::Apart(own->second.first, *place) < 150.f + 0.3f * Atlas::Apart(*place, mid)) {
                    spot.At = own->second.first;
                    spot.Radius = own->second.second;
                } else {
                    spot.Listed = false;
                }
            }
            // A small step that way on the board is always in view.
            const float part = 2.f / (std::max)(2.f, spot.Away);
            if (const auto next = m_atlasView->ToScreen({ here.X + (board.X - here.X) * part, here.Y + (board.Y - here.Y) * part })) {
                const float far_ = (std::max)(0.01f, Atlas::Apart(*next, mid));
                spot.Way = { (next->X - mid.X) / far_, (next->Y - mid.Y) / far_ };
            }
        }
        m_atlasSpots = std::move(spots);

        if (m_atlasLogAt && now >= *m_atlasLogAt) {
            m_atlasLogAt.reset();
            const auto nodes = ctx()->Atlas.Nodes();
            const auto size = ImGui::GetIO().DisplaySize;
            char text[256];
            std::snprintf(text, sizeof(text), "atlas open: %d maps listed, %d with a place, %d names, screen %.0fx%.0f, places off by %.1f px",
                          static_cast<int>(nodes.size()), static_cast<int>(seen.size()), static_cast<int>(m_atlasNames.size()),
                          size.x, size.y, m_atlasView ? m_atlasView->Error() : -1.f);
            LogAtlas(text);
            std::map<std::string, int> held;
            int withIcons = 0;
            for (const auto& [at, content] : m_atlasContents) {
                withIcons += content.Drawn ? 1 : 0;
                for (const auto& name : content.Names) ++held[name];
                for (const uint32_t id : content.Unnamed) ++held["#" + std::to_string(id)];
            }
            std::string contents = "contents: " + std::to_string(m_atlasContents.size()) + " maps read, " + std::to_string(withIcons) + " with icons, "
                                 + std::to_string(m_atlasContentRounds) + " rounds";
            for (const auto& [name, times] : held) contents += "; " + name + " x" + std::to_string(times);
            LogAtlas(contents);
            if (m_atlasContents.empty() && !elements.empty()) {        // the game's layout has changed: where is the map's place now?
                std::string places = "no contents: place of (" + std::to_string(grids[0].first) + "," + std::to_string(grids[0].second) + ") found at";
                int32_t numbers[0x100]{};
                if (ctx()->Memory.Read(elements[0], numbers, sizeof(numbers))) {
                    for (int i = 0; i + 1 < 0x100; ++i) {
                        if (numbers[i] == grids[0].first && numbers[i + 1] == grids[0].second) places += " " + std::to_string(i * 4);
                    }
                }
                LogAtlas(places);
            }
            const Atlas::Wishes wishes = AtlasWishes();
            int samples = 0;
            for (const auto& node : nodes) {
                const Atlas::Grid at{ node.gridX, node.gridY };
                const bool kept = m_atlasBook.Maps().count(at) > 0;
                const auto name = m_atlasNames.find(at);
                if (!kept && !(name != m_atlasNames.end() && Atlas::Wanted(name->second, wishes.Maps)) && samples++ >= 15) continue;
                float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
                const bool ok = ctx()->Ui.ComputeScreenRect(node.uiAddress, x, y, w, h);
                std::snprintf(text, sizeof(text), "  %s (%d,%d) '%s' flags=%u state=%d biome=%d visible=%d rect=%s%.0f,%.0f %.0fx%.0f", kept ? "kept" : "map",
                              at.first, at.second, name == m_atlasNames.end() ? "" : name->second.c_str(), node.flags, node.mapState, node.biome,
                              ctx()->Ui.IsVisible(node.uiAddress) ? 1 : 0, ok ? "" : "none ", x, y, w, h);
                LogAtlas(text);
            }
            for (const auto& [at, map] : m_atlasBook.Maps()) {
                const auto spot = m_atlasSpots.find(at);
                if (spot != m_atlasSpots.end() && spot->second.Listed) continue;
                LogAtlas("  kept, not listed now (" + std::to_string(at.first) + "," + std::to_string(at.second) + ") '" + map.Text() + "'");
            }
        }
        return true;
    }

    // Whether the mouse can be put on this place: on the screen, under none of the game's buttons nor our list.
    bool AtlasInReach(const Atlas::Point& p) const {
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        return Atlas::FreePart({ size.x, size.y }).Has(p) && !m_atlasBox.Has(p);
    }

    void StopAtlasTrip(const std::string& why, const std::string& shown = {}) {
        m_atlasTrip.reset();
        m_atlasNote = shown;
        m_atlasNoteUntil = std::chrono::steady_clock::now() + std::chrono::seconds(6);
        LogAtlas("trip over: " + why);
    }

    bool ToDesktop(const Atlas::Point& p, POINT& out) const {
        out = { static_cast<LONG>(std::lround(p.X)), static_cast<LONG>(std::lround(p.Y)) };
        return ClientToScreen(ctx()->Game.GetGameWindow(), &out) != 0;
    }

    // Brings the mouse to the map clicked in the list, pulling the atlas along as often as needed.
    // Moving the mouse by hand, the right button or Esc ends it.
    void ContinueAtlasTrip() {
        if (!m_atlasTrip || m_atlasMouse.Busy()) return;
        AtlasTrip& trip = *m_atlasTrip;
        const auto now = std::chrono::steady_clock::now();
        if ((GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_ESCAPE)) & 0x8000) return StopAtlasTrip("stopped by a key");
        if (ctx()->Game.IsHostAutomationActive()) return StopAtlasTrip("PoeFixer uses the mouse", "PoeFixer is using the mouse right now.");
        if (now - trip.Began > std::chrono::seconds(45)) return StopAtlasTrip("too long", "I could not get there.");
        if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) return;           // the click itself
        const HWND game = ctx()->Game.GetGameWindow();
        if (GetForegroundWindow() != game) {
            if (now - trip.Began > std::chrono::seconds(2) && trip.Pulls == 0) return StopAtlasTrip("the game is not in front", "Click the game once, then try again.");
            if (trip.Pulls > 0) return StopAtlasTrip("another window came to the front");
            SetForegroundWindow(game);
            return;
        }
        POINT mouse{};
        GetCursorPos(&mouse);
        if (trip.Pulls > 0 && std::hypot(static_cast<float>(mouse.x - trip.Mouse.x), static_cast<float>(mouse.y - trip.Mouse.y)) > 40.f) {
            return StopAtlasTrip("mouse moved by hand");
        }
        const auto spot = m_atlasSpots.find(trip.To);
        if (spot == m_atlasSpots.end() || !m_atlasView) {
            if (now - trip.Began > std::chrono::seconds(3)) StopAtlasTrip("no place known", "I can't tell where this map is from here.");
            return;
        }
        const AtlasSpot& to = spot->second;
        // The atlas may still slide, and a map that comes into view needs a moment to be listed.
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        const Atlas::Point here = m_atlasView->ToBoard({ size.x * 0.5f, size.y * 0.5f });
        if (Atlas::Apart(here, trip.Last) > 0.05f || to.Listed != trip.Listed) {
            trip.Last = here;
            trip.Listed = to.Listed;
            trip.Still = now;
            return;
        }
        const bool reached = to.Ahead && AtlasInReach(to.At);
        if (now - trip.Still < std::chrono::milliseconds(reached && !to.Listed ? 900 : 120)) return;

        char text[192];
        if (reached) {
            POINT at{};
            if (ToDesktop(to.At, at)) SetCursorPos(at.x, at.y);
            m_atlasFlash = trip.To;
            m_atlasFlashUntil = now + std::chrono::seconds(4);
            std::snprintf(text, sizeof(text), "at the map after %d pulls, %.1f away, %.0f,%.0f%s", trip.Pulls, to.Away, to.At.X, to.At.Y, to.Listed ? "" : ", place only worked out");
            return StopAtlasTrip(text, to.Listed ? "" : "About here: the game doesn't show this map right now.");
        }
        if (!m_s.AtlasDrag) return StopAtlasTrip("off the screen, moving the atlas is off", "This map is off the screen.");
        // A pull that did next to nothing began on something other than the atlas: not there again.
        if (trip.Pulls > 0 && Atlas::Apart(here, trip.Before) < trip.Length * 0.15f) {
            trip.Bad.push_back(trip.From);
            if (++trip.Stuck >= 5) return StopAtlasTrip("the atlas does not follow", "The atlas doesn't move any further that way.");
        } else {
            trip.Stuck = 0;
        }
        if (trip.Pulls > 0 && to.Away > trip.Left + 3.f) return StopAtlasTrip("farther than before", "That went the wrong way, so I stopped.");
        if (trip.Pulls >= 60) return StopAtlasTrip("too many pulls", "I could not get there.");
        const auto pull = Atlas::PullTowards(*m_atlasView, { static_cast<float>(trip.To.first), static_cast<float>(trip.To.second) },
                                             { size.x, size.y }, m_atlasDots, m_atlasBox, trip.Bad);
        if (!pull) return StopAtlasTrip("no free spot to pull from", "I found no free spot to drag the atlas from.");
        POINT from{};
        if (!ToDesktop(pull->From, from) || !ToDesktop(pull->To, trip.Mouse)) return StopAtlasTrip("no game window");
        trip.Before = here;
        trip.From = pull->From;
        trip.Left = to.Away;
        trip.Length = pull->Length;
        ++trip.Pulls;
        std::snprintf(text, sizeof(text), "pull %d: %.1f away, view at %.1f,%.1f, by %.1f from %.0f,%.0f to %.0f,%.0f", trip.Pulls, to.Away, here.X, here.Y,
                      pull->Length, pull->From.X, pull->From.Y, pull->To.X, pull->To.Y);
        LogAtlas(text);
        m_atlasMouse.Drag(from, trip.Mouse);
    }

    // While the atlas is open: the bookmarked maps as a list and as rings on the atlas.
    void DrawAtlasBookmarks() {
        if (!m_s.ShowAtlasBookmarks || !UpdateAtlas()) {
            if (m_atlasTrip) StopAtlasTrip("atlas closed");
            m_atlasTitle.Held = false;
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        struct Row { Atlas::Grid At; std::string Name; bool Ready, Modifier; };
        std::vector<Row> rows;
        for (const auto& [at, map] : m_atlasBook.Maps()) rows.push_back({ at, map.Text(), m_atlasReady.count(at) > 0, !map.Contents.empty() });
        std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
            return std::make_tuple(a.Modifier, !a.Ready, a.Name) < std::make_tuple(b.Modifier, !b.Ready, b.Name);
        });
        // Two lists, by name and by modifier, each no longer than this.
        size_t more[2]{}, count[2]{};
        std::erase_if(rows, [&](const Row& row) { return ++count[row.Modifier] > 15 && ++more[row.Modifier]; });
        const size_t shown = rows.size();
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        const ImVec4 gold(1.00f, 0.84f, 0.45f, 1.f), green(0.45f, 0.95f, 0.58f, 1.f), grey(0.62f, 0.64f, 0.68f, 1.f), white(0.95f, 0.95f, 0.98f, 1.f);

        // The mouse belongs to the game while the atlas is pulled.
        const bool travelling = m_atlasTrip.has_value() || m_atlasMouse.Busy();
        if (travelling) ctx()->Overlay.SetWantsOverlayInput(false);
        const bool interactive = !travelling && (!m_s.LockLevelingHud || ctx()->Game.IsMenuVisible());
        const bool grabbed = !travelling && GrabTitle(m_atlasTitle);
        const bool clicked = (grabbed || interactive) && ImGui::IsMouseReleased(0) && ImGui::GetIO().MouseDragMaxDistanceSqr[0] < 16.f;
        std::optional<Atlas::Grid> hovered;

        ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings;
        if (!interactive && !grabbed) flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove;
        ImGui::SetNextWindowPos(ImVec2(m_s.AtlasHudPosX, m_s.AtlasHudPosY), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.88f);
        if (ImGui::Begin("##AntiGatekeepAtlas", nullptr, flags)) {
            if (interactive || grabbed) {
                const ImVec2 pos = ImGui::GetWindowPos();
                m_s.AtlasHudPosX = pos.x;
                m_s.AtlasHudPosY = pos.y;
            }
            ImGui::SetWindowFontScale(m_s.AtlasHudScale);
            // A click on the title minimizes the window; the rings on the atlas stay.
            const bool onTitle = !travelling && MouseIn(m_atlasTitle.Min, m_atlasTitle.Max);
            DrawFoldButton(m_s.AtlasHudMinimized, onTitle);
            ImGui::TextColored(gold, "Atlas bookmarks (%d)", static_cast<int>(count[0] + count[1]));
            EndTitle(m_atlasTitle, grabbed && onTitle);
            const size_t listed = m_s.AtlasHudMinimized ? 0 : shown;
            if (clicked && onTitle) {
                m_s.AtlasHudMinimized = !m_s.AtlasHudMinimized;
                m_s.Save(DirectoryPath());
            }
            if (rows.empty() && !m_s.AtlasHudMinimized) ImGui::TextColored(grey, "No open map here is on your list.");
            const float font = ImGui::GetFontSize(), line = std::floor(font * 1.4f), gap = font * 0.6f;
            float names = 0.f, notes = 0.f;
            std::vector<std::string> texts;
            for (size_t i = 0; i < listed; ++i) {
                const auto spot = m_atlasSpots.find(rows[i].At);
                std::string text = spot == m_atlasSpots.end() ? "" : std::to_string(static_cast<int>(std::lround(spot->second.Away))) + " away";
                if (rows[i].Ready) text += "  ready to run";
                texts.push_back(text);
                names = (std::max)(names, ImGui::CalcTextSize(rows[i].Name.c_str()).x);
                notes = (std::max)(notes, ImGui::CalcTextSize(text.c_str()).x);
            }
            const float width = line * 2.2f + names + gap + notes + gap + line;
            std::optional<Atlas::Grid> forget;
            const auto rest = [&](bool modifier) { if (more[modifier]) ImGui::TextColored(grey, "and %d more", static_cast<int>(more[modifier])); };
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 2.f));
            for (size_t i = 0; i < listed; ++i) {
                const Row& row = rows[i];
                if (i == 0 || row.Modifier != rows[i - 1].Modifier) {
                    if (i > 0) {
                        rest(false);
                        ImGui::Dummy(ImVec2(width, font * 0.3f));
                    }
                    ImGui::TextColored(gold, row.Modifier ? "By modifier" : "By name");
                }
                const ImVec2 at = ImGui::GetCursorScreenPos(), to(at.x + width, at.y + line);
                ImGui::Dummy(ImVec2(width, line));
                m_atlasTitle.Parts.push_back({ at, to });
                const bool over = !travelling && MouseIn(at, to), going = m_atlasTrip && m_atlasTrip->To == row.At;
                if (over) hovered = row.At;
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRectFilled(at, to, going ? IM_COL32(120, 84, 24, 230) : over ? IM_COL32(74, 86, 110, 230) : IM_COL32(44, 50, 63, 215), 3.f);
                const float y = at.y + (line - font) * 0.5f;
                const std::string number = std::to_string(i + 1);
                dl->AddText(ImVec2(at.x + line * 0.55f - ImGui::CalcTextSize(number.c_str()).x * 0.5f, y), ImGui::ColorConvertFloat4ToU32(gold), number.c_str());
                const auto spot = m_atlasSpots.find(row.At);
                if (spot != m_atlasSpots.end()) {
                    // Which way it is, or a dot when it is on the screen.
                    const ImVec2 c(at.x + line * 1.55f, at.y + line * 0.5f);
                    if (spot->second.Ahead && AtlasInReach(spot->second.At)) {
                        dl->AddCircleFilled(c, line * 0.16f, IM_COL32(255, 255, 255, 230));
                    } else {
                        const ImVec2 d(spot->second.Way.X, spot->second.Way.Y);
                        const float r = line * 0.3f;
                        dl->AddTriangleFilled(ImVec2(c.x + d.x * r, c.y + d.y * r), ImVec2(c.x - d.x * r - d.y * r * 0.7f, c.y - d.y * r + d.x * r * 0.7f),
                                              ImVec2(c.x - d.x * r + d.y * r * 0.7f, c.y - d.y * r - d.x * r * 0.7f), IM_COL32(255, 255, 255, 230));
                    }
                }
                dl->AddText(ImVec2(at.x + line * 2.2f, y), ImGui::ColorConvertFloat4ToU32(white), row.Name.c_str());
                dl->AddText(ImVec2(at.x + line * 2.2f + names + gap, y), ImGui::ColorConvertFloat4ToU32(row.Ready ? green : grey), texts[i].c_str());
                // The x at the end takes the map off the list.
                const bool overX = over && MouseIn(ImVec2(to.x - line, at.y), to);
                const ImVec2 x(to.x - line * 0.5f, at.y + line * 0.5f);
                const float arm = line * 0.17f;
                const ImU32 ink = overX ? IM_COL32(255, 120, 110, 255) : IM_COL32(170, 175, 185, 220);
                dl->AddLine(ImVec2(x.x - arm, x.y - arm), ImVec2(x.x + arm, x.y + arm), ink, 1.8f);
                dl->AddLine(ImVec2(x.x - arm, x.y + arm), ImVec2(x.x + arm, x.y - arm), ink, 1.8f);
                if (clicked && overX) {
                    forget = row.At;
                } else if (clicked && over) {
                    m_atlasTrip = AtlasTrip{};
                    m_atlasTrip->To = row.At;
                    m_atlasTrip->Began = m_atlasTrip->Still = now;
                    m_atlasNote.clear();
                    LogAtlas("clicked '" + row.Name + "' (" + std::to_string(row.At.first) + "," + std::to_string(row.At.second) + ")");
                }
            }
            if (listed > 0) rest(rows.back().Modifier);
            ImGui::PopStyleVar();
            if (forget) {
                LogAtlas("forgotten (" + std::to_string(forget->first) + "," + std::to_string(forget->second) + ")");
                m_atlasBook.Forget(*forget);
                SaveAtlasBook();
            }
            if (!m_atlasNote.empty() && now < m_atlasNoteUntil) ImGui::TextColored(gold, "%s", m_atlasNote.c_str());
            const ImVec2 pos = ImGui::GetWindowPos(), box = ImGui::GetWindowSize();
            m_atlasBox = { { pos.x, pos.y }, { pos.x + box.x, pos.y + box.y } };
            const ImVec2 inside((std::max)(0.f, (std::min)(pos.x, size.x - box.x)), (std::max)(0.f, (std::min)(pos.y, size.y - box.y)));
            if (!m_atlasTitle.Held && !ImGui::IsMouseDown(0) && (inside.x != pos.x || inside.y != pos.y)) ImGui::SetWindowPos(inside);
        }
        ImGui::End();

        if (ImDrawList* dl = ImGui::GetBackgroundDrawList()) {
            for (size_t i = 0; i < shown; ++i) {
                const auto spot = m_atlasSpots.find(rows[i].At);
                if (spot == m_atlasSpots.end() || !spot->second.Ahead || !AtlasInReach(spot->second.At)) continue;
                const bool lit = hovered == rows[i].At || (m_atlasTrip && m_atlasTrip->To == rows[i].At) || (m_atlasFlash == rows[i].At && now < m_atlasFlashUntil);
                const float beat = lit ? 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 7.f) : 0.f;
                const float r = std::clamp(spot->second.Radius, 16.f, 48.f) + 4.f + beat * 6.f;
                const ImVec2 c(spot->second.At.X, spot->second.At.Y);
                dl->AddCircle(c, r + 1.5f, IM_COL32(0, 0, 0, 170), 0, lit ? 5.f : 4.f);
                dl->AddCircle(c, r, rows[i].Ready ? IM_COL32(110, 240, 145, 255) : IM_COL32(255, 210, 95, 255), 0, lit ? 3.5f : 2.f);
                DrawRuneshapeBadge(dl, ImVec2(c.x + r * 0.75f, c.y - r * 0.75f), 10.f, static_cast<int>(i + 1), gold);
            }
        }
        ContinueAtlasTrip();
    }

    // One list of what to look for: remove, type or pick from what the atlas has.
    void DrawAtlasWishes(const char* id, std::string& setting, char (&typed)[96], const std::set<std::string>& known, const char* choose) {
        ImGui::PushID(id);
        std::vector<std::string> names = Atlas::SplitNames(setting);
        const auto keep = [&] {
            setting = Atlas::JoinNames(names);
            m_atlasNextRead = {};
            m_s.Save(DirectoryPath());
        };
        int drop = -1;
        for (size_t i = 0; i < names.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Button(I18n::TrId("btn_atlas_remove"))) drop = static_cast<int>(i);
            ImGui::SameLine();
            ImGui::TextUnformatted(names[i].c_str());
            ImGui::PopID();
        }
        if (drop >= 0) {
            names.erase(names.begin() + drop);
            keep();
        }
        const auto add = [&](const std::string& text) {
            for (const auto& name : Atlas::SplitNames(text)) if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
            keep();
        };
        Ui::Row(I18n::Tr("settings_atlas_add"));
        const bool entered = ImGui::InputText("##atlas_add", typed, sizeof(typed), ImGuiInputTextFlags_EnterReturnsTrue);
        if ((ImGui::Button(I18n::TrId("btn_atlas_add")) || entered) && !Atlas::Trimmed(typed).empty()) {
            add(typed);
            typed[0] = 0;
        }
        Ui::Row(I18n::Tr("settings_atlas_pick"));
        ImGui::BeginDisabled(known.empty());
        if (ImGui::BeginCombo("##atlas_pick", known.empty() ? I18n::Tr("atlas_pick_none") : choose)) {
            for (const auto& name : known) if (ImGui::Selectable(name.c_str(), Atlas::Wanted(name, names))) add(name);
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        ImGui::PopID();
    }

    void DrawAtlasTab() {
        Ui::Section(I18n::Tr("tab_atlas"));
        Ui::Switch(I18n::TrId("settings_show_atlas"), &m_s.ShowAtlasBookmarks);
        Ui::Hint(I18n::Tr("hint_show_atlas"));
        ImGui::BeginDisabled(!m_s.ShowAtlasBookmarks);
        Ui::Switch(I18n::TrId("settings_atlas_drag"), &m_s.AtlasDrag);
        Ui::Hint(I18n::Tr("hint_atlas_drag"));
        Ui::Slider(I18n::TrId("settings_atlas_scale"), &m_s.AtlasHudScale, 0.6f, 2.0f, "%.2f");

        std::set<std::string> maps, contents;
        for (const auto& [at, name] : m_atlasNames) maps.insert(name);
        for (const auto& [at, content] : m_atlasContents) contents.insert(content.Names.begin(), content.Names.end());
        Ui::Section(I18n::Tr("sec_atlas_names"));
        DrawAtlasWishes("maps", m_s.AtlasWatch, m_atlasTyped, maps, I18n::Tr("atlas_pick_some"));
        Ui::Section(I18n::Tr("sec_atlas_contents"));
        Ui::Hint(I18n::Tr("hint_atlas_contents"));
        DrawAtlasWishes("contents", m_s.AtlasContents, m_atlasTypedContent, contents, I18n::Tr("atlas_pick_content"));
        if (ImGui::Button(I18n::TrId("btn_atlas_forget"))) {
            m_atlasBook.Clear();
            SaveAtlasBook();
            m_atlasLoaded = true;
            m_atlasChar = m_charKey;
            m_atlasNextRead = {};
        }
        Ui::Hint(I18n::Tr("hint_atlas_forget"));
        ImGui::EndDisabled();
    }

    // Azmeri wisps move, so the entity types that hold them are read about 15 times a second. The
    // host files them under Unidentified today; other types are probed in turn, one every quarter
    // second, and join the fast scan only while they hold a wisp. Runs with the large map closed
    // too, since a wisp is only reported while the player is near it: its last position is kept per
    // area instance, so it also survives a portal to town and back. It is dropped once the wisp has
    // gone into a monster or a strongbox: its "active" state ends, or it is no longer reported
    // although the player is close to where it was.
    void UpdateWisps() {
        const auto now = std::chrono::steady_clock::now();
        if (now - m_lastWispScan < std::chrono::milliseconds(66)) return;
        m_lastWispScan = now;
        int probe = -1;
        if (now - m_lastWispProbe >= std::chrono::milliseconds(250)) {
            m_lastWispProbe = now;
            probe = m_wispProbeNext;
            m_wispProbeNext = (m_wispProbeNext + 1) % kWispProbeTypes;
        }

        auto scan = [&](PluginSDK::EntityType et) {
            bool any = false;
            const PluginSDK::Snapshot s = ctx()->Game.GetSnapshot(et);
            m_wispAreaKey = s.CurrentAreaHash.empty() ? m_areaId : s.CurrentAreaHash;
            if (s.Player.IsValid) {
                m_wispPlayerZ = s.Player.TerrainHeight;
                m_wispPlayerGrid = ImVec2(s.Player.GridPositionX, s.Player.GridPositionY);
            }
            m_miniMapHalf = ImVec2(s.MiniMap.SizeX * 0.5f, s.MiniMap.SizeY * 0.5f);
            for (const auto& e : s.Entities) {
                if (!e.IsValid || e.IsSleeping) continue;
                if (e.GridPositionX <= 0.f && e.GridPositionY <= 0.f) continue;
                Wisp::Info info = Wisp::Identify(e.Path, et == PluginSDK::EntityType::AzmeriWisp);
                if (!info.IsWisp) continue;
                any = true;
                WispDot& dot = m_wispAreas[m_wispAreaKey][e.Id];
                dot.X = e.GridPositionX;
                dot.Y = e.GridPositionY;
                dot.Z = e.TerrainHeight;
                dot.Info = std::move(info);
                dot.LastSeen = now;
                for (const auto& [name, value] : ReadNamedStates(e)) {
                    if (name != "active") continue;
                    if (value == 1) dot.WasActive = true;
                    const bool gone = dot.WasActive && value != 1;
                    if (gone && !dot.Gone) AssignSpiritToStrongbox(dot);
                    dot.Gone = gone;
                }
            }
            return any;
        };
        scan(PluginSDK::EntityType::Monster);
        scan(PluginSDK::EntityType::AzmeriWisp);
        scan(PluginSDK::EntityType::Unidentified);
        const PluginSDK::EntityType probeTypes[kWispProbeTypes] = {
            PluginSDK::EntityType::OtherImportant,
            PluginSDK::EntityType::Renderable,
            PluginSDK::EntityType::NPC
        };
        for (int i = 0; i < kWispProbeTypes; ++i) {
            if (i == probe || m_wispProbeHit[i]) m_wispProbeHit[i] = scan(probeTypes[i]);
        }

        // A live wisp is reported well beyond this distance (seen at 128 cells).
        constexpr float kSurelyReported = 80.f;
        std::erase_if(m_wispAreas[m_wispAreaKey], [&](const auto& entry) {
            const WispDot& w = entry.second;
            const bool ended = now - w.LastSeen > std::chrono::seconds(2) &&
                               std::hypot(w.X - m_wispPlayerGrid.x, w.Y - m_wispPlayerGrid.y) < kSurelyReported;
            if (ended && !w.Gone) AssignSpiritToStrongbox(w);
            return ended;
        });

        // Old maps are not returned to: keep the current one when many have piled up.
        if (m_wispAreas.size() > 16) {
            std::erase_if(m_wispAreas, [&](const auto& area) { return area.first != m_wispAreaKey; });
        }
    }

    const ImVec4& WispColor(Wisp::Type type) const {
        switch (type) {
            case Wisp::Type::Wild:   return m_s.WispWildColor;
            case Wisp::Type::Primal: return m_s.WispPrimalColor;
            case Wisp::Type::Vivid:  return m_s.WispVividColor;
            case Wisp::Type::Sacred: return m_s.WispSacredColor;
            case Wisp::Type::Blood:  return m_s.WispBloodColor;
            default:                 return m_s.WispOtherColor;
        }
    }

    // The program ships the game's own wisp pictures (Resources/radar/azmeri), read once from
    // <program>/Plugins/<this plugin>. Without them the wisps are drawn as plain flames.
    void LoadWispIconsOnce() {
        if (m_wispIconsTried || !ctx()->D3DDevice) return;
        m_wispIconsTried = true;
        const std::filesystem::path dir =
            DirectoryPath().parent_path().parent_path() / "Resources" / "radar" / "azmeri";
        const std::pair<Wisp::Type, const char*> files[] = {
            { Wisp::Type::Wild,   "wisp_wild.png" },   { Wisp::Type::Primal, "wisp_primal.png" },
            { Wisp::Type::Vivid,  "wisp_vivid.png" },  { Wisp::Type::Sacred, "wisp_sacred.png" },
            { Wisp::Type::Blood,  "wisp_blood.png" },
        };
        for (const auto& [type, file] : files) {
            m_wispIcons[static_cast<size_t>(type)] = IconTexture::Load(ctx()->D3DDevice, dir / file);
        }
    }

    // A wisp at its position, or fainter at its last known one: its picture on a dark disc with a
    // ring in its color, which keeps it readable at map size.
    void DrawWispIcon(ImDrawList* dl, const ImVec2& pt, float r, const WispDot& w) const {
        const bool live = std::chrono::steady_clock::now() - w.LastSeen < std::chrono::milliseconds(1500);
        ImVec4 color = WispColor(w.Info.Kind);
        if (!live) color.w *= 0.6f;
        const ImU32 col = ImGui::ColorConvertFloat4ToU32(color);
        if (ID3D11ShaderResourceView* icon = m_wispIcons[static_cast<size_t>(w.Info.Kind)]) {
            const float disc = r * 1.5f;
            const float half = r * 1.9f;
            dl->AddCircleFilled(pt, disc, IM_COL32(0, 0, 0, live ? 200 : 130), 24);
            dl->AddCircle(pt, disc, col, 24, 1.8f);
            dl->AddImage(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(icon)),
                         ImVec2(pt.x - half, pt.y - half), ImVec2(pt.x + half, pt.y + half),
                         ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), IM_COL32(255, 255, 255, live ? 255 : 150));
            return;
        }
        auto flame = [&](float fr, ImU32 c) {
            dl->AddTriangleFilled(ImVec2(pt.x, pt.y - fr * 2.1f), ImVec2(pt.x + fr * 0.88f, pt.y - fr * 0.47f),
                                  ImVec2(pt.x - fr * 0.88f, pt.y - fr * 0.47f), c);
            dl->AddCircleFilled(pt, fr, c, 16);
        };
        flame(r + 2.0f, IM_COL32(0, 0, 0, live ? 220 : 150));
        flame(r, col);
        if (live) dl->AddCircleFilled(pt, r * 0.4f, IM_COL32(255, 255, 255, 230), 10);
    }

    void DrawWisps(ImDrawList* dl, float playerZ) const {
        if (!m_s.ShowWisps) return;
        const auto area = m_wispAreas.find(m_wispAreaKey);
        if (area == m_wispAreas.end()) return;
        for (const auto& [id, w] : area->second) {
            if (w.Gone) continue;
            float sx = 0.f, sy = 0.f;
            if (!ctx()->Render.GridToLargeMap(w.X, w.Y, w.Z - playerZ, sx, sy)) continue;
            const ImVec2 pt(sx, sy);
            const float r = m_s.WispIconSize;
            DrawWispIcon(dl, pt, r, w);
            if (m_s.ShowWispNames) {
                const char* label = w.Info.Name.c_str();
                const ImVec2 ts = ImGui::CalcTextSize(label);
                const ImVec2 tp(pt.x - ts.x * 0.5f, pt.y + r * 1.9f + 4.f);
                dl->AddRectFilled(ImVec2(tp.x - 4.f, tp.y - 2.f),
                                  ImVec2(tp.x + ts.x + 4.f, tp.y + ts.y + 2.f), IM_COL32(0, 0, 0, 220), 3.f);
                dl->AddText(tp, ImGui::ColorConvertFloat4ToU32(WispColor(w.Info.Kind)), label);
            }
        }
    }

    // Corner minimap: icons only, no names, and only those inside its frame.
    void DrawWispsOnMinimap() const {
        if (!m_s.ShowWisps || !m_s.ShowWispsMinimap) return;
        const auto area = m_wispAreas.find(m_wispAreaKey);
        if (area == m_wispAreas.end()) return;
        const PluginSDK::MapTransform t = ctx()->Render.GetMiniMapTransform();
        if (!t.IsVisible || m_miniMapHalf.x <= 0.f || m_miniMapHalf.y <= 0.f) return;
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        if (!dl) return;
        for (const auto& [id, w] : area->second) {
            if (w.Gone) continue;
            float sx = 0.f, sy = 0.f;
            if (!ctx()->Render.GridToMiniMap(w.X, w.Y, w.Z - m_wispPlayerZ, sx, sy)) continue;
            if (std::abs(sx - t.CenterX) > m_miniMapHalf.x || std::abs(sy - t.CenterY) > m_miniMapHalf.y) continue;
            DrawWispIcon(dl, ImVec2(sx, sy), (std::max)(3.0f, m_s.WispIconSize * 0.7f), w);
        }
    }

    // The host reads the sleeping entities only while a plugin asks for them, and that costs it a
    // fuller entity walk. So the dump asks for them briefly and appends them once they have arrived.
    void RequestSleepingDump() {
        if (!ctx()->Overlay.HasEntityScanFlags()) {
            std::ofstream out(DirectoryPath() / "config" / "zone_dump.txt", std::ios::app);
            out << "\n=== SLEEPING ENTITIES: not supported by this PoeFixer version ===\n";
            return;
        }
        ctx()->Overlay.SetEntityScanFlags(PluginSDK::EntityScan::IncludeSleeping);
        m_sleepingDumpPending = true;
        m_sleepingDumpAt = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    }

    void AppendSleepingDumpWhenReady() {
        if (!m_sleepingDumpPending || std::chrono::steady_clock::now() < m_sleepingDumpAt) return;
        m_sleepingDumpPending = false;
        const PluginSDK::Snapshot s = ctx()->Game.GetSnapshot();
        ctx()->Overlay.SetEntityScanFlags(0);
        std::ofstream out(DirectoryPath() / "config" / "zone_dump.txt", std::ios::app);
        if (!out.is_open()) return;

        const float px = s.Player.GridPositionX, py = s.Player.GridPositionY;
        struct KindRow { float nearest; float farthest; int count; std::string text; };
        std::unordered_map<std::string, KindRow> kinds;
        size_t sleeping = 0;
        for (const auto& e : s.Entities) {
            if (e.IsSleeping) ++sleeping;
            const float d = std::hypot(e.GridPositionX - px, e.GridPositionY - py);
            std::ostringstream row;
            row << "sleep=" << e.IsSleeping << " type=" << static_cast<int>(e.EntityType)
                << " st=" << static_cast<int>(e.EntityState) << " valid=" << e.IsValid
                << " icon=" << e.Components.HasMinimapIcon() << " ";
            for (wchar_t wc : e.Path) row << (wc < 128 ? static_cast<char>(wc) : '?');
            auto [it, added] = kinds.try_emplace(row.str(), KindRow{ d, d, 0, row.str() });
            ++it->second.count;
            it->second.nearest = (std::min)(it->second.nearest, d);
            it->second.farthest = (std::max)(it->second.farthest, d);
        }
        std::vector<KindRow> rows;
        for (auto& [key, row] : kinds) rows.push_back(std::move(row));
        std::sort(rows.begin(), rows.end(), [](const KindRow& a, const KindRow& b) { return a.farthest > b.farthest; });
        out << "\n=== EVERY ENTITY, WITH SLEEPING ONES (" << s.Entities.size() << " entities, " << sleeping
            << " sleeping, " << rows.size() << " kinds, farthest first) area=" << s.CurrentAreaHash
            << " player=(" << px << "," << py << ") ===\n";
        for (const auto& r : rows) {
            out << std::fixed << std::setprecision(1) << "near=" << r.nearest << " far=" << r.farthest
                << " count=" << r.count << " " << r.text << "\n";
        }
        out << "=== END OF SLEEPING ENTITIES ===\n";
    }

    // The game's visible interface, for reading the temple console. In its own file: it is long.
    void DumpInterface() {
        std::ofstream out(DirectoryPath() / "config" / "temple_dump.txt");
        if (!out.is_open()) return;
        m_temple.Write(out);
        TempleDump::Writer(*ctx(), out).Run();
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
        out << "WispAreaKey: " << m_wispAreaKey << "\n";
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

        // Dump Expedition / Runeshape / NPC entities for exact path debugging.
        struct EntRow { float dist; float x; float y; int type; std::string path; };
        std::vector<EntRow> expEnts;
        const PluginSDK::EntityType dumpTypes[] = {
            PluginSDK::EntityType::OtherImportant,
            PluginSDK::EntityType::NPC,
            PluginSDK::EntityType::Renderable,
            PluginSDK::EntityType::Unidentified,
            PluginSDK::EntityType::ExpeditionMarker,
            PluginSDK::EntityType::ExpeditionRemnant,
            PluginSDK::EntityType::Chest
        };
        for (auto et : dumpTypes) {
            const PluginSDK::Snapshot s = ActiveSnapshot(et);
            for (const auto& e : s.Entities) {
                if (!e.IsValid) continue;
                const auto& wp = e.Path;
                const bool match = (et == PluginSDK::EntityType::ExpeditionMarker ||
                                    et == PluginSDK::EntityType::ExpeditionRemnant ||
                                    wp.find(L"Expedition") != std::wstring::npos ||
                                    wp.find(L"expedition") != std::wstring::npos ||
                                    wp.find(L"Detonator") != std::wstring::npos ||
                                    wp.find(L"detonator") != std::wstring::npos ||
                                    wp.find(L"Explosive") != std::wstring::npos ||
                                    wp.find(L"Rune") != std::wstring::npos ||
                                    wp.find(L"Dannig") != std::wstring::npos ||
                                    wp.find(L"Tujen") != std::wstring::npos ||
                                    wp.find(L"Gwennen") != std::wstring::npos ||
                                    wp.find(L"Rog") != std::wstring::npos);
                if (!match) continue;
                std::string ap;
                ap.reserve(wp.size());
                for (wchar_t wc : wp) ap.push_back(wc < 128 ? static_cast<char>(wc) : '?');
                expEnts.push_back({ std::hypot(e.GridPositionX - px, e.GridPositionY - py),
                                    e.GridPositionX, e.GridPositionY, static_cast<int>(e.EntityType), std::move(ap) });
            }
        }
        std::sort(expEnts.begin(), expEnts.end(), [](const EntRow& a, const EntRow& b) { return a.dist < b.dist; });
        out << "\n=== EXPEDITION / RUNESHAPE ENTITIES (" << expEnts.size() << ", nearest first) ===\n";
        for (const auto& r : expEnts) {
            out << std::fixed << std::setprecision(1)
                << "dist=" << r.dist << " type=" << r.type << " grid=(" << r.x << "," << r.y << ") " << r.path << "\n";
        }

        DumpRuneshapes(out);
        DumpExpeditionPlan(out);

        // Dump Delirium / Affliction / Mirror / Breach entities for shard differentiation.
        struct DeliRow { float dist; float x; float y; int type; int subtype; int state; int rarity; int smCount; std::string path; };
        std::vector<DeliRow> deliEnts;
        const PluginSDK::EntityType deliTypes[] = {
            PluginSDK::EntityType::DeliriumSpawner,
            PluginSDK::EntityType::DeliriumBomb,
            PluginSDK::EntityType::OtherImportant,
            PluginSDK::EntityType::Renderable,
            PluginSDK::EntityType::Shrine,
            PluginSDK::EntityType::Unidentified
        };
        for (auto et : deliTypes) {
            const PluginSDK::Snapshot s = ActiveSnapshot(et);
            for (const auto& e : s.Entities) {
                if (!e.IsValid) continue;
                const auto& wp = e.Path;
                const bool match = (et == PluginSDK::EntityType::DeliriumSpawner ||
                                    et == PluginSDK::EntityType::DeliriumBomb ||
                                    wp.find(L"Delirium") != std::wstring::npos ||
                                    wp.find(L"delirium") != std::wstring::npos ||
                                    wp.find(L"Affliction") != std::wstring::npos ||
                                    wp.find(L"affliction") != std::wstring::npos ||
                                    wp.find(L"Mirror") != std::wstring::npos ||
                                    wp.find(L"mirror") != std::wstring::npos ||
                                    wp.find(L"Shard") != std::wstring::npos ||
                                    wp.find(L"shard") != std::wstring::npos ||
                                    wp.find(L"Breach") != std::wstring::npos ||
                                    wp.find(L"breach") != std::wstring::npos);
                if (!match) continue;
                int smCount = 0;
                if (e.Components.HasStateMachine()) {
                    const auto sm = ctx()->Components.ReadStateMachine(e.Components.StateMachine);
                    if (sm.Valid) smCount = sm.StatesCount;
                }
                std::string ap;
                ap.reserve(wp.size());
                for (wchar_t wc : wp) ap.push_back(wc < 128 ? static_cast<char>(wc) : '?');
                deliEnts.push_back({
                    std::hypot(e.GridPositionX - px, e.GridPositionY - py),
                    e.GridPositionX, e.GridPositionY,
                    static_cast<int>(e.EntityType), static_cast<int>(e.EntitySubtype),
                    static_cast<int>(e.EntityState), e.Rarity, smCount, std::move(ap)
                });
            }
        }
        std::sort(deliEnts.begin(), deliEnts.end(), [](const DeliRow& a, const DeliRow& b) { return a.dist < b.dist; });
        out << "\n=== DELIRIUM / BREACH ENTITIES (" << deliEnts.size() << ", nearest first) ===\n";
        for (const auto& r : deliEnts) {
            out << std::fixed << std::setprecision(1)
                << "dist=" << r.dist << " type=" << r.type << " sub=" << r.subtype
                << " st=" << r.state << " rar=" << r.rarity << " sm=" << r.smCount
                << " grid=(" << r.x << "," << r.y << ") " << r.path << "\n";
        }

        // Dump Azmeri wisps from every entity type, since the type they are filed under can vary.
        struct WispRow { float dist; std::string text; };
        std::vector<WispRow> wispRows;
        for (int ti = static_cast<int>(PluginSDK::EntityType::Unidentified);
             ti <= static_cast<int>(PluginSDK::EntityType::AzmeriWisp); ++ti) {
            const auto et = static_cast<PluginSDK::EntityType>(ti);
            const PluginSDK::Snapshot s = ctx()->Game.GetSnapshot(et);
            for (const auto& e : s.Entities) {
                std::string ap;
                std::string lower;
                for (wchar_t wc : e.Path) {
                    const char ch = wc < 128 ? static_cast<char>(wc) : '?';
                    ap.push_back(ch);
                    lower.push_back(ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch);
                }
                if (et != PluginSDK::EntityType::AzmeriWisp &&
                    lower.find("tormentedspirit") == std::string::npos &&
                    lower.find("azmeri") == std::string::npos &&
                    lower.find("wisp") == std::string::npos) continue;
                const Wisp::Info info = Wisp::Identify(e.Path, et == PluginSDK::EntityType::AzmeriWisp);
                const float d = std::hypot(e.GridPositionX - px, e.GridPositionY - py);
                std::ostringstream row;
                row << std::fixed << std::setprecision(1)
                    << "dist=" << d << " type=" << ti << " sub=" << static_cast<int>(e.EntitySubtype)
                    << " st=" << static_cast<int>(e.EntityState) << " rar=" << e.Rarity
                    << " valid=" << e.IsValid << " sleep=" << e.IsSleeping
                    << " hp=" << e.CurrentHP << "/" << e.MaxHP << " icon=" << e.Components.HasMinimapIcon()
                    << " radar=" << (info.IsWisp ? info.Name : "-") << "/" << static_cast<int>(info.Kind)
                    << " grid=(" << e.GridPositionX << "," << e.GridPositionY << ") " << ap << " id=" << e.Id << " states:";
                for (const auto& [name, value] : ReadNamedStates(e)) row << " " << name << "=" << value;
                wispRows.push_back({ d, row.str() });
            }
        }
        std::sort(wispRows.begin(), wispRows.end(), [](const WispRow& a, const WispRow& b) { return a.dist < b.dist; });
        out << "\n=== AZMERI WISP ENTITIES (" << wispRows.size() << ", nearest first) ===\n";
        for (const auto& r : wispRows) out << r.text << "\n";

        out << "\n=== WISPS ON THE RADAR ===\n";
        if (const auto area = m_wispAreas.find(m_wispAreaKey); area != m_wispAreas.end()) {
            for (const auto& [id, w] : area->second) {
                out << w.Info.Name << " id=" << id << " grid=(" << w.X << "," << w.Y << ") unseen="
                    << std::chrono::duration<float>(std::chrono::steady_clock::now() - w.LastSeen).count()
                    << "s active=" << w.WasActive << " gone=" << w.Gone << "\n";
            }
        }

        out << "\n=== STRONGBOXES ===\n";
        for (const auto& e : ctx()->Game.GetSnapshot(PluginSDK::EntityType::Chest).Entities) {
            if (!Strongbox::IsStrongbox(e.Path)) continue;
            out << std::fixed << std::setprecision(1)
                << "dist=" << std::hypot(e.GridPositionX - px, e.GridPositionY - py) << " id=" << e.Id
                << " st=" << static_cast<int>(e.EntityState) << " rar=" << e.Rarity << " opened=" << e.IsChestOpened
                << " sleep=" << e.IsSleeping << " grid=(" << e.GridPositionX << "," << e.GridPositionY << ") ";
            for (wchar_t wc : e.Path) out << (wc < 128 ? static_cast<char>(wc) : '?');
            if (const auto area = m_boxAreas.find(m_wispAreaKey); area != m_boxAreas.end()) {
                if (const auto box = area->second.find(e.Id); box != area->second.end() && box->second.Spirit.IsWisp) {
                    out << " spirit=" << box->second.Spirit.Name;
                }
            }
            out << " states:";
            for (const auto& [name, value] : ReadNamedStates(e)) out << " " << name << "=" << value;
            out << " mods+buffs:";
            for (const auto& id : ReadModAndBuffIds(e)) out << " " << id;
            out << "\n";
        }

        // Every kind of entity near the player, whatever its name, to find objects no filter above knows.
        struct NearRow { float dist; int count; std::string text; };
        std::unordered_map<std::string, NearRow> nearRows;
        for (const auto& e : ctx()->Game.GetSnapshot().Entities) {
            const float d = std::hypot(e.GridPositionX - px, e.GridPositionY - py);
            if (d > 200.f) continue;
            std::ostringstream row;
            row << "type=" << static_cast<int>(e.EntityType) << " st=" << static_cast<int>(e.EntityState)
                << " valid=" << e.IsValid << " sleep=" << e.IsSleeping
                << " icon=" << e.Components.HasMinimapIcon() << " ";
            for (wchar_t wc : e.Path) row << (wc < 128 ? static_cast<char>(wc) : '?');
            auto [it, added] = nearRows.try_emplace(row.str(), NearRow{ d, 0, row.str() });
            ++it->second.count;
            it->second.dist = (std::min)(it->second.dist, d);
        }
        std::vector<NearRow> nearSorted;
        for (auto& [key, row] : nearRows) nearSorted.push_back(std::move(row));
        std::sort(nearSorted.begin(), nearSorted.end(), [](const NearRow& a, const NearRow& b) { return a.dist < b.dist; });
        out << "\n=== ALL ENTITIES WITHIN 200 (" << nearSorted.size() << " kinds, nearest first) ===\n";
        for (size_t i = 0; i < nearSorted.size() && i < 1000; ++i) {
            out << std::fixed << std::setprecision(1) << "dist=" << nearSorted[i].dist
                << " count=" << nearSorted[i].count << " " << nearSorted[i].text << "\n";
        }

        const auto areaMods = ctx()->Game.GetAreaMods();
        out << "\n=== AREA MODS (" << areaMods.size() << ") ===\n";
        for (const auto& m : areaMods) {
            out << "val=" << m.value << " id=" << m.statId << " text=" << m.text << "\n";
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
        const auto snap = ActiveSnapshot(PluginSDK::EntityType::AreaTransition);
        m_areaLevel = snap.CurrentAreaLevel;
        const bool wasTown = m_isTownOrHideout;
        m_isTownOrHideout = snap.IsTown || snap.IsHideout ||
            ZonePath::WildcardMatch(snap.CurrentAreaName, "*town*") ||
            ZonePath::WildcardMatch(snap.CurrentAreaName, "*hideout*");
        const bool isCampaignId = !snap.CurrentAreaName.empty() &&
            (snap.CurrentAreaName.rfind("G1_", 0) == 0 ||
             snap.CurrentAreaName.rfind("G2_", 0) == 0 ||
             snap.CurrentAreaName.rfind("G3_", 0) == 0 ||
             snap.CurrentAreaName.rfind("G4_", 0) == 0 ||
             snap.CurrentAreaName.rfind("Sanctum_", 0) == 0);
        m_isEndgame = !m_isTownOrHideout && !snap.CurrentAreaName.empty() && !isCampaignId;
        if (wasTown && !m_isTownOrHideout) {
            bool dirty = false;
            if (m_playerLevel > m_lastVendorCheckedLevel) {
                m_lastVendorCheckedLevel = m_playerLevel;
                dirty = true;
            }
            const int fTier = FlaskTierForLevel(m_playerLevel);
            if (fTier > m_lastFlaskTier) {
                m_lastFlaskTier = fTier;
                dirty = true;
            }
            const int curAct = TownActNumber(m_areaName);
            if (curAct > m_lastFlaskAct) {
                m_lastFlaskAct = curAct;
                dirty = true;
            }
            if (dirty) SaveTimerState();
        }

        // Sync active character name & level (switches per-character progress & timer automatically).
        if (snap.Player.IsValid && snap.Player.Components.HasPlayer()) {
            const PluginSDK::Player pComp = ctx()->Components.ReadPlayer(snap.Player.Components.Player);
            if (pComp.Valid) {
                if (pComp.Level > 0) m_playerLevel = static_cast<int>(pComp.Level);
                if (!pComp.Name.empty()) {
                    const std::string newKey = LevelingGuide::SanitizeCharKey(pComp.Name);
                    if (!newKey.empty() && newKey != m_charKey) {
                        if (!m_charKey.empty()) {
                            m_guide.SaveProgress(DirectoryPath());
                            SaveTimerState();
                        }
                        m_charName = pComp.Name;
                        m_charKey = newKey;
                        m_guide.SetCharacterKey(m_charKey);
                        m_guide.LoadProgress(DirectoryPath());
                        LoadTimerState();
                        m_manualZoneIdx = -1;
                        if (!snap.CurrentAreaName.empty()) {
                            m_areaName = snap.CurrentAreaName;
                            m_guideZoneIdx = m_guide.AdvanceToArea(m_areaName);
                        }
                        m_forceRescan = true;
                        ctx()->Log.Info(("ZonePathRadar: active character -> " + m_charName).c_str());
                    }
                }
            }
        }

        if (!snap.CurrentAreaName.empty() && snap.CurrentAreaName != m_areaName) {
            m_areaName = snap.CurrentAreaName;
            m_questDropCollected = false;
            m_lastQuestDropCheck = {};
            m_manualZoneIdx = -1;
            const int prevCursor = m_guide.ProgressIndex();
            m_guideZoneIdx = m_guide.AdvanceToArea(m_areaName);
            if (m_guide.ProgressIndex() != prevCursor) {
                m_guide.SaveProgress(DirectoryPath());
            }
            OnTimerAreaChanged();
            m_forceRescan = true;
        }
    }

    static void SendCtrlKey(WORD vk) {
        INPUT inputs[4]{};
        inputs[0].type = INPUT_KEYBOARD; inputs[0].ki.wVk = VK_CONTROL;
        inputs[1].type = INPUT_KEYBOARD; inputs[1].ki.wVk = vk;
        inputs[2].type = INPUT_KEYBOARD; inputs[2].ki.wVk = vk;         inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
        inputs[3].type = INPUT_KEYBOARD; inputs[3].ki.wVk = VK_CONTROL; inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, inputs, sizeof(INPUT));
    }

    static bool SetClipboardUtf8(const std::string& utf8, std::wstring& prevOut, bool& hadPrev) {
        hadPrev = false;
        prevOut.clear();
        if (!OpenClipboard(nullptr)) return false;
        if (HANDLE hPrev = GetClipboardData(CF_UNICODETEXT)) {
            if (const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(hPrev))) {
                prevOut = p;
                hadPrev = true;
                GlobalUnlock(hPrev);
            }
        }
        const int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
        if (wlen <= 0) { CloseClipboard(); return false; }
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, static_cast<size_t>(wlen) * sizeof(wchar_t));
        if (!hMem) { CloseClipboard(); return false; }
        if (wchar_t* dst = static_cast<wchar_t*>(GlobalLock(hMem))) {
            MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, dst, wlen);
            GlobalUnlock(hMem);
        }
        EmptyClipboard();
        SetClipboardData(CF_UNICODETEXT, hMem);
        CloseClipboard();
        return true;
    }

    static void RestoreClipboardWide(const std::wstring& prev) {
        if (!OpenClipboard(nullptr)) return;
        const size_t bytes = (prev.size() + 1) * sizeof(wchar_t);
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (hMem) {
            if (wchar_t* dst = static_cast<wchar_t*>(GlobalLock(hMem))) {
                std::memcpy(dst, prev.c_str(), bytes);
                GlobalUnlock(hMem);
            }
            EmptyClipboard();
            SetClipboardData(CF_UNICODETEXT, hMem);
        }
        CloseClipboard();
    }

    void CheckVendorWindowAndApplyRegex() {
        if (!m_s.VendorRegexEnabled || m_s.VendorRegex.empty()) {
            m_vendorWasOpen = false;
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if ((now - m_lastVendorCheck) < std::chrono::milliseconds(200)) return;
        m_lastVendorCheck = now;

        const auto wins = ctx()->Ui.FindElements(
            0, "NPCBuyWindow", PluginSDK::UiMatchKind::ControlName, 12, true, 1);
        const bool isOpen = !wins.empty();

        if (isOpen && !m_vendorWasOpen && !m_vendorPasting.load()) {
            const HWND gameHwnd = ctx()->Game.GetGameWindow();
            if (gameHwnd && GetForegroundWindow() == gameHwnd &&
                !ctx()->Game.IsHostAutomationActive()) {
                const std::string regex = m_s.VendorRegex;
                m_vendorPasting.store(true);
                std::thread([this, regex, gameHwnd]() {
                    std::this_thread::sleep_for(std::chrono::milliseconds(140));
                    if (GetForegroundWindow() == gameHwnd) {
                        std::wstring prev;
                        bool hadPrev = false;
                        if (SetClipboardUtf8(regex, prev, hadPrev)) {
                            SendCtrlKey('F');
                            std::this_thread::sleep_for(std::chrono::milliseconds(50));
                            SendCtrlKey('A');
                            std::this_thread::sleep_for(std::chrono::milliseconds(25));
                            SendCtrlKey('V');
                            std::this_thread::sleep_for(std::chrono::milliseconds(120));
                            if (hadPrev) RestoreClipboardWide(prev);
                        }
                    }
                    m_vendorPasting.store(false);
                }).detach();
            }
        }
        m_vendorWasOpen = isOpen;
    }

    void DrawLevelingHud() {
        if (!m_s.ShowLevelingHud || (m_isEndgame && m_s.AutoHideCampaignInEndgame)) {
            ctx()->Overlay.SetWantsOverlayInput(false);
            return;
        }
        if (!m_guide.Loaded()) {
            m_guide.Load(DirectoryPath(), m_s.GuideFile);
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

        ImGui::SetNextWindowPos(ImVec2(m_s.GuideHudPosX, m_s.GuideHudPosY), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(320.f, 0.f), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(m_s.LevelingHudAlpha);

        if (ImGui::Begin("##ZonePathLevelingHud", nullptr, flags)) {
            if (interactive) {
                const ImVec2 pos = ImGui::GetWindowPos();
                if (std::abs(pos.x - m_s.GuideHudPosX) > 1.f || std::abs(pos.y - m_s.GuideHudPosY) > 1.f) {
                    m_s.GuideHudPosX = pos.x;
                    m_s.GuideHudPosY = pos.y;
                }
            }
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

                const CampaignCategory cat = m_guide.ClassifyStep(step);
                const ImVec4 textCol = ColorForCategory(cat);
                if (step.Optional) {
                    ImGui::TextColored(textCol, "[Opt]");
                    ImGui::SameLine();
                }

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

    void DrawStatusMiniHud() {
        if (m_isEndgame && m_s.AutoHideCampaignInEndgame) return;
        const ZoneExpHint* hint = FindZoneExpHint(m_areaName);
        const bool showTimer  = m_s.ShowSpeedrunTimer;
        const bool showExp    = m_s.ShowExpPenalty && m_playerLevel > 0;
        if (!showTimer && !showExp) return;

        const bool interactive = !m_s.LockLevelingHud || ctx()->Game.IsMenuVisible();
        if (!m_s.LockLevelingHud) {
            ctx()->Overlay.SetWantsOverlayInput(true);
        }

        ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoTitleBar |
                                 ImGuiWindowFlags_NoSavedSettings;
        if (!interactive) {
            flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove;
        }

        ImGui::SetNextWindowPos(ImVec2(m_s.StatusHudPosX, m_s.StatusHudPosY), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(m_s.LevelingHudAlpha);

        if (ImGui::Begin("##ZonePathStatusHud", nullptr, flags)) {
            if (interactive) {
                const ImVec2 pos = ImGui::GetWindowPos();
                if (std::abs(pos.x - m_s.StatusHudPosX) > 1.f || std::abs(pos.y - m_s.StatusHudPosY) > 1.f) {
                    m_s.StatusHudPosX = pos.x;
                    m_s.StatusHudPosY = pos.y;
                }
            }

            if (showTimer) {
                const bool paused = !m_timerRunning || m_timerFocusPaused;
                const ImVec4 tCol = paused
                    ? ImVec4(0.85f, 0.70f, 0.30f, 0.90f)
                    : ImVec4(0.35f, 0.95f, 0.55f, 1.00f);
                std::string timerLine = FormatDuration(m_timerTotalSec, true) +
                    " | Act " + FormatDuration(m_timerActSec, false) +
                    " | Zone " + FormatDuration(m_timerZoneSec, false);
                if (!m_timerRunning) timerLine += " [PAUSED]";
                else if (m_timerFocusPaused) timerLine += " [OUT OF FOCUS]";
                ImGui::TextColored(tCol, "%s", timerLine.c_str());
            }

            if (m_s.ShowExpPenalty && m_playerLevel > 0) {
                const int safe = 3 + (m_playerLevel / 16);
                const std::string recTag = (hint && hint->RecLevel > 0)
                    ? (" (Rec " + std::to_string(hint->RecLevel) + ")")
                    : "";
                if (m_isTownOrHideout || m_areaLevel <= 0) {
                    const std::string lvlLine = "Lv " + std::to_string(m_playerLevel) +
                        " | Safe max: " + std::to_string(m_playerLevel + safe);
                    ImGui::TextColored(ImVec4(0.80f, 0.85f, 0.90f, 0.95f), "%s", lvlLine.c_str());
                } else {
                    const int absDiff = std::abs(m_areaLevel - m_playerLevel);
                    const int eff = (absDiff > safe) ? (absDiff - safe) : 0;
                    double mult = 1.0;
                    if (eff > 0) {
                        const double base = static_cast<double>(m_playerLevel) + 5.0;
                        mult = std::pow(base / (base + std::pow(static_cast<double>(eff), 2.5)), 1.3);
                    }
                    const int pct = std::clamp(static_cast<int>(std::lround(mult * 100.0)), 1, 100);
                    const ImVec4 xpCol = (pct == 100)
                        ? ImVec4(0.35f, 0.95f, 0.55f, 1.00f)
                        : ((pct >= 80) ? ImVec4(1.00f, 0.84f, 0.25f, 1.00f)
                                       : ImVec4(1.00f, 0.35f, 0.35f, 1.00f));
                    const std::string xpLine = "Lv " + std::to_string(m_playerLevel) + recTag +
                        " | Zone " + std::to_string(m_areaLevel) + " | " +
                        std::to_string(pct) + "% XP";
                    ImGui::TextColored(xpCol, "%s", xpLine.c_str());
                }

                if (hint && hint->Quality > 0) {
                    const bool behind = (hint->RecLevel > 0 && m_playerLevel < hint->RecLevel);
                    const ImVec4 bCol = behind
                        ? ImVec4(1.00f, 0.84f, 0.15f, 1.00f)
                        : ImVec4(0.20f, 0.92f, 1.00f, 1.00f);
                    std::string badge = behind ? "[GREAT XP - CATCH UP!] " : "[GREAT XP] ";
                    badge += (hint->Note && hint->Note[0]) ? hint->Note : "Kill magic packs";
                    ImGui::TextColored(bCol, "%s", badge.c_str());
                } else if (hint && hint->Quality < 0) {
                    const char* note = (hint->Note && hint->Note[0]) ? hint->Note : "Skip mobs";
                    ImGui::TextColored(ImVec4(0.65f, 0.65f, 0.65f, 0.90f), "[LOW XP] %s", note);
                }
            }
        }
        ImGui::End();
    }

    void DrawLeagueRewardHud() {
        if (!m_s.ShowLeagueHud || (m_isEndgame && m_s.AutoHideCampaignInEndgame)) return;
        const ZoneExpHint* hint = FindZoneExpHint(m_areaName);
        const bool hasReward = (hint && hint->LeagueReward && hint->LeagueReward[0]);
        const bool hasBonus  = (!m_isTownOrHideout && hint && hint->BonusNote && hint->BonusNote[0]);
        const bool isGreatXp = (!m_isTownOrHideout && hint && hint->Quality > 0);
        const QuestDropInfo* qDrop = m_isTownOrHideout ? nullptr : FindQuestDrop(m_areaName);
        if (qDrop && !m_questDropCollected) {
            const auto now = std::chrono::steady_clock::now();
            if (m_lastQuestDropCheck.time_since_epoch().count() == 0 ||
                (now - m_lastQuestDropCheck) >= std::chrono::seconds(1)) {
                m_lastQuestDropCheck = now;
                const auto items = ctx()->Inventory.GetItems(1);
                for (const auto& it : items) {
                    if (ZonePath::WildcardMatch(it.BaseTypeName, qDrop->MatchName) ||
                        ZonePath::WildcardMatch(it.Path, qDrop->MatchPath)) {
                        m_questDropCollected = true;
                        break;
                    }
                }
            }
        }
        const bool hasQuestDrop = (qDrop != nullptr && !m_questDropCollected);
        const bool hasTownVendor = (m_isTownOrHideout && m_playerLevel >= 2 &&
                                    m_playerLevel > m_lastVendorCheckedLevel);
        bool isMajorCraftBp = false;
        std::string vendorNote;
        if (hasTownVendor) {
            if (m_playerLevel == 5 || m_playerLevel == 6) {
                vendorNote = "Vendor: Lv5 Weapon (Trans/Aug, save Regals)";
            } else if (m_playerLevel == 10 || m_playerLevel == 11) {
                vendorNote = "Vendor: Lv11 Weapon + Renly Storm Rune";
            } else if (m_playerLevel == 16 || m_playerLevel == 17) {
                isMajorCraftBp = true;
                vendorNote = "Craft Lv16 Weapon: 3-prefix + Storm Rune";
            } else if (m_playerLevel == 33 || m_playerLevel == 34) {
                isMajorCraftBp = true;
                vendorNote = "Craft Lv33 Weapon: 3-prefix (NO Lesser Ess)";
            } else if (m_playerLevel == 46 || m_playerLevel == 47) {
                isMajorCraftBp = true;
                vendorNote = "Craft Lv46 Weapon: Ruhaki + Greater Rune";
            } else {
                vendorNote = "Vendor: Fresh stock (Lv " + std::to_string(m_playerLevel) + ")";
            }
        }
        // Flask upgrade reminder in town: tiers Lv 4, 10, 16, 23, 30, 40, 50, 60
        // OR first entry into a new Act's town (vendors stock next-tier flasks even if under-level).
        std::string flaskNote;
        if (m_isTownOrHideout && m_playerLevel > 0) {
            const int curAct = TownActNumber(m_areaName);
            const int curTier = FlaskTierForLevel(m_playerLevel);
            const int newActTier = (curAct > m_lastFlaskAct) ? FlaskTierForAct(curAct) : 0;
            if (curTier > m_lastFlaskTier) {
                flaskNote = std::string("Flask: ") + FlaskNameForTier(curTier) + " (Lv" + std::to_string(curTier) + ")";
            } else if (newActTier > 0) {
                flaskNote = std::string("New Act Flask: ") + FlaskNameForTier(newActTier) + " (Lv" + std::to_string(newActTier) + ")";
            }
        }
        const bool hasFlaskNote = !flaskNote.empty();

        std::string townTurnIn;
        std::string townNext;
        if (m_isTownOrHideout && m_guide.Loaded()) {
            const int activeIdx = (m_manualZoneIdx >= 0) ? m_manualZoneIdx : m_guideZoneIdx;
            if (activeIdx >= 0 && activeIdx < static_cast<int>(m_guide.Zones().size())) {
                for (const auto& s : m_guide.Zones()[static_cast<size_t>(activeIdx)].Steps) {
                    const CampaignCategory cat = m_guide.ClassifyStep(s);
                    if (cat == CampaignCategory::NextZone && townNext.empty()) {
                        townNext = s.Text;
                    } else if (cat == CampaignCategory::RequiredObjective && townTurnIn.empty()) {
                        townTurnIn = s.Text;
                    }
                }
            }
        }
        const bool hasTownDir = !townTurnIn.empty() || !townNext.empty();
        const int lvDeficit = (!m_isTownOrHideout && m_playerLevel > 0 && hint && hint->RecLevel > 0 &&
                               m_playerLevel < hint->RecLevel)
            ? (hint->RecLevel - m_playerLevel)
            : 0;
        const bool showAlert = hasReward || hasBonus || isGreatXp || (lvDeficit > 0) || hasTownVendor || hasQuestDrop || hasTownDir || hasFlaskNote;
        const bool interactive = !m_s.LockLevelingHud || ctx()->Game.IsMenuVisible();
        // Auto-hide during gameplay when no league reward and on-level;
        // always show while unlocked/menu open so user can drag & resize it anywhere.
        if (!showAlert && !interactive) return;

        if (!m_s.LockLevelingHud) {
            ctx()->Overlay.SetWantsOverlayInput(true);
        }

        ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoTitleBar |
                                 ImGuiWindowFlags_NoSavedSettings;
        if (!interactive) {
            flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove;
        }

        ImGui::SetNextWindowPos(ImVec2(m_s.LeagueHudPosX, m_s.LeagueHudPosY), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(m_s.LevelingHudAlpha);

        const bool hiVal = (hasReward && hint->HighValueLeague) || isMajorCraftBp || hasQuestDrop || hasFlaskNote;
        const ImVec4 borderCol = (lvDeficit >= 2)
            ? ImVec4(1.00f, 0.25f, 0.25f, 0.95f)
            : (hiVal ? ImVec4(1.00f, 0.80f, 0.15f, 0.95f)
                     : ((lvDeficit == 1) ? ImVec4(1.00f, 0.62f, 0.15f, 0.95f)
                                         : ImVec4(0.30f, 0.85f, 1.00f, 0.85f)));
        ImGui::PushStyleColor(ImGuiCol_Border, borderCol);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, (lvDeficit >= 2 || hiVal) ? 2.5f : 1.5f);

        if (ImGui::Begin("##ZonePathLeagueHud", nullptr, flags)) {
            if (interactive) {
                const ImVec2 pos = ImGui::GetWindowPos();
                if (std::abs(pos.x - m_s.LeagueHudPosX) > 1.f || std::abs(pos.y - m_s.LeagueHudPosY) > 1.f) {
                    m_s.LeagueHudPosX = pos.x;
                    m_s.LeagueHudPosY = pos.y;
                }
            }

            ImGui::SetWindowFontScale(m_s.LeagueHudScale);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 340.f * m_s.LeagueHudScale);
            auto bullet = [](const ImVec4& col, const std::string& msg) {
                ImGui::PushStyleColor(ImGuiCol_Text, col);
                ImGui::TextWrapped("> %s", msg.c_str());
                ImGui::PopStyleColor();
            };

            if (showAlert) {
                if (hasReward) {
                    const ImVec4 rCol = hint->HighValueLeague
                        ? ImVec4(1.00f, 0.84f, 0.15f, 1.00f)
                        : ImVec4(0.45f, 0.92f, 1.00f, 1.00f);
                    bullet(rCol, std::string("League: ") + hint->LeagueReward);
                }
                if (hasBonus) {
                    bullet(ImVec4(0.55f, 0.95f, 0.45f, 1.00f), std::string("Bonus: ") + hint->BonusNote);
                }
                if (hasQuestDrop) {
                    bullet(ImVec4(1.00f, 0.90f, 0.20f, 1.00f), std::string("Drop: ") + qDrop->Note);
                }
                if (lvDeficit > 0) {
                    const ImVec4 wCol = (lvDeficit >= 2)
                        ? ImVec4(1.00f, 0.30f, 0.30f, 1.00f)
                        : ImVec4(1.00f, 0.68f, 0.20f, 1.00f);
                    const std::string warn = (lvDeficit >= 2 ? "Underleveled: Lv " : "Low Lv: ") +
                        std::to_string(m_playerLevel) + " / " + std::to_string(hint->RecLevel);
                    bullet(wCol, warn);
                }
                if (isGreatXp) {
                    const std::string xpNote = (hint->Note && hint->Note[0])
                        ? (std::string("Great XP: ") + hint->Note)
                        : std::string("Great XP: Clear packs");
                    bullet(ImVec4(0.35f, 0.92f, 0.80f, 0.95f), xpNote);
                }
                if (!townTurnIn.empty()) {
                    bullet(ImVec4(1.00f, 0.88f, 0.20f, 1.00f), "Turn in: " + townTurnIn);
                }
                if (!townNext.empty()) {
                    bullet(ImVec4(0.15f, 0.92f, 1.00f, 1.00f), "Next: " + townNext);
                }
                if (hasFlaskNote) {
                    bullet(ImVec4(1.00f, 0.55f, 0.85f, 1.00f), flaskNote);
                }
                if (hasTownVendor) {
                    const ImVec4 vCol = isMajorCraftBp
                        ? ImVec4(1.00f, 0.84f, 0.15f, 1.00f)
                        : ImVec4(0.35f, 0.92f, 0.80f, 0.95f);
                    bullet(vCol, vendorNote);
                }
            } else {
                ImGui::TextDisabled("> Alert HUD (Drag to move)");
            }
            ImGui::PopTextWrapPos();
            ImGui::SetWindowFontScale(1.0f);
        }
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }

    static int FlaskTierForLevel(int lv) {
        static constexpr int kTiers[] = { 60, 50, 40, 30, 23, 16, 10, 4 };
        for (int t : kTiers) if (lv >= t) return t;
        return 0;
    }

    static int TownActNumber(const std::string& area) {
        if (area == "G1_town") return 1;
        if (area == "G2_town") return 2;
        if (area == "G3_town") return 3;
        if (area == "G4_town") return 4;
        return 0;
    }

    static int FlaskTierForAct(int act) {
        if (act == 2) return 16;
        if (act == 3) return 30;
        if (act == 4) return 40;
        return 0;
    }

    static const char* FlaskNameForTier(int tier) {
        switch (tier) {
            case 4:  return "Medium Flask";
            case 10: return "Greater Flask";
            case 16: return "Grand Flask";
            case 23: return "Giant Flask";
            case 30: return "Colossal Flask";
            case 40: return "Gargantuan Flask";
            case 50: return "Transcendent Flask";
            case 60: return "Ultimate Flask";
            default: return "Flask";
        }
    }

    struct QuestDropInfo {
        const char* AreaId;
        const char* Note;
        const char* MatchName;
        const char* MatchPath;
    };

    static const QuestDropInfo* FindQuestDrop(const std::string& areaId) {
        static constexpr QuestDropInfo kDrops[] = {
            { "G2_5_2", "Kill Hyenas -> Sun Clan Relic (+1 Charm Slot)",        "*Sun Clan Relic*",    "*SunClan*" },
            { "G2_4_1", "Kill Serpents -> Kabala Clan Relic (+1 Charm Slot)",   "*Kabala*",            "*Kabala*" },
            { "G3_14",  "Kill Vaal Goliaths -> Sacrificial Heart (+2 Pts)",     "*Sacrificial Heart*", "*SacrificialHeart*" },
            { "G4_5_1", "Kill Necromancers -> Chapel Key (NO CP-reset!)",       "*Chapel Key*",        "*ChapelKey*" },
        };
        for (const auto& d : kDrops) {
            if (areaId == d.AreaId) return &d;
        }
        return nullptr;
    }

    struct ZoneExpHint {
        const char* AreaId;
        int         RecLevel;        // Recommended entry level
        int8_t      Quality;         // +1 = Great XP, -1 = Low XP skip, 0 = Normal
        const char* Note;
        const char* LeagueReward;    // League mechanic reward in this zone (Mobalytics)
        bool        HighValueLeague; // Gold highlight for high-value rewards
        const char* BonusNote = "";  // Guaranteed optional Jeweller's / Artificer's / Essence
    };

    static const ZoneExpHint* FindZoneExpHint(const std::string& areaId) {
        static constexpr ZoneExpHint kHints[] = {
            // Act 1 (Mobalytics Campaign League Mechanic Reward Cheat Sheet)
            { "G1_1",    1, -1, "Skip mobs -> Red Vale",          "",                            false },
            { "G1_2",    1, -1, "Skip mobs -> Red Vale",          "",                            false },
            { "G1_4",    2, -1, "Skip mobs -> Red Vale",          "",                            false },
            { "G1_5",    2,  1, "Clear packs",                    "Uncut Skill Gem (Lv2)",       true  },
            { "G1_6",    4,  0, "",                               "Uncut Skill Gem (Lv3)",       true  },
            { "G1_7",    5,  1, "Clear packs",                    "Regal Orb",                   false },
            { "G1_9",    6,  1, "Clear packs",                    "",                            false },
            { "G1_8",    7,  0, "",                               "Lesser Rune",                 false },
            { "G1_11",   7,  1, "Clear packs",                    "Exalted Orb",                 false },
            { "G1_12",   8,  0, "",                               "Uncut Support Gem",           false },
            { "G1_13_1", 9,  0, "",                               "Uncut Skill Gem (Lv4)",       true  },
            { "G1_13_2", 10, 0, "",                               "Artificer's Orb",             true,  "Artificer's + Blank Rune (Smithy chest)" },
            { "G1_14",   11, 1, "Magic pack by Gallows support",  "Uncut Skill Gem (Lv5)",       false },
            { "G1_15",   12, 0, "",                               "Orb of Alchemy",              false },
            // Act 2 (Mobalytics)
            { "G2_1",    13, 0, "",                               "Exalted Orb",                 false },
            { "G2_10_1", 14, 0, "",                               "Uncut Spirit Gem (Lv5)",      true,  "Artificer's Orb (War Cache)" },
            { "G2_10_2", 15, 0, "",                               "Uncut Support Gem (Lv2)",     true,  "Essence of Insulation (guaranteed)" },
            { "G2_2",    16, 0, "",                               "Artificer's Orb",             true  },
            { "G2_3",    17, 0, "",                               "Exalted Orb",                 false },
            { "G2_5_1",  18, 0, "",                               "Regal Orb",                   false },
            { "G2_5_2",  19, 0, "",                               "Exalted Orb",                 false },
            { "G2_4_1",  19, 0, "",                               "Gemcutter's Prism (GCP)",     true  },
            { "G2_4_2",  20, 0, "",                               "Orb of Alchemy",              false },
            { "G2_4_3",  21, 1, "Guaranteed magic packs on bridges", "Lesser Jeweller's Orb",    true,  "Lesser Jeweller's Orb (4L)" },
            { "G2_6",    22, 0, "",                               "Unique Item",                 true,  "Essence of Enhancement (1 canyon)" },
            { "G2_7",    23, 0, "",                               "",                            false },
            { "G2_8",    24, 1, "Clear packs",                    "Lesser Rune",                 false, "Artificer's Orb (side-path near start)" },
            { "G2_9_1",  25, 0, "",                               "",                            false },
            { "G2_9_2",  25, 1, "Clear packs",                    "Gemcutter's Prism (GCP)",     true  },
            { "G2_11",   26, 1, "Aim Lv28-29 for Act 3",          "",                            false },
            { "G2_12",   26, 1, "Aim Lv28-29 for Act 3",          "",                            false },
            // Act 3 (Mobalytics — enter Act 3 at 28.5+ / reach 29 in Sandswept Marsh)
            { "G3_1",    29, 0, "",                               "Uncut Support Gem (Lv3)",     true,  "Lesser Jeweller's Orb (Azak Camp)" },
            { "G3_3",    29, 0, "",                               "Orb of Alchemy",              false },
            { "G3_4",    29, 0, "",                               "",                            false },
            { "G3_2_1",  30, 0, "",                               "Exalted Orb",                 false },
            { "G3_5",    32, 0, "",                               "Uncut Skill Gem (Lv9)",       true,  "Aim Lv 32 before Jiquani's (+5 XP cap)" },
            { "G3_6_1",  32, 0, "",                               "Artificer's Orb",             true  },
            { "G3_2_2",  33, 0, "",                               "Uncut Spirit Gem (Lv10)",     true  },
            { "G3_7",    34, 1, "CP-reset farm pyre area if behind", "Rune",                     false },
            { "G3_8",    35, 0, "",                               "",                            false },
            { "G3_9",    36, 0, "",                               "Unique Item",                 true  },
            { "G3_11",   37, 0, "",                               "Vaal Orb",                    false },
            { "G3_12",   38, 0, "",                               "Uncut Spirit Gem (Lv11)",     true  },
            { "G3_16",   39, 0, "",                               "Uncut Skill Gem (Lv11)",      true  },
            { "G3_17",   40, 0, "",                               "Vaal Orb",                    false },
            // Act 4 (Mobalytics exact)
            { "G4_2_1",  40, 0, "",                               "Exalted Orb",                 false },
            { "G4_2_2",  40, 0, "",                               "Orb of Alchemy",              false },
            { "G4_1_1",  41, 1, "Clear packs",                    "Gemcutter's Prism (GCP)",     true,  "Jeweller's Orb (Delve Site CP)" },
            { "G4_1_2",  41, 0, "",                               "Uncut Support Gem (Lv4)",     true  },
            { "G4_3_1",  42, 0, "",                               "Artificer's Orb",             true  },
            { "G4_3_2",  42, 0, "",                               "Magic Charm",                 false },
            { "G4_5_1",  42, 0, "",                               "Exalted Orb",                 false },
            { "G4_5_2",  42, 0, "",                               "Rune",                        false },
            { "G4_7",    43, 0, "",                               "Uncut Support Gem (Lv4)",     true  },
            { "G4_4_1",  44, 0, "",                               "Chaos Orb",                   true  },
            { "G4_4_2",  44, 0, "",                               "",                            false },
            { "G4_8b",   46, 0, "",                               "Uncut Skill Gem (Lv12)",      true  },
            { "G4_10",   46, 1, "Clear packs",                    "Rare Amulet",                 false },
            { "G4_11_1b",47, 0, "",                               "Greater Jeweller's Orb (5L)", true  },
            { "G4_11_2", 47, 0, "",                               "Uncut Spirit Gem (Lv12)",     true  },
        };
        for (const auto& h : kHints) {
            if (areaId == h.AreaId) return &h;
        }
        return nullptr;
    }

    static std::string FormatDuration(double totalSec, bool includeHours) {
        const int secs = (totalSec > 0.0) ? static_cast<int>(totalSec) : 0;
        const int h = secs / 3600;
        const int m = (secs % 3600) / 60;
        const int s = secs % 60;
        char buf[32]{};
        if (includeHours || h > 0) {
            std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", h, m, s);
        } else {
            std::snprintf(buf, sizeof(buf), "%02d:%02d", m, s);
        }
        return buf;
    }

    void ResetTimerState() {
        m_timerRunning     = true;
        m_timerFocusPaused = false;
        m_timerTotalSec    = 0.0;
        m_timerActSec      = 0.0;
        m_timerZoneSec     = 0.0;
        m_timerAct         = 0;
        m_lastVendorCheckedLevel = 0;
        m_lastFlaskTier    = 0;
        m_lastFlaskAct     = 0;
        for (double& s : m_actSplits) s = 0.0;
        m_timerLastTick = std::chrono::steady_clock::now();
    }

    std::filesystem::path TimerPath() const {
        if (!m_charKey.empty()) {
            return DirectoryPath() / "config" / "chars" / m_charKey / "timer.txt";
        }
        return DirectoryPath() / "config" / "speedrun_timer.txt";
    }

    void LoadTimerState() {
        ResetTimerState();
        const std::filesystem::path p = TimerPath();
        std::ifstream in(p);
        if (!in.is_open()) return;
        std::string key;
        while (in >> key) {
            if (key == "RUNNING") { int v = 0; in >> v; m_timerRunning = (v != 0); }
            else if (key == "TOTAL") { in >> m_timerTotalSec; }
            else if (key == "ACT_SEC") { in >> m_timerActSec; }
            else if (key == "ZONE_SEC") { in >> m_timerZoneSec; }
            else if (key == "ACT") { in >> m_timerAct; }
            else if (key == "SPLIT1") { in >> m_actSplits[0]; }
            else if (key == "SPLIT2") { in >> m_actSplits[1]; }
            else if (key == "SPLIT3") { in >> m_actSplits[2]; }
            else if (key == "SPLIT4") { in >> m_actSplits[3]; }
            else if (key == "VENDOR_LV") { in >> m_lastVendorCheckedLevel; }
            else if (key == "FLASK_TIER") { in >> m_lastFlaskTier; }
            else if (key == "FLASK_ACT") { in >> m_lastFlaskAct; }
        }
        m_timerLastTick = std::chrono::steady_clock::now();
        m_timerLastSave = m_timerLastTick;
    }

    void SaveTimerState() const {
        const std::filesystem::path p = TimerPath();
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
        std::ofstream out(p);
        if (!out.is_open()) return;
        out << "RUNNING "  << (m_timerRunning ? 1 : 0) << "\n"
            << "TOTAL "    << m_timerTotalSec << "\n"
            << "ACT_SEC "  << m_timerActSec   << "\n"
            << "ZONE_SEC " << m_timerZoneSec  << "\n"
            << "ACT "      << m_timerAct      << "\n"
            << "SPLIT1 "   << m_actSplits[0]  << "\n"
            << "SPLIT2 "   << m_actSplits[1]  << "\n"
            << "SPLIT3 "   << m_actSplits[2]  << "\n"
            << "SPLIT4 "    << m_actSplits[3]  << "\n"
            << "VENDOR_LV "  << m_lastVendorCheckedLevel << "\n"
            << "FLASK_TIER " << m_lastFlaskTier << "\n"
            << "FLASK_ACT "  << m_lastFlaskAct << "\n";
    }

    void OnTimerAreaChanged() {
        m_timerZoneSec = 0.0;
        if (m_areaName == "G1_1" && m_timerTotalSec == 0.0) {
            m_timerRunning = true;
            m_timerLastTick = std::chrono::steady_clock::now();
        }
        if (m_guideZoneIdx >= 0 && m_guideZoneIdx < static_cast<int>(m_guide.Zones().size())) {
            const int newAct = m_guide.Zones()[static_cast<size_t>(m_guideZoneIdx)].Act;
            if (newAct >= 1 && newAct <= 4) {
                if (m_timerAct >= 1 && m_timerAct <= 4 && newAct > m_timerAct) {
                    m_actSplits[m_timerAct - 1] = m_timerTotalSec;
                    m_timerActSec = 0.0;
                }
                m_timerAct = newAct;
            }
        }
        SaveTimerState();
    }

    void TickSpeedrunTimer() {
        const auto now = std::chrono::steady_clock::now();
        if (m_timerLastTick.time_since_epoch().count() == 0) {
            m_timerLastTick = now;
            m_timerLastSave = now;
            return;
        }
        const double dt = std::chrono::duration<double>(now - m_timerLastTick).count();
        m_timerLastTick = now;

        const HWND gameHwnd = ctx()->Game.GetGameWindow();
        const HWND fg = GetForegroundWindow();
        const bool focused = (!gameHwnd) || (fg == gameHwnd) || (GetAncestor(fg, GA_ROOT) == gameHwnd);
        m_timerFocusPaused = m_s.PauseTimerOutOfFocus && !focused;

        if (m_timerRunning && !m_timerFocusPaused && dt > 0.0 && dt < 2.0) {
            m_timerTotalSec += dt;
            m_timerActSec   += dt;
            m_timerZoneSec  += dt;
            if ((now - m_timerLastSave) >= std::chrono::seconds(10)) {
                m_timerLastSave = now;
                SaveTimerState();
            }
        }
    }

    struct RuneshapePos {
        float GridX = 0.f;
        float GridY = 0.f;
        float TerrainZ = 0.f;
    };

    struct RuneshapeEntry {
        PluginSDK::Runeshape Device;
        std::vector<PluginSDK::RuneshapeReward> Rewards;   // dearest first
        std::vector<int> Gold;   // slots with a gold border, whose runes carry on
        float BestChaos = 0.f;
        int   Number = 0;   // the same in the list and on the maps
    };

    struct IconPath {
        std::string Path;
        std::chrono::steady_clock::time_point AskAt{};
    };

    // A picture read from disk; one that could not be read is tried again later, as the program
    // may still be downloading it.
    struct IconSlot {
        ID3D11ShaderResourceView* View = nullptr;
        std::chrono::steady_clock::time_point RetryAt{};
    };

    std::string FormatRuneshapePrice(float chaos, const PluginSDK::PriceRates& rates) const {
        if (chaos <= 0.f) return "-";
        const float div = (rates.divineInChaos > 0.f) ? (chaos / rates.divineInChaos) : 0.f;
        const float ex  = (rates.exaltedInChaos > 0.f) ? (chaos / rates.exaltedInChaos) : 0.f;
        char buf[32]{};
        if (m_s.RuneshapeCurrency == 1 && div > 0.f) {
            std::snprintf(buf, sizeof(buf), div < 0.01f ? "%.3fd" : "%.2fd", div);
        } else if (m_s.RuneshapeCurrency == 2 && ex > 0.f) {
            std::snprintf(buf, sizeof(buf), ex >= 10.f ? "%.0fe" : "%.1fe", ex);
        } else if (m_s.RuneshapeCurrency == 3) {
            std::snprintf(buf, sizeof(buf), "%.1fc", chaos);
        } else {
            if (div >= 0.5f) std::snprintf(buf, sizeof(buf), "%.1fd", div);
            else if (ex > 0.f) std::snprintf(buf, sizeof(buf), ex >= 10.f ? "%.0fe" : "%.1fe", ex);
            else std::snprintf(buf, sizeof(buf), "%.1fc", chaos);
        }
        return buf;
    }

    // The Expedition rune devices with their rewards and places, dearest first. Four reads a second
    // are enough: a device stands still and its rewards seldom change.
    void RefreshRuneshapes(bool areaChanged) {
        if (areaChanged) {
            m_runeshapes.clear();
            m_runeshapePos.clear();
            m_runeshapeOffers.clear();
            m_runeshapePicks.clear();
            m_runeshapeListed.clear();
            m_inscribed.clear();
            m_goldSlots.clear();
            m_remnantsRecorded.clear();
            m_remnantModsAt = {};
            m_promisedSlots = 0;
            m_leastSlots = 0;
            m_listNamed.clear();
            m_pickCheck = {};
            m_toggledRuneshapes.clear();
            ClearExpedition();
        }
        const bool wanted = m_s.ShowRuneshapeHud || m_s.ShowRuneshapeMapTags || m_s.ShowRuneshapeMinimap ||
                            m_s.ShowExpeditionPlanner;
        if (!wanted || m_isTownOrHideout) {
            m_runeshapes.clear();
            return;
        }
        LoadRecipesOnce();
        const auto now = std::chrono::steady_clock::now();
        if (!areaChanged && now - m_lastRuneshapeScan < std::chrono::milliseconds(250)) return;
        m_lastRuneshapeScan = now;

        // The advice names a row, and the rows are about to move.
        std::unordered_map<uint64_t, RewardPick> advised;
        for (const auto& rs : m_runeshapes) {
            const auto advice = m_expAdvice.find(rs.Device.entityId);
            if (advice == m_expAdvice.end() || advice->second.Reward < 0 || advice->second.Reward >= static_cast<int>(rs.Rewards.size())) continue;
            const auto& reward = rs.Rewards[advice->second.Reward];
            advised[rs.Device.entityId] = { RuneshapeLabel(reward), reward.propagatingRunes };
        }
        m_runeshapes.clear();
        auto devs = ctx()->Runeshape.Runeshapes();
        if (devs.empty()) return;
        m_runeshapes.reserve(devs.size());
        for (auto& d : devs) {
            RuneshapeEntry entry;
            entry.Device = std::move(d);
            auto rewards = ctx()->Runeshape.Rewards(entry.Device.entityId);
            entry.Gold = GoldOf(entry.Device);
            SetGold(entry.Device, entry.Gold, rewards);
            entry.Rewards = RememberOffer(entry.Device, std::move(rewards));
            std::stable_sort(entry.Rewards.begin(), entry.Rewards.end(),
                             [](const PluginSDK::RuneshapeReward& a, const PluginSDK::RuneshapeReward& b) {
                                 return a.totalChaos > b.totalChaos;
                             });
            if (!entry.Rewards.empty()) entry.BestChaos = entry.Rewards.front().totalChaos;
            m_runeshapes.push_back(std::move(entry));
        }
        std::sort(m_runeshapes.begin(), m_runeshapes.end(),
                  [](const RuneshapeEntry& a, const RuneshapeEntry& b) {
                      if (a.BestChaos != b.BestChaos) return a.BestChaos > b.BestChaos;
                      return a.Device.entityId < b.Device.entityId;
                  });
        for (size_t i = 0; i < m_runeshapes.size(); ++i) m_runeshapes[i].Number = static_cast<int>(i) + 1;
        KeepAdvice(advised);
        LocateRuneshapes();
        ReadInscriptions();
        RecordRemnants();
    }

    // The reward chosen at a Remnant. By name, as the rows move with the prices.
    struct RewardPick {
        std::string Label;
        std::string Runes;
    };

    // Points the advice at the same rewards as before, by name. One that is no longer offered, as after
    // a reroll, makes way for the best of the new ones at once: the route may still be worked out.
    void KeepAdvice(const std::unordered_map<uint64_t, RewardPick>& advised) {
        const float divine = ctx()->Prices.GetRates().divineInChaos;
        for (const auto& rs : m_runeshapes) {
            const auto advice = m_expAdvice.find(rs.Device.entityId);
            if (advice == m_expAdvice.end()) continue;
            const auto was = advised.find(rs.Device.entityId);
            const int row = was == advised.end() ? -1 : FindReward(rs, was->second.Label, was->second.Runes);
            if (row >= 0) {
                advice->second.Reward = row;
                continue;
            }
            const bool onRoute = advice->second.OnRoute;
            advice->second = AdviseReward(rs, advice->second.Carried, advice->second.Reach, divine, ListedRewards(rs));
            advice->second.OnRoute = onRoute;
        }
    }

    static int FindReward(const RuneshapeEntry& rs, const std::string& label, const std::string& runes) {
        for (size_t i = 0; i < rs.Rewards.size(); ++i) {
            if (RuneshapeLabel(rs.Rewards[i]) == label && rs.Rewards[i].propagatingRunes == runes) return static_cast<int>(i);
        }
        // The gold border has moved since.
        for (size_t i = 0; i < rs.Rewards.size(); ++i) {
            if (RuneshapeLabel(rs.Rewards[i]) == label) return static_cast<int>(i);
        }
        return -1;
    }

    // The slots with a gold border. A reroll moves them, and the program can go on naming the old ones: so
    // what the game holds goes first, once it was seen to say the same as the program without a reroll.
    std::vector<int> GoldOf(const PluginSDK::Runeshape& device) const {
        const auto it = m_goldSlots.find(device.entityId);
        return it != m_goldSlots.end() && m_goldAgrees && !it->second.empty() ? it->second : device.propagatingSlots;
    }

    // Names the runes in those slots at every reward whose combination is known.
    void SetGold(const PluginSDK::Runeshape& device, const std::vector<int>& gold, std::vector<PluginSDK::RuneshapeReward>& rewards) const {
        if (gold.empty() || !m_goldAgrees) return;
        const bool moved = !std::is_permutation(gold.begin(), gold.end(), device.propagatingSlots.begin(), device.propagatingSlots.end());
        const auto inscribed = m_inscribed.find(device.entityId);
        for (auto& reward : rewards) {
            ExpRecipes::Offer offer;
            offer.Name = reward.name;
            offer.Count = reward.count;
            offer.Size = reward.recipeSize;
            offer.Anchor = device.anchorRuneIdx;
            offer.AnchorPos = device.anchorPos;
            std::vector<int> slots;
            // The same reward can have two combinations of one size: the program's own gold tells them apart.
            if (!moved) offer.Golden = ExpPlan::RuneMask(reward.propagatingRunes);
            if (inscribed != m_inscribed.end() && inscribed->second.Known && inscribed->second.Reward.Label == RuneshapeLabel(reward) &&
                static_cast<int>(inscribed->second.Runes.size()) == reward.recipeSize) {
                slots = inscribed->second.Runes;
            } else {
                ExpRecipes::RunesOf(m_expRunesOfRewards, offer, &slots);
            }
            std::string names;
            int count = 0;
            bool rare = false, known = !slots.empty();
            for (const int slot : gold) {
                if (slot < 0 || slot >= static_cast<int>(slots.size())) continue;   // a smaller combination
                const int rune = slots[slot];
                if (rune < 0) known = false;
                if (!known) break;
                names += (count++ ? ", " : "") + std::string(ExpPlan::kRunes[rune]);
                rare |= rune >= 23 && rune <= 32;
            }
            if (!known && !moved) continue;
            if (!known) names.clear(), count = 0, rare = false;   // better none than the old one
            reward.propagatingRunes = names;
            reward.propagatingCount = count;
            reward.propagatingHasRare = rare;
        }
    }

    // Reads them: a list of one or two numbers. Without a reroll the program's own must be the same.
    void ReadGold(const RuneshapeEntry& rs, uintptr_t station, bool rerolled) {
        const auto& mem = ctx()->Memory;
        uintptr_t list[2]{};
        int32_t slots[4]{};
        if (!mem.Read(station + 0x40, list, sizeof(list)) || list[1] <= list[0] || list[1] - list[0] > sizeof(slots) || (list[1] - list[0]) % 4) return;
        const size_t count = (list[1] - list[0]) / 4;
        if (!mem.Read(list[0], slots, count * 4)) return;
        std::vector<int> gold(slots, slots + count);
        if (std::any_of(gold.begin(), gold.end(), [&](int s) { return s < 0 || s >= rs.Device.holeCount; })) return;
        auto same = rs.Device.propagatingSlots;
        auto sorted = gold;
        std::sort(same.begin(), same.end());
        std::sort(sorted.begin(), sorted.end());
        if (!rerolled && !same.empty() && m_goldAgrees != (same == sorted)) {
            m_goldAgrees = same == sorted;
            LogExpedition("gold slots id=" + std::to_string(rs.Device.entityId) + (m_goldAgrees ? " agree:" : " DIFFER:") + GoldText(rs.Device, gold));
        }
        std::vector<int>& kept = m_goldSlots[rs.Device.entityId];
        if (rerolled && kept != gold) LogExpedition("gold slots id=" + std::to_string(rs.Device.entityId) + " after the reroll:" + GoldText(rs.Device, gold));
        kept = std::move(gold);
    }

    static std::string GoldText(const PluginSDK::Runeshape& device, const std::vector<int>& gold) {
        std::string text = " game ";
        for (const int s : gold) text += std::to_string(s) + ".";
        text += " program ";
        for (const int s : device.propagatingSlots) text += std::to_string(s) + ".";
        return text;
    }

    // What was inscribed at a Remnant, as the game holds it. Liquid Verisium does not only give other
    // runes: it inscribes a reward of its own choice at once, so there is nothing left to pick or suggest.
    struct Inscription {
        bool       Rerolled = false;
        uintptr_t  Row = 0;        // of the game's table of combinations
        bool       Known = false;
        int        Tries = 0;
        RewardPick Reward;
        std::vector<int> Runes;    // in order
    };

    // The rewards of the Remnants that have been inscribed, by the player or by a reroll.
    void ReadInscriptions() {
        const auto& mem = ctx()->Memory;
        for (const auto& e : ctx()->Game.GetSnapshot(PluginSDK::EntityType::ExpeditionMarker).Entities) {
            if (!e.IsValid || !e.Components.HasStateMachine()) continue;
            const auto rs = std::find_if(m_runeshapes.begin(), m_runeshapes.end(),
                                         [&](const RuneshapeEntry& r) { return r.Device.entityId == static_cast<uint64_t>(e.Id); });
            if (rs == m_runeshapes.end() || rs->Device.completed) continue;
            Inscription& now = m_inscribed[rs->Device.entityId];
            if (!now.Rerolled) {
                for (const auto& [name, value] : ReadNamedStates(e)) now.Rerolled |= name == "is_rerolled" && value == 1;
                if (now.Rerolled) {
                    m_runeshapePicks.erase(rs->Device.entityId);   // a click before it no longer counts
                    now.Known = false;
                    now.Row = 0;
                }
            }
            const uintptr_t station = StationOf(e.Address, e.Components.StateMachine);
            if (station) ReadGold(*rs, station, now.Rerolled);
            uintptr_t rune[2]{}, row = 0;
            if (!station || !mem.Read(station + 0x28, rune, sizeof(rune)) || !mem.Read(station + 0x60, &row, sizeof(row)) || row < 0x10000) continue;
            if (row != now.Row) {
                now.Row = row;
                now.Known = false;
                now.Tries = 0;
            }
            // The rewards here can be a moment behind the game.
            if (now.Known && FindReward(*rs, now.Reward.Label, now.Reward.Runes) < 0) {
                now.Known = false;
                now.Tries = 0;
            }
            if (now.Known || now.Tries >= 40) continue;
            ++now.Tries;
            const std::vector<int> runes = ExpRecipes::InscribedRunes(
                [&](uintptr_t at, void* to, size_t size) { return mem.Read(at, to, size); },
                row, rune[0], rune[1], rs->Device.anchorRuneIdx, rs->Device.anchorPos);
            const int reward = RewardWithRunes(*rs, runes);
            if (reward >= 0) {
                now.Known = true;
                now.Runes = runes;
                now.Reward = { RuneshapeLabel(rs->Rewards[reward]), rs->Rewards[reward].propagatingRunes };
            }
            if (!now.Known && now.Tries < 40) continue;
            std::string text = std::string(now.Rerolled ? "rerolled to" : "inscribed") + " id=" + std::to_string(rs->Device.entityId) + " " +
                               (now.Known ? now.Reward.Label : std::string("unknown")) + " runes=";
            for (const int r : runes) text += std::to_string(r) + ".";
            const auto click = m_runeshapePicks.find(rs->Device.entityId);
            if (click != m_runeshapePicks.end()) text += " clicked=" + click->second.Label;
            LogExpedition(text);
            if (!now.Known) RecordRemnant(rs->Device, text);
        }
    }

    // The reward of this combination, -1 when none or more than one fits.
    int RewardWithRunes(const RuneshapeEntry& rs, const std::vector<int>& runes) const {
        int found = -1;
        for (size_t i = 0; i < rs.Rewards.size() && !runes.empty(); ++i) {
            const auto& reward = rs.Rewards[i];
            if (reward.recipeSize > 0 && reward.recipeSize != static_cast<int>(runes.size())) continue;
            const std::string name = ExpRecipes::Lower(reward.name);
            const bool same = std::any_of(m_expRunesOfRewards.begin(), m_expRunesOfRewards.end(), [&](const ExpRecipes::Recipe& r) {
                return r.Runes == runes && ExpRecipes::Gives(r, name, reward.count);
            });
            if (!same) continue;
            if (found >= 0) return -1;
            found = static_cast<int>(i);
        }
        return found;
    }

    bool Rerolled(const RuneshapeEntry& rs) const {
        const auto it = m_inscribed.find(rs.Device.entityId);
        return it != m_inscribed.end() && it->second.Rerolled;
    }

    // Row of the reward chosen there, -1 while none is known to be.
    int PickedReward(const RuneshapeEntry& rs) const {
        if (const auto it = m_inscribed.find(rs.Device.entityId); it != m_inscribed.end()) {
            if (it->second.Known) {
                if (const int row = FindReward(rs, it->second.Reward.Label, it->second.Reward.Runes); row >= 0) return row;
            }
            if (it->second.Rerolled) return -1;
        }
        const auto pick = m_runeshapePicks.find(rs.Device.entityId);
        return pick == m_runeshapePicks.end() ? -1 : FindReward(rs, pick->second.Label, pick->second.Runes);
    }

    // Row of the reward a Remnant stands for in the list and on the maps: the one chosen, else the one
    // suggested, else the dearest. -1 when it has none.
    int ShownReward(const RuneshapeEntry& rs) const {
        if (const int picked = PickedReward(rs); picked >= 0) return picked;
        if (Rerolled(rs)) return rs.Rewards.size() == 1 ? 0 : -1;   // the game chose, and it is not known what
        if (const ExpAdvice* advice = AdviceFor(rs)) return advice->Reward;
        return rs.Rewards.empty() ? -1 : 0;
    }

    float ShownChaos(const RuneshapeEntry& rs) const {
        const int row = ShownReward(rs);
        return row < 0 ? 0.f : rs.Rewards[row].totalChaos;
    }

    struct RuneshapeOffer {
        int  Holes = 0;
        int  LeastHoles = 0;     // the fewest it was ever seen with
        int  Anchor = -1;
        int  AnchorPos = 0;
        int  Version = 0;        // counts the times it changed
        bool Changing = false;   // it read differently the last time
        std::vector<PluginSDK::RuneshapeReward> Rewards;
    };

    // Other slots or another own rune. One that was not known before is no change.
    static bool HasOtherRunes(const RuneshapeOffer& was, const PluginSDK::Runeshape& device) {
        return (was.Holes > 0 && device.holeCount > 0 && device.holeCount != was.Holes) ||
               (was.Anchor >= 0 && device.anchorRuneIdx >= 0 &&
                (device.anchorRuneIdx != was.Anchor || device.anchorPos != was.AnchorPos));
    }

    // Whether the device offers something it did not offer before. A list that only got shorter is a
    // reward being chosen.
    static bool OffersOther(const RuneshapeOffer& was, const PluginSDK::Runeshape& device,
                         const std::vector<PluginSDK::RuneshapeReward>& rewards) {
        if (HasOtherRunes(was, device)) return true;
        return !was.Rewards.empty() && std::any_of(rewards.begin(), rewards.end(), [&](const PluginSDK::RuneshapeReward& a) {
            return std::none_of(was.Rewards.begin(), was.Rewards.end(), [&](const PluginSDK::RuneshapeReward& b) {
                return a.name == b.name && a.count == b.count;
            });
        });
    }

    // What a device offers. A finished one may no longer list its rewards: it keeps what it offered,
    // and so its number. Liquid Verisium gives a device other runes: the route is looked at again then.
    // Other rewards alone are no reroll, as the list can be filled in when the player comes near.
    const std::vector<PluginSDK::RuneshapeReward>& RememberOffer(const PluginSDK::Runeshape& device,
                                                                 std::vector<PluginSDK::RuneshapeReward> rewards) {
        const auto [it, isNew] = m_runeshapeOffers.try_emplace(device.entityId);
        RuneshapeOffer& known = it->second;
        if (device.completed && !isNew) return known.Rewards;
        if (!isNew && OffersOther(known, device, rewards)) {
            // Seen twice in a row, so that one bad read changes nothing.
            known.Changing = !known.Changing;
            if (known.Changing) return known.Rewards;
            const bool reroll = HasOtherRunes(known, device);
            std::string change = reroll ? "reroll" : "other rewards";
            change += " id=" + std::to_string(device.entityId) + " slots " + std::to_string(known.Holes) + ">" + std::to_string(device.holeCount) +
                      " rune " + std::to_string(known.Anchor) + ">" + std::to_string(device.anchorRuneIdx) +
                      " place " + std::to_string(known.AnchorPos) + ">" + std::to_string(device.anchorPos) + " was:";
            for (const auto& reward : known.Rewards) change += " " + RuneshapeLabel(reward) + ",";
            change += " now:";
            for (const auto& reward : rewards) change += " " + RuneshapeLabel(reward) + ",";
            LogExpedition(change);
            if (reroll) {
                m_expRerolled = true;
                if (m_remnantsRecorded.count(device.entityId)) RecordRemnant(device, change);
            }
            known.Rewards.clear();
            ++known.Version;
            m_runeshapePicks.erase(device.entityId);
            m_runeshapeListed.erase(device.entityId);
        }
        known.Changing = false;
        known.Holes = device.holeCount;
        if (device.holeCount > 0) known.LeastHoles = known.LeastHoles > 0 ? (std::min)(known.LeastHoles, device.holeCount) : device.holeCount;
        known.Anchor = device.anchorRuneIdx;
        known.AnchorPos = device.anchorPos;
        // The gold border can go away once a reward is chosen: its rune is still the one that carries.
        for (auto& reward : rewards) {
            if (!reward.propagatingRunes.empty()) continue;
            for (const auto& old : known.Rewards) {
                if (old.name != reward.name || old.count != reward.count || old.recipeSize != reward.recipeSize) continue;
                reward.propagatingRunes = old.propagatingRunes;
                reward.propagatingCount = old.propagatingCount;
                reward.propagatingHasRare = old.propagatingHasRare;
                break;
            }
        }
        if (!rewards.empty()) known.Rewards = std::move(rewards);
        return known.Rewards;
    }

    // The host files the devices under ExpeditionMarker; the other types are read only while a
    // device has no known place.
    void LocateRuneshapes() {
        const PluginSDK::EntityType types[] = {
            PluginSDK::EntityType::ExpeditionMarker,
            PluginSDK::EntityType::ExpeditionRemnant,
            PluginSDK::EntityType::OtherImportant
        };
        for (const auto type : types) {
            const PluginSDK::Snapshot s = ctx()->Game.GetSnapshot(type);
            m_miniMapHalf = ImVec2(s.MiniMap.SizeX * 0.5f, s.MiniMap.SizeY * 0.5f);
            std::unordered_map<uint64_t, const PluginSDK::Entity*> byId;
            for (const auto& e : s.Entities) {
                if (e.IsValid) byId[static_cast<uint64_t>(e.Id)] = &e;
            }
            bool allKnown = true;
            for (const auto& rs : m_runeshapes) {
                const auto it = byId.find(rs.Device.entityId);
                if (it != byId.end()) {
                    m_runeshapePos[rs.Device.entityId] =
                        RuneshapePos{ it->second->GridPositionX, it->second->GridPositionY, it->second->TerrainHeight };
                } else if (!m_runeshapePos.count(rs.Device.entityId)) {
                    allKnown = false;
                }
            }
            if (allKnown) break;
        }
    }

    // A picture by its path, which may be relative to the program's folder. At most one is read
    // from disk per frame.
    ID3D11ShaderResourceView* Icon(const std::string& utf8Path) {
        if (utf8Path.empty() || !ctx()->D3DDevice) return nullptr;
        const auto now = std::chrono::steady_clock::now();
        auto it = m_icons.find(utf8Path);
        if (it != m_icons.end() && (it->second.View || now < it->second.RetryAt)) return it->second.View;
        const int frame = ImGui::GetFrameCount();
        if (frame == m_iconFrame) return nullptr;
        m_iconFrame = frame;
        const std::filesystem::path root = DirectoryPath().parent_path().parent_path();
        const std::filesystem::path file(std::u8string(utf8Path.begin(), utf8Path.end()));
        IconSlot& slot = m_icons[utf8Path];
        slot.View = IconTexture::Load(ctx()->D3DDevice, root / file);
        slot.RetryAt = now + std::chrono::seconds(10);
        return slot.View;
    }

    static ImTextureID IconId(ID3D11ShaderResourceView* view) {
        return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(view));
    }

    ID3D11ShaderResourceView* RewardIcon(const PluginSDK::RuneshapeReward& reward) {
        return reward.priced ? Icon(RewardIconPath(reward.name)) : nullptr;
    }

    // The price list's picture of an item, asked again every few seconds until it has one.
    const std::string& RewardIconPath(const std::string& name) {
        IconPath& e = m_rewardIconPaths[name];
        const auto now = std::chrono::steady_clock::now();
        if (e.Path.empty() && now >= e.AskAt) {
            e.AskAt = now + std::chrono::seconds(5);
            e.Path = ctx()->Prices.LookupPrice(name).iconPath;
        }
        return e.Path;
    }

    static std::string RewardText(const PluginSDK::RuneshapeReward& reward) {
        return (reward.count > 1 ? std::to_string(reward.count) + "x " : std::string()) + reward.name;
    }

    float RuneshapeMinChaos(const PluginSDK::PriceRates& rates) const {
        return m_s.RuneshapeMinPrice * ChaosPerUnit(m_s.RuneshapeMinUnit, rates);
    }

    // `unit`: 1 Divine, 2 Exalted, 3 Chaos. 0 while its price is not known.
    static float ChaosPerUnit(int unit, const PluginSDK::PriceRates& rates) {
        return unit == 1 ? (std::max)(0.f, rates.divineInChaos) : unit == 2 ? (std::max)(0.f, rates.exaltedInChaos) : 1.f;
    }

    // Keeps the minimum price in the currency chosen for prices (Exalted for Auto), worth the same as before.
    void ConvertMinPrice() {
        const int unit = m_s.RuneshapeCurrency == 0 ? 2 : m_s.RuneshapeCurrency;
        if (unit == m_s.RuneshapeMinUnit) return;
        const auto rates = ctx()->Prices.GetRates();
        const float from = ChaosPerUnit(m_s.RuneshapeMinUnit, rates), to = ChaosPerUnit(unit, rates);
        if (m_s.RuneshapeMinPrice > 0.f && (from <= 0.f || to <= 0.f)) return;   // once the prices are there
        if (m_s.RuneshapeMinPrice > 0.f) m_s.RuneshapeMinPrice *= from / to;
        m_s.RuneshapeMinUnit = unit;
    }

    void DrawMinPrice() {
        ConvertMinPrice();
        const int unit = m_s.RuneshapeMinUnit;
        const bool lowPrice = m_s.RuneshapeMinPrice > 0.f && m_s.RuneshapeMinPrice < 10.f;
        const char* format = unit == 1 ? "%.2f Div" : unit == 2 ? (lowPrice ? "%.1f Ex" : "%.0f Ex") : (lowPrice ? "%.1f Chaos" : "%.0f Chaos");
        Ui::Slider(I18n::TrId("settings_runeshape_min_price"), &m_s.RuneshapeMinPrice, 0.0f, unit == 1 ? 10.f : 100.f, format);
    }

    // Gold from 1 divine, green from 20 exalted, blue below, gray without a price.
    static ImVec4 RuneshapeColor(const RuneshapeEntry& rs, const PluginSDK::PriceRates& rates) {
        // By its best reward: the number keeps its color whatever is chosen.
        if (rs.BestChaos <= 0.f) return ImVec4(0.72f, 0.72f, 0.75f, 1.f);
        if (rates.divineInChaos > 0.f && rs.BestChaos >= rates.divineInChaos) return ImVec4(1.00f, 0.84f, 0.15f, 1.f);
        if (rates.exaltedInChaos > 0.f && rs.BestChaos >= 20.f * rates.exaltedInChaos) return ImVec4(0.35f, 0.95f, 0.45f, 1.f);
        return ImVec4(0.45f, 0.85f, 1.00f, 1.f);
    }

    static void DrawRuneshapeBadge(ImDrawList* dl, const ImVec2& pt, float r, int number, const ImVec4& color) {
        dl->AddCircleFilled(pt, r + 1.5f, ImGui::ColorConvertFloat4ToU32(ImVec4(0.f, 0.f, 0.f, 0.9f * color.w)), 24);
        dl->AddCircleFilled(pt, r, ImGui::ColorConvertFloat4ToU32(color), 24);
        const std::string text = std::to_string(number);
        const float size = r * (text.size() > 1 ? 1.35f : 1.65f);
        const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.f, text.c_str());
        dl->AddText(ImGui::GetFont(), size, ImVec2(pt.x - ts.x * 0.5f, pt.y - ts.y * 0.5f),
                    ImGui::ColorConvertFloat4ToU32(ImVec4(0.05f, 0.05f, 0.08f, color.w)), text.c_str());
    }

    // How far each rune would be carried from here: only to what does not have it already.
    struct RuneReach {
        std::array<float, ExpPlan::kRuneCount> Gain{};       // share of its weight it adds there
        std::array<int, ExpPlan::kRuneCount>   Remnants{};
        int All = 0;                                         // Remnants still to come
    };

    // The reward suggested at a Remnant; see AdviseReward.
    struct ExpAdvice {
        int      Reward = -1;     // row of RuneshapeEntry::Rewards
        uint64_t Carries = 0;     // its new golden runes
        int      Later = 0;       // Remnants that gain from them
        float    Worth = 0.f;     // all it brings there and later
        bool     Expensive = false;
        float    Priority = 0.f;  // the player's own for this reward, which goes before all else
        bool     OnRoute = false;
        uint64_t Carried = 0;     // what it was worked out from: runes there already, and what follows
        RuneReach Reach;
        std::string Missing;      // the first choice, when the game's list does not have it
    };

    // Where a Remnant is on the route: the explosive that catches it, 0 for none.
    struct RouteStop {
        int  Number = 0;
        bool Placed = false;
    };

    // The parts of the list, in their order.
    enum class RowKind { Armed, Ahead, Off, Finished };

    static RowKind KindOf(const RuneshapeEntry& rs, const RouteStop& stop) {
        if (rs.Device.completed) return RowKind::Finished;
        return !stop.Number ? RowKind::Off : stop.Placed ? RowKind::Armed : RowKind::Ahead;
    }

    // With picks the list is sorted by them, whether the route reaches them or not.
    RowKind RowKindOf(const RuneshapeEntry& rs, const RouteStop& stop) const {
        const RowKind kind = KindOf(rs, stop);
        if (!m_expPicksOnly || kind == RowKind::Finished || kind == RowKind::Armed) return kind;
        return Picked(rs.Device.entityId) ? RowKind::Ahead : RowKind::Off;
    }

    std::unordered_map<uint64_t, RouteStop> RouteStops() const {
        std::unordered_map<uint64_t, RouteStop> stops;
        if (!m_s.ShowExpeditionPlanner || m_expStart.Id == 0) return stops;
        const auto blasts = PlacedBlasts();
        for (size_t i = 0; i < blasts.size(); ++i) {
            for (const auto& [id, pos] : m_runeshapePos) {
                if (InBlast(blasts[i], pos.GridX, pos.GridY)) {
                    stops.try_emplace(id, RouteStop{ static_cast<int>(i) + 1, true });
                }
            }
        }
        for (size_t i = m_expDone; i < m_expBombs.size(); ++i) {
            for (const size_t row : m_expBombs[i].Hits) {
                if (m_expNodes[row].Type == ExpPlan::Kind::Remnant) {
                    stops.try_emplace(m_expNodes[row].EntityId, RouteStop{ ExpBombNumber(i), false });
                }
            }
        }
        return stops;
    }

    // The Expedition window: the route, then every Remnant with all the rewards it can give, those on
    // the route first. Its title and the Remnants' headings take the mouse while it is on them: a click
    // on the title minimizes the window, one on a heading folds that list and a drag moves the window.
    // Everywhere else clicks go to the game, unless the lists are too tall for the screen: then the
    // whole window takes the mouse, so that the wheel scrolls them from any place on it.
    void DrawExpeditionWindow() {
        m_hoveredRuneshape = 0;
        m_hoveredRune = -1;
        if (m_isTownOrHideout) return;
        const bool route = m_s.ShowExpRuneWindow && m_s.ShowExpeditionPlanner && m_expStart.Id != 0;
        const bool lists = m_s.ShowRuneshapeHud;
        if (!route && !lists) return;
        const bool interactive = !m_s.LockLevelingHud || ctx()->Game.IsMenuVisible();
        if (m_runeshapes.empty() && !route && !interactive) {
            NoteWindow("no Remnants to list");
            return;
        }
        ToggleRuneshapesOnHotkey();
        NoteWindow(m_s.RuneshapeHudMinimized ? "minimized" : "shown");
        const bool grabbed = GrabTitle(m_runeTitle);
        if (ImGui::IsMouseClicked(0) && !m_expWindowBox.empty() && MouseIn(m_expWindowBox[0], m_expWindowBox[1])) {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            char text[112];
            std::snprintf(text, sizeof(text), "window: pressed at %.0f,%.0f in it, %s%s", mouse.x - m_expWindowBox[0].x,
                          mouse.y - m_expWindowBox[0].y, grabbed ? m_overlayWindow ? "taken, game stays in front" : "taken" : "left to the game",
                          GetForegroundWindow() == ctx()->Game.GetGameWindow() ? "" : ", game not in front");
            LogExpedition(text);
        }
        const bool clicked = grabbed && ImGui::IsMouseReleased(0) && ImGui::GetIO().MouseDragMaxDistanceSqr[0] < 16.f;

        const PluginSDK::PriceRates rates = ctx()->Prices.GetRates();
        const float minChaos = RuneshapeMinChaos(rates);
        const auto stops = RouteStops();
        struct Row { const RuneshapeEntry* Rs; RouteStop Stop; };
        std::vector<Row> rows;
        float topChaos = 0.f;
        for (const auto& rs : m_runeshapes) {
            if (!rs.Device.completed) topChaos = (std::max)(topChaos, rs.BestChaos);
            const auto stop = stops.find(rs.Device.entityId);
            const bool planned = stop != stops.end();
            if (!lists || (m_s.RuneshapeHideCompleted && rs.Device.completed)) continue;
            if (rs.BestChaos < minChaos && !rs.Device.isUnique && !planned && !Picked(rs.Device.entityId) && !OffersPriority(rs) && !WorthReroll(rs)) continue;
            rows.push_back({ &rs, planned ? stop->second : RouteStop{} });
        }
        // In the order of the explosives, placed ones first, then the rest by price.
        std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
            const RowKind ka = RowKindOf(*a.Rs, a.Stop), kb = RowKindOf(*b.Rs, b.Stop);
            const auto order = [](const Row& row) { return row.Stop.Number ? row.Stop.Number : 1000; };   // not reached: last
            return ka != kb ? ka < kb : ka < RowKind::Off && order(a) < order(b);
        });

        ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        const ImGuiWindowFlags input = interactive || grabbed ? 0 : ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs;
        flags |= input;
        ImGui::SetNextWindowPos(ImVec2(m_s.RuneshapeHudPosX, m_s.RuneshapeHudPosY), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(m_s.RuneshapeHudAlpha);

        const bool hasDivHit = rates.divineInChaos > 0.f && topChaos >= rates.divineInChaos;
        ImGui::PushStyleColor(ImGuiCol_Border, hasDivHit ? ImVec4(1.00f, 0.82f, 0.18f, 0.95f) : ImVec4(0.35f, 0.78f, 1.00f, 0.80f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, hasDivHit ? 2.0f : 1.2f);
        if (ImGui::Begin("##AntiGatekeepRuneshapeHud", nullptr, flags)) {
            if (interactive || grabbed) {
                const ImVec2 pos = ImGui::GetWindowPos();
                m_s.RuneshapeHudPosX = pos.x;
                m_s.RuneshapeHudPosY = pos.y;
            }
            ImGui::SetWindowFontScale(m_s.RuneshapeHudScale);
            const ImVec2 corner = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
            m_expWindowBox = { corner, ImVec2(corner.x + size.x, corner.y + size.y) };
            const bool onTitle = MouseIn(m_runeTitle.Min, m_runeTitle.Max);
            DrawFoldButton(m_s.RuneshapeHudMinimized, onTitle);
            const ImVec4 blue(0.45f, 0.90f, 1.00f, 1.00f);
            if (route) {
                ImGui::TextColored(blue, "Expedition  %d/%d explosives", static_cast<int>(m_expPlaced.size()), m_expEffCharges);
            } else {
                ImGui::TextColored(blue, "Expedition  %d Remnants", static_cast<int>(m_runeshapes.size()));
            }
            if (topChaos > 0.f) {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(1.00f, 0.84f, 0.20f, 1.00f), "Best: %s", FormatRuneshapePrice(topChaos, rates).c_str());
            }
            bool onFoldAll = false;
            if (!rows.empty() && !m_s.RuneshapeHudMinimized) {
                ImGui::SameLine(0.f, ImGui::GetFontSize());
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const char* text = m_s.RuneshapeListsFolded ? "open all" : "fold all";
                const ImVec2 size = ImGui::CalcTextSize(text);
                onFoldAll = MouseIn(at, ImVec2(at.x + size.x, at.y + size.y));
                ImGui::TextColored(onFoldAll ? ImVec4(1.f, 1.f, 1.f, 1.f) : ImVec4(0.62f, 0.72f, 0.80f, 1.f), "%s", text);
            }
            EndTitle(m_runeTitle, onTitle);
            if (clicked && onFoldAll) {
                m_s.RuneshapeListsFolded = !m_s.RuneshapeListsFolded;
                m_toggledRuneshapes.clear();
                m_s.Save(DirectoryPath());
            } else if (clicked && onTitle) {
                ToggleRuneshapesMinimized();
            }
            if (!m_s.RuneshapeHudMinimized) {
                if (route && m_expPicksOnly) DrawPicksLine(stops, clicked);
                if (route) DrawRouteLines();
                if (!rows.empty()) {
                    ImGui::Separator();
                    std::vector<RewardGroup> groups;
                    for (const Row& row : rows) groups.push_back({ row.Rs, row.Stop.Number, RowKindOf(*row.Rs, row.Stop), false });
                    DrawRewardGroups(groups, rates, input, clicked, route);
                }
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        DrawRuneTip();
    }

    // "Only my picks: 1, 2, 3   all on the route   clear".
    void DrawPicksLine(const std::unordered_map<uint64_t, RouteStop>& stops, bool clicked) {
        std::vector<int> picks, missing;
        bool ahead = false;
        for (const auto& rs : m_runeshapes) {
            if (!Picked(rs.Device.entityId) || rs.Device.completed) continue;
            picks.push_back(rs.Number);
            const auto stop = stops.find(rs.Device.entityId);
            if (stop == stops.end()) missing.push_back(rs.Number);
            else ahead = ahead || !stop->second.Placed;
        }
        const auto list = [](std::vector<int>& numbers) {
            std::sort(numbers.begin(), numbers.end());
            std::string text;
            for (const int n : numbers) text += (text.empty() ? "" : ", ") + std::to_string(n);
            return text;
        };
        const float gap = ImGui::GetFontSize();
        ImGui::TextColored(ImVec4(1.00f, 0.84f, 0.30f, 1.f), "Only my picks: %s", list(picks).c_str());
        ImGui::SameLine(0.f, gap);
        if (m_expReplanNow || m_expSolver.Running()) ImGui::TextDisabled("computing");
        else if (missing.empty()) ImGui::TextColored(ImVec4(0.40f, 0.92f, 0.45f, 1.f), ahead ? "all on the route" : "all placed");
        else if (picks.size() > ExpPlan::Solver::kMaxHenges && ahead) ImGui::TextDisabled("after these: %s", list(missing).c_str());
        else ImGui::TextColored(ImVec4(1.00f, 0.55f, 0.25f, 1.f), "out of reach: %s", list(missing).c_str());
        ImGui::SameLine(0.f, gap);
        const ImVec2 at = ImGui::GetCursorScreenPos(), size = ImGui::CalcTextSize("clear");
        const ImVec2 from(at.x - 5.f, at.y - 1.f), to(at.x + size.x + 5.f, at.y + size.y + 1.f);
        const bool lit = MouseIn(from, to);
        ImGui::GetWindowDrawList()->AddRectFilled(from, to, lit ? IM_COL32(95, 108, 130, 255) : IM_COL32(60, 68, 82, 255), 3.f);
        ImGui::TextUnformatted("clear");
        m_runeTitle.Parts.push_back({ from, to });
        if (clicked && lit) {
            m_expPicks.clear();
            PicksChanged();
        }
    }

    // "Runic Henges: 3 placed, 5 ahead = 8 of 8", green once all eight count.
    void DrawHengeLine() const {
        const auto& h = m_expHenges;
        const int total = h.Placed + h.Planned;
        const bool all = total >= kHengesOnMoor && h.Remnant;
        ImGui::TextColored(all ? ImVec4(0.40f, 0.92f, 0.45f, 1.f) : ImVec4(1.00f, 0.62f, 0.25f, 1.f),
                           "Runic Henges: %d placed, %d ahead = %d of %d", h.Placed, h.Planned, total, kHengesOnMoor);
        if (h.Known < kHengesOnMoor) ImGui::TextDisabled("%d henges seen so far, walk around to find the rest", h.Known);
        else if (!all && !m_expSolver.Running() && !m_expBombs.empty()) ImGui::TextDisabled("not all can be reached with the explosives left");
        if (h.Known && !h.Remnant && !m_expSolver.Running() && !m_expBombs.empty()) ImGui::TextDisabled("the Remnant is not on the route");
        const int spare = m_expEffCharges - static_cast<int>(m_expPlaced.size() + m_expBombs.size() - (std::min)(m_expDone, m_expBombs.size()));
        if (all && spare > 0 && !m_expSolver.Running()) ImGui::TextDisabled("%d explosives to spare", spare);
    }

    void DrawRouteLines() {
        int remnants = 0, targets = 0;
        for (size_t i = m_expDone; i < m_expBombs.size(); ++i) {
            for (const size_t row : m_expBombs[i].Hits) {
                if (m_expNodes[row].Type == ExpPlan::Kind::Remnant) ++remnants;
                else ++targets;
            }
        }
        if (OnMoorOfFallenSkies()) DrawHengeLine();
        if (!m_expBombs.empty()) ImGui::Text("Ahead on the route: %d Remnants, %d other targets", remnants, targets);
        if (m_s.ShowExpChestTotals) DrawChestTotals();
        DrawRerollLine();
        if (const auto [own, carried] = PlannedRuneWeight(); m_s.RuneListTotal && own + carried > 0.f) {
            ImGui::TextColored(ImVec4(0.40f, 0.92f, 0.45f, 1.f), "Planned rune weight: %.0f", own + carried);
            ImGui::SameLine();
            ImGui::TextDisabled("(%.0f of the rewards, %.0f carried on)", own, carried);
        }
        if (!m_expStatus.empty()) ImGui::TextDisabled("%s", m_expStatus.c_str());
        if (!m_expCounter.Trusted()) ImGui::TextDisabled("explosive count estimated");
        if (m_expNewTargets) ImGui::TextDisabled("new targets seen, used after the next explosive");
        if (!m_expReplans.empty()) ImGui::TextDisabled("%s", m_expReplans.back().c_str());
    }

    struct RewardGroup {
        const RuneshapeEntry* Rs = nullptr;
        int     Stop = 0;         // number of the explosive on the route
        RowKind Kind = RowKind::Off;
        bool    Folded = false;
    };

    bool ListFolded(const RuneshapeEntry& rs) const {
        return (m_s.RuneshapeListsFolded || rs.Device.completed) != (m_toggledRuneshapes.count(rs.Device.entityId) > 0);
    }

    // The weight of a rune in the settings, as a whole number like there.
    std::string RuneWeightText(int rune) const { return std::to_string(std::lround(m_s.ExpRuneWeights[rune])); }

    // The golden runes of a reward with their weights: "Power 50, Fire 20". A carried weight of its own
    // is added: "Power 50 (carried 80)".
    std::string RunesText(const PluginSDK::RuneshapeReward& reward) const {
        if (!m_s.RuneListRuneNames) return {};
        const uint64_t runes = ExpPlan::RuneMask(reward.propagatingRunes);
        if (!runes) return reward.propagatingRunes;
        std::string out;
        for (int r = 0; r < ExpPlan::kRuneCount; ++r) {
            if (!(runes >> r & 1)) continue;
            out += (out.empty() ? "" : ", ") + std::string(ExpRunes::Name(r)) + " " + RuneWeightText(r);
            const long carried = std::lround(ExpTransferWeight(r));
            if (carried != std::lround(m_s.ExpRuneWeights[r])) out += " (carried " + std::to_string(carried) + ")";
        }
        return out;
    }

    // Purple with a rare rune among them.
    static ImVec4 GoldenColor(const PluginSDK::RuneshapeReward& reward) {
        return reward.propagatingHasRare ? ImVec4(0.82f, 0.45f, 1.00f, 1.f) : ImVec4(1.00f, 0.84f, 0.30f, 1.f);
    }

    // The player's priority of a reward for the list; empty when it has none.
    std::string PriorityText(const RuneshapeEntry& rs, int row) const {
        const float priority = RewardPriority(rs, row);
        return priority > 0.f ? std::to_string(std::lround(priority)) : std::string();
    }

    // Whether it offers a reward the player gave a priority: such a Remnant is shown whatever its price.
    bool OffersPriority(const RuneshapeEntry& rs) const {
        if (m_s.ExpRewardPriorities.empty()) return false;
        if (Rerolled(rs) || PickedReward(rs) >= 0) return RewardPriority(rs, ShownReward(rs)) > 0.f;   // the others are gone
        for (size_t i = 0; i < rs.Rewards.size(); ++i) {
            if (RewardPriority(rs, static_cast<int>(i)) > 0.f) return true;
        }
        return false;
    }

    // Its price for the list; empty when it has none or prices are switched off there.
    std::string ListPrice(const PluginSDK::RuneshapeReward& reward, const PluginSDK::PriceRates& rates) const {
        return m_s.RuneListPrice && reward.totalChaos > 0.f ? FormatRuneshapePrice(reward.totalChaos, rates) : std::string();
    }

    // The weight of all runes of a combination, as "+160".
    std::string TotalText(const RuneshapeEntry& rs, int row) const {
        if (!m_s.RuneListTotal) return {};
        const long total = std::lround(RuneWeights(OwnRunes(rs, row)));
        return total ? "+" + std::to_string(total) : std::string();
    }

    static const char* CaptionOf(RowKind kind, bool picks) {
        switch (kind) {
            case RowKind::Armed: return "Will detonate";
            case RowKind::Ahead: return picks ? "My picks" : "Next on the route";
            case RowKind::Off:   return picks ? "Skipped" : "Not on the route";
            default:             return "Finished";
        }
    }

    static ImVec4 KindColor(RowKind kind) {
        switch (kind) {
            case RowKind::Armed: return ImVec4(1.00f, 0.55f, 0.16f, 1.f);
            case RowKind::Ahead: return ImVec4(0.45f, 0.75f, 1.00f, 1.f);
            default:             return ImVec4(0.60f, 0.63f, 0.68f, 1.f);
        }
    }

    // A round bomb with a burning fuse.
    static void DrawBomb(ImDrawList* dl, const ImVec2& c, float h) {
        const float r = h * 0.27f;
        const float glow = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 5.f);
        const ImVec2 body(c.x - h * 0.05f, c.y + h * 0.09f), neck(body.x + r * 0.7f, body.y - r * 0.7f), tip(neck.x + h * 0.13f, neck.y - h * 0.13f);
        dl->AddLine(neck, tip, IM_COL32(215, 190, 150, 255), 1.6f);
        dl->AddCircleFilled(body, r, IM_COL32(20, 20, 24, 255));
        dl->AddCircle(body, r, IM_COL32(255, 140, 40, 255), 0, 1.6f);
        dl->AddCircleFilled(tip, h * (0.09f + 0.05f * glow), IM_COL32(255, 200, 70, static_cast<int>(150.f + 105.f * glow)));
    }

    static void DrawTick(ImDrawList* dl, const ImVec2& c, float a, bool on, bool lit) {
        const ImVec2 from(c.x - a, c.y - a), to(c.x + a, c.y + a);
        if (on) {
            dl->AddRectFilled(from, to, lit ? IM_COL32(255, 226, 130, 255) : IM_COL32(255, 205, 60, 255), 2.f);
            const ImVec2 mark[] = { ImVec2(c.x - a * 0.58f, c.y + a * 0.02f), ImVec2(c.x - a * 0.12f, c.y + a * 0.48f), ImVec2(c.x + a * 0.62f, c.y - a * 0.46f) };
            dl->AddPolyline(mark, 3, IM_COL32(30, 24, 6, 255), 0, a * 0.32f);
        } else {
            dl->AddRectFilled(from, to, IM_COL32(12, 15, 22, 190), 2.f);
            dl->AddRect(from, to, lit ? IM_COL32(255, 255, 255, 255) : IM_COL32(150, 158, 172, 255), 2.f, 0, 1.4f);
        }
    }

    // All Remnants below each other in a part that scrolls once it is taller than the screen allows.
    void DrawRewardGroups(std::vector<RewardGroup>& groups, const PluginSDK::PriceRates& rates, ImGuiWindowFlags input, bool clicked, bool boxes) {
        const auto width = [](const std::string& text) { return text.empty() ? 0.f : ImGui::CalcTextSize(text.c_str()).x; };
        const float font = ImGui::GetFontSize();
        const float line = std::floor(font * 1.35f), step = line + 2.f, gap = font * 0.6f;
        float names = 0.f, prices = 0.f, totals = 0.f, runes = 0.f, height = 0.f;
        float headNone = 0.f, headName = 0.f, headTotal = 0.f, headPrice = 0.f, headRunes = 0.f, headGolden = 0.f;
        const float caption = std::floor(font * 1.3f);
        const RowKind none = static_cast<RowKind>(-1);
        RowKind before = none;
        const float numbers = width("#00");
        float rerolls = 0.f;    // "reroll 72%"
        float promises = 0.f;   // "7+ safe", on maps that promise such a Remnant
        float headMark = 0.f, marks = 0.f;   // the player's own priority of a reward
        const auto markWidth = [&](const RuneshapeEntry& rs, int row) {
            const std::string number = PriorityText(rs, row);
            return number.empty() ? 0.f : width(number) + font * 0.7f + gap;
        };
        const float tick = boxes ? line * 1.05f : 0.f;   // the box to pick a Remnant with
        for (RewardGroup& g : groups) {
            const RuneshapeEntry& rs = *g.Rs;
            g.Folded = ListFolded(rs);
            if (const float w = width(PromiseText(SlotPromiseOf(rs))); w > 0.f) promises = (std::max)(promises, w + gap);
            if (const float w = width(RerollText(rs)); w > 0.f) rerolls = (std::max)(rerolls, w + line * 0.7f + gap);
            const int shown = ShownReward(rs);
            if (shown >= 0) {
                headMark = (std::max)(headMark, markWidth(rs, shown));
                if (m_s.RuneListRewardName) headName = (std::max)(headName, width(RewardText(rs.Rewards[shown])) + gap);
                headTotal = (std::max)(headTotal, width(TotalText(rs, shown)));
                headPrice = (std::max)(headPrice, width(ListPrice(rs.Rewards[shown], rates)));
                headRunes = (std::max)(headRunes, RuneCells(rs, shown, line));
                // An open list has them in its lines.
                if (g.Folded) headGolden = (std::max)(headGolden, width(RunesText(rs.Rewards[shown])));
            } else {
                headNone = (std::max)(headNone, width(NoRewardText(rs)));
            }
            if (g.Kind != before) height += caption;
            before = g.Kind;
            height += step + 3.f;
            if (g.Folded) continue;
            height += step * static_cast<float>(rs.Rewards.size());
            const ExpAdvice* advice = AdviceFor(rs);
            for (size_t i = 0; i < rs.Rewards.size(); ++i) {
                const auto& reward = rs.Rewards[i];
                marks = (std::max)(marks, markWidth(rs, static_cast<int>(i)));
                names = (std::max)(names, width(RewardText(reward)));
                prices = (std::max)(prices, width(ListPrice(reward, rates)));
                totals = (std::max)(totals, width(TotalText(rs, static_cast<int>(i))));
                runes = (std::max)(runes, RuneCells(rs, static_cast<int>(i), line) + width(RunesText(reward)) +
                                          (std::max)(width("  you picked this"), advice && advice->Reward == static_cast<int>(i) ? width(ReachText(*advice)) : 0.f));
            }
        }
        const float heading = tick + line * 4.9f + numbers + promises + rerolls + (std::max)(headNone, headMark + headName + headPrice + headTotal + headRunes + headGolden + width(m_expPicksOnly ? "out of reach" : "suggested") + gap * 5.f) + gap;
        const float content = (std::max)(heading, line * 1.4f + marks + names + prices + totals + runes + gap * 4.f);
        const float room = (std::max)(step * 6.f, ImGui::GetIO().DisplaySize.y - ImGui::GetCursorScreenPos().y - 24.f);
        const bool scrolls = height > room;
        const float bar = scrolls ? ImGui::GetStyle().ScrollbarSize : 0.f;

        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 0.f));
        ImGui::BeginChild("##rewards", ImVec2(content + bar, scrolls ? room : height), ImGuiChildFlags_None,
                          input | (scrolls ? 0 : ImGuiWindowFlags_NoScrollbar) | ImGuiWindowFlags_NoSavedSettings);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 list0 = ImGui::GetWindowPos(), list1(list0.x + ImGui::GetWindowWidth(), list0.y + ImGui::GetWindowHeight());
        const ImVec2 window0 = m_runeTitle.Min, window1((std::max)(m_runeTitle.Max.x, list1.x), list1.y + ImGui::GetStyle().WindowPadding.y);
        // Over the list itself ImGui scrolls; this is for the lines above it.
        const float wheel = ImGui::GetIO().MouseWheel;
        if (scrolls && wheel != 0.f && MouseIn(window0, window1) && !MouseIn(list0, list1)) {
            ImGui::SetScrollY(ImGui::GetScrollY() - wheel * step * 3.f);
        }
        const ImVec2 seen0 = ImGui::GetWindowPos(), seen1(seen0.x + content, seen0.y + ImGui::GetWindowHeight());
        const auto text = [&](float x, float y, ImU32 color, const std::string& t) {
            if (!t.empty()) dl->AddText(ImVec2(x, y + (line - font) * 0.5f), color, t.c_str());
        };
        const auto mark = [&](float x, float y, const std::string& number, float fade) {
            if (number.empty()) return;
            const ImVec2 to(x + width(number) + font * 0.7f, y + line - 2.f);
            dl->AddRectFilled(ImVec2(x, y + 2.f), to, ImGui::ColorConvertFloat4ToU32(ImVec4(1.00f, 0.80f, 0.24f, fade)), 4.f);
            text(x + font * 0.35f, y, ImGui::ColorConvertFloat4ToU32(ImVec4(0.12f, 0.09f, 0.02f, fade)), number);
        };
        before = none;
        for (const RewardGroup& g : groups) {
            const RuneshapeEntry& rs = *g.Rs;
            if (g.Kind != before) {
                const ImVec2 at = ImGui::GetCursorScreenPos();
                ImGui::Dummy(ImVec2(content, caption));
                const auto count = std::count_if(groups.begin(), groups.end(), [&](const RewardGroup& o) { return o.Kind == g.Kind; });
                const std::string label = std::string(CaptionOf(g.Kind, m_expPicksOnly)) + "  " + std::to_string(count);
                const ImU32 color = ImGui::ColorConvertFloat4ToU32(KindColor(g.Kind));
                dl->AddText(ImVec2(at.x, at.y + (caption - font) * 0.5f), color, label.c_str());
                const float mid = at.y + caption * 0.5f;
                dl->AddLine(ImVec2(at.x + width(label) + gap, mid), ImVec2(at.x + content, mid), (color & 0x00FFFFFF) | 0x50000000, 1.f);
            }
            before = g.Kind;
            const uint64_t id = rs.Device.entityId;
            const float listHeight = g.Folded ? 0.f : step * static_cast<float>(rs.Rewards.size());
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(content, step + 3.f + listHeight));
            const float top = (std::max)(at.y, seen0.y), bottom = (std::min)(at.y + step + listHeight, seen1.y);
            if (bottom <= top) continue;
            const float headBottom = (std::min)(at.y + line, seen1.y);
            const bool onHeading = headBottom > top && MouseIn(ImVec2(at.x, top), ImVec2(at.x + content, headBottom));
            if (headBottom > top) m_runeTitle.Parts.push_back({ ImVec2(at.x, top), ImVec2(at.x + content, headBottom) });
            if (MouseIn(ImVec2(at.x, top), ImVec2(at.x + content, bottom))) {
                m_hoveredRuneshape = id;
                m_hoveredRowMin = ImVec2(ImGui::GetWindowPos().x, at.y);
                m_hoveredRowMax = ImVec2(at.x + content, at.y + line);
            }
            const bool canPick = boxes && g.Kind != RowKind::Finished && m_expRemnants.count(id) > 0;
            const bool onBox = canPick && onHeading && ImGui::GetIO().MousePos.x < at.x + tick + line * 0.15f;
            if (clicked && onBox) TogglePick(id);
            else if (clicked && onHeading && !m_toggledRuneshapes.erase(id)) m_toggledRuneshapes.insert(id);

            // The heading: number on the map, explosive that catches it, and the reward it stands for.
            const bool armed = g.Kind == RowKind::Armed;
            const float fade = g.Kind == RowKind::Finished ? 0.45f : m_expPicksOnly && g.Kind == RowKind::Off ? 0.55f : 1.f;
            const auto tint = [&](ImVec4 c) { c.w *= fade; return ImGui::ColorConvertFloat4ToU32(c); };
            const ImVec2 to(at.x + content, at.y + line);
            const ImVec4 back = armed ? ImVec4(0.42f, 0.21f, 0.07f, 0.92f)
                              : g.Kind == RowKind::Ahead ? ImVec4(0.14f, 0.29f, 0.47f, 0.90f) : ImVec4(0.20f, 0.23f, 0.29f, 0.85f);
            dl->AddRectFilled(at, to, tint(back), 3.f);
            if (g.Kind < RowKind::Off) dl->AddRectFilled(at, ImVec2(at.x + 3.f, to.y), tint(KindColor(g.Kind)), 1.f);
            if (onHeading) dl->AddRectFilled(at, to, IM_COL32(255, 255, 255, 32), 3.f);
            if (canPick) DrawTick(dl, ImVec2(at.x + line * 0.72f, at.y + line * 0.5f), line * 0.31f, Picked(id), onBox);
            const ImVec2 mid(at.x + tick + line * 0.6f, at.y + line * 0.5f);
            const float a = line * 0.2f;
            if (g.Folded) dl->AddTriangleFilled(ImVec2(mid.x - a, mid.y - a * 1.2f), ImVec2(mid.x + a, mid.y), ImVec2(mid.x - a, mid.y + a * 1.2f), tint(ImVec4(1, 1, 1, 0.9f)));
            else dl->AddTriangleFilled(ImVec2(mid.x - a * 1.2f, mid.y - a), ImVec2(mid.x + a * 1.2f, mid.y - a), ImVec2(mid.x, mid.y + a), tint(ImVec4(1, 1, 1, 0.9f)));
            float x = at.x + tick + line * 1.1f;
            ImVec4 color = RuneshapeColor(rs, rates);
            color.w = fade;
            DrawRuneshapeBadge(dl, ImVec2(x + line * 0.5f, mid.y), line * 0.40f, rs.Number, color);
            x += line * 1.2f;
            if (armed) DrawBomb(dl, ImVec2(x + line * 0.5f, mid.y), line);
            x += line;
            if (g.Stop) text(x, at.y, tint(KindColor(g.Kind)), "#" + std::to_string(g.Stop));
            x += numbers + gap;
            if (const SlotPromise promise = SlotPromiseOf(rs); promise != SlotPromise::None) text(x, at.y, tint(PromiseColor(promise)), PromiseText(promise));
            x += promises;
            if (const auto* reroll = RerollOf(rs)) {
                DrawRerollMark(dl, ImVec2(x + line * 0.25f, mid.y), line * 0.19f, reroll->Is, fade);
                text(x + line * 0.7f, at.y, tint(RerollColor(reroll->Is)), RerollText(rs));
            }
            x += rerolls;
            const int picked = PickedReward(rs), shown = ShownReward(rs);
            const ExpAdvice* advice = AdviceFor(rs);
            const ImVec4 green(0.45f, 0.95f, 0.58f, 1.f), gold(1.00f, 0.84f, 0.30f, 1.f);
            if (shown < 0) {
                text(x + line * 1.2f, at.y, tint(ImVec4(0.62f, 0.64f, 0.68f, 1.f)), NoRewardText(rs));
            } else {
                const auto& reward = rs.Rewards[shown];
                RowIcon(dl, x, at.y, line, RewardIcon(reward), fade);
                mark(x, at.y, PriorityText(rs, shown), fade);
                x += headMark;
                if (m_s.RuneListRewardName) text(x, at.y, tint(ImVec4(0.95f, 0.95f, 0.98f, 1.f)), RewardText(reward));
                x += headName;
                const std::string price = ListPrice(reward, rates);
                text(x + headPrice - width(price), at.y, tint(ImVec4(0.95f, 0.88f, 0.55f, 1.f)), price);
                x += headPrice + (headPrice > 0.f ? gap : 0.f);
                text(x, at.y, tint(ImVec4(0.40f, 0.92f, 0.45f, 1.f)), TotalText(rs, shown));
                x += headTotal + (headTotal > 0.f ? gap : 0.f);
                DrawRuneCells(dl, x, at.y, line, rs, shown, fade);
                x += headRunes + gap * 0.5f;
                if (g.Folded) text(x, at.y, tint(GoldenColor(reward)), RunesText(reward));
                x += headGolden + (headGolden > 0.f ? gap : 0.f);
                if (picked >= 0 && !(Rerolled(rs) && RerollOf(rs))) text(x, at.y, tint(gold), Rerolled(rs) ? "rerolled" : "picked");
                else if (picked >= 0) {}   // said in front
                else if (m_expPicksOnly && Picked(id) && !g.Stop && !m_expReplanNow && !m_expSolver.Running()) text(x, at.y, tint(ImVec4(1.00f, 0.55f, 0.25f, 1.f)), "out of reach");
                else if (advice && g.Kind != RowKind::Finished) text(x, at.y, tint(green), "suggested");
            }
            if (g.Folded) continue;

            for (size_t i = 0; i < rs.Rewards.size(); ++i) {
                const auto& reward = rs.Rewards[i];
                const float y = at.y + step * static_cast<float>(i + 1);
                if (y + line < seen0.y || y > seen1.y) continue;
                const bool pick = picked == static_cast<int>(i), suggested = advice && advice->Reward == static_cast<int>(i);
                if (pick || (suggested && picked < 0)) {
                    ImVec4 bar = pick ? gold : green;
                    dl->AddRectFilled(ImVec2(at.x, y), ImVec2(at.x + 3.f, y + line), tint(bar), 1.f);
                    bar.w = 0.20f;
                    dl->AddRectFilled(ImVec2(at.x, y), ImVec2(at.x + content, y + line), tint(bar), 3.f);
                }
                float cx = at.x + line * 0.3f;
                RowIcon(dl, cx, y, line, RewardIcon(reward), fade);
                cx = at.x + line * 1.4f + gap * 0.5f;
                mark(cx, y, PriorityText(rs, static_cast<int>(i)), fade);
                cx += marks;
                const bool priced = reward.totalChaos > 0.f;
                text(cx, y, tint(priced || RewardPriority(rs, static_cast<int>(i)) > 0.f ? ImVec4(0.92f, 0.92f, 0.96f, 1.f) : ImVec4(0.58f, 0.60f, 0.64f, 1.f)), RewardText(reward));
                cx += names + gap;
                const std::string price = ListPrice(reward, rates);
                text(cx + prices - width(price), y, tint(ImVec4(0.95f, 0.88f, 0.55f, 1.f)), price);
                cx += prices + (prices > 0.f ? gap : 0.f);
                text(cx, y, tint(ImVec4(0.40f, 0.92f, 0.45f, 1.f)), TotalText(rs, static_cast<int>(i)));
                cx += totals + (totals > 0.f ? gap : 0.f);
                DrawRuneCells(dl, cx, y, line, rs, static_cast<int>(i), fade);
                cx += RuneCells(rs, static_cast<int>(i), line);
                text(cx, y, tint(GoldenColor(reward)), RunesText(reward));
                cx += width(RunesText(reward));
                if (pick) text(cx, y, tint(gold), Rerolled(rs) ? "  the reroll gave this" : "  you picked this");
                else if (suggested) text(cx, y, tint(green), ReachText(*advice));
            }
        }
        if (scrolls) m_runeTitle.Parts.push_back({ window0, window1 });
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }

    // The suggestion for a Remnant that is not finished, if it fits the rewards listed now.
    const ExpAdvice* AdviceFor(const RuneshapeEntry& rs) const {
        const auto it = m_expAdvice.find(rs.Device.entityId);
        const bool fits = it != m_expAdvice.end() && it->second.Reward >= 0 && it->second.Reward < static_cast<int>(rs.Rewards.size());
        return fits && m_s.ShowExpeditionPlanner && !rs.Device.completed && !Rerolled(rs) ? &it->second : nullptr;
    }

    // How far the suggested reward's new rune is carried.
    static std::string ReachText(const ExpAdvice& advice) {
        if (!advice.Carries || advice.Later == 0) return "  suggested";
        return "  suggested, helps " + std::to_string(advice.Later) + " later";
    }

    // The runes to draw for a combination, in its order: all, or those in the gold border alone.
    std::vector<int> ListedRunes(const RuneshapeEntry& rs, int row) const {
        const std::vector<int>& slots = RunesWith(rs, row).Slots;
        if (m_s.RuneListAllRunes) return slots;
        std::vector<int> runes;
        for (size_t i = 0; i < slots.size(); ++i) {
            if (GoldAt(rs, row, i)) runes.push_back(slots[i]);
        }
        return runes;
    }

    // Whether this slot of the combination has the gold border. By its place, as a rune can be there twice.
    bool GoldAt(const RuneshapeEntry& rs, int row, size_t slot) const {
        const std::vector<int>& slots = RunesWith(rs, row).Slots;
        const uint64_t golden = ExpPlan::RuneMask(rs.Rewards[row].propagatingRunes);
        const auto carries = [&](size_t i) { return i < slots.size() && slots[i] >= 0 && (golden >> slots[i] & 1); };
        if (!carries(slot)) return false;
        const auto at = [&](size_t i) { return std::find(rs.Gold.begin(), rs.Gold.end(), static_cast<int>(i)) != rs.Gold.end(); };
        if (at(slot)) return true;
        for (size_t i = 0; i < slots.size(); ++i) {
            if (slots[i] == slots[slot] && at(i)) return false;   // it is the other one
        }
        return true;
    }

    float RuneCells(const RuneshapeEntry& rs, int row, float line) const {
        const size_t count = ListedRunes(rs, row).size();
        return count ? static_cast<float>(count) * (line + 1.f) + line * 0.3f : 0.f;
    }

    void DrawRuneCells(ImDrawList* dl, float x, float y, float line, const RuneshapeEntry& rs, int row, float fade) {
        const std::vector<int>& slots = RunesWith(rs, row).Slots;
        for (size_t i = 0; i < slots.size(); ++i) {
            const bool gold = GoldAt(rs, row, i);
            if (gold || m_s.RuneListAllRunes) RuneCell(dl, x, y, line, slots[i], gold, fade);
        }
    }

    // The name of the rune under the mouse and what it does.
    void DrawRuneTip() const {
        if (m_hoveredRune < 0) return;
        ImGui::SetNextWindowBgAlpha(1.f);
        if (!ImGui::BeginTooltip()) return;
        ImGui::SetWindowFontScale(m_s.RuneshapeHudScale);
        ImGui::TextColored(ImVec4(1.00f, 0.84f, 0.30f, 1.f), "%s Rune", ExpRunes::Name(m_hoveredRune));
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22.f);
        ImGui::TextUnformatted(ExpRunes::Effect(m_hoveredRune));
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

    // One rune slot; dark while its rune is not known. The rune in the gold border carries on.
    void RuneCell(ImDrawList* dl, float& x, float y, float h, int rune, bool golden, float fade) {
        const ImVec2 from(x + 1.f, y + 1.f), to(x + h - 1.f, y + h - 1.f);
        const ImU32 white = ImGui::ColorConvertFloat4ToU32(ImVec4(1.f, 1.f, 1.f, fade));
        dl->AddRectFilled(from, to, IM_COL32(12, 14, 20, 200), 2.f);
        if (auto* icon = rune >= 0 ? RuneIconByRow(rune) : nullptr) dl->AddImage(IconId(icon), from, to, ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), white);
        if (golden) dl->AddRect(from, to, ImGui::ColorConvertFloat4ToU32(ImVec4(1.f, 0.82f, 0.24f, fade)), 2.f, 0, 1.5f);
        if (rune >= 0 && MouseIn(from, to) && MouseIn(dl->GetClipRectMin(), dl->GetClipRectMax())) {
            m_hoveredRune = rune;
            dl->AddRectFilled(from, to, IM_COL32(255, 255, 255, 50), 2.f);
        }
        x += h + 1.f;
    }

    void ToggleRuneshapesMinimized() {
        m_s.RuneshapeHudMinimized = !m_s.RuneshapeHudMinimized;
        m_s.Save(DirectoryPath());
    }

    // The settings tab is waiting for a new key; closing the tab ends that.
    bool CapturingKey() const {
        return m_keyCapture && std::chrono::steady_clock::now() - m_keyCaptureDrawn < std::chrono::milliseconds(500);
    }

    // Whether the key that is held to hide or to show the overlay hides it now. Set to show, the
    // overlay also stays while the menu is open, to see what the settings do.
    bool OverlayHidden() const {
        if (m_s.OverlayHoldKey == 0 || CapturingKey()) return false;
        const bool held = ctx()->Game.IsForeground() && (GetAsyncKeyState(m_s.OverlayHoldKey) & 0x8000) != 0;
        return m_s.OverlayHoldShows ? !held && !ctx()->Game.IsMenuVisible() : held;
    }

    // What must go on while nothing is drawn: wisps and explosives are only seen near the player.
    void UpdateHidden() {
        ctx()->Overlay.SetWantsOverlayInput(false);
        m_hoveredRuneshape = 0;
        m_runeTitle.Held = false;
        m_strongboxTitle.Held = false;
        m_templeTitle.Held = false;
        m_atlasTitle.Held = false;
        m_atlasTrip.reset();
        CheckVendorWindowAndApplyRegex();
        RequestWispScan((m_s.ShowWisps || m_s.ShowStrongboxes) && !m_isTownOrHideout);
        if (m_isTownOrHideout || ZonePath::WildcardMatch(m_areaId, "*ChayulaLeague*") ||
            ZonePath::WildcardMatch(m_areaId, "*Fortress*")) return;
        if (m_s.ShowWisps || m_s.ShowStrongboxes) {
            LoadWispIconsOnce();
            if (m_s.ShowStrongboxes) UpdateStrongboxes();
            UpdateWisps();
        }
        if (m_s.ShowExpeditionPlanner) {
            UpdateExpeditionPlan();
            WatchGameList();
        }
    }

    // One toggle per press, and only while the game is in front.
    void ToggleRuneshapesOnHotkey() {
        if (m_s.RuneshapeMinimizeKey == 0 || CapturingKey()) return;
        const bool down = (GetAsyncKeyState(m_s.RuneshapeMinimizeKey) & 0x8000) != 0;
        if (down && !m_runeKeyWasDown && ctx()->Game.IsForeground()) ToggleRuneshapesMinimized();
        m_runeKeyWasDown = down;
    }

    static std::string KeyName(int vk) {
        if (vk == 0) return "-";
        if (vk == VK_XBUTTON1) return "Mouse 4";
        if (vk == VK_XBUTTON2) return "Mouse 5";
        UINT scan = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC_EX);
        LONG lp = static_cast<LONG>((scan & 0xFF) << 16);
        const bool navigation = vk >= VK_PRIOR && vk <= VK_DOWN;
        if ((scan & 0xFF00) != 0 || navigation || vk == VK_INSERT || vk == VK_DELETE || vk == VK_DIVIDE) lp |= 1 << 24;
        wchar_t wide[64]{};
        char name[192]{};
        if (scan == 0 || GetKeyNameTextW(lp, wide, 64) <= 0 ||
            WideCharToMultiByte(CP_UTF8, 0, wide, -1, name, sizeof(name), nullptr, nullptr) <= 0) {
            return "Key " + std::to_string(vk);
        }
        return name;
    }

    // A button naming the key; click it, then press the new one. Esc keeps the old key. A key to hold
    // can also be Shift, Ctrl, Alt or a side button of the mouse.
    void DrawKeySetting(const char* text, int* key, bool toHold) {
        ImGui::PushID(key);
        if (!CapturingKey()) m_keyCapture = nullptr;
        const std::string label = (m_keyCapture == key ? std::string(I18n::Tr("settings_press_key")) : KeyName(*key)) + "###key";
        if (ImGui::Button(label.c_str())) {
            m_keyCapture = key;
            m_keyCaptureDrawn = std::chrono::steady_clock::now();
        }
        if (m_keyCapture == key) {
            m_keyCaptureDrawn = std::chrono::steady_clock::now();
            for (int vk = VK_XBUTTON1; vk < 0xFF; ++vk) {
                if ((vk >= VK_SHIFT && vk <= VK_MENU) || vk == VK_LWIN || vk == VK_RWIN) continue;
                if (!toHold && (vk < VK_BACK || (vk >= VK_LSHIFT && vk <= VK_RMENU))) continue;
                if ((GetAsyncKeyState(vk) & 0x8000) == 0) continue;
                if (vk != VK_ESCAPE) {
                    *key = vk;
                    m_runeKeyWasDown = true;   // this press is not a toggle yet
                    m_s.Save(DirectoryPath());
                }
                m_keyCapture = nullptr;
                break;
            }
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(*key == 0 || m_keyCapture == key);
        if (ImGui::Button(I18n::TrId("settings_clear_key"))) {
            *key = 0;
            m_s.Save(DirectoryPath());
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextUnformatted(text);
        ImGui::PopID();
    }

    // Everything the plugin draws, while one key is held.
    void DrawOverlayKeySettings() {
        Ui::Section(I18n::Tr("sec_overlay_key"));
        DrawKeySetting(I18n::Tr("settings_overlay_key"), &m_s.OverlayHoldKey, true);
        ImGui::BeginDisabled(m_s.OverlayHoldKey == 0);
        if (ImGui::RadioButton(I18n::TrId("settings_overlay_hold_hides"), !m_s.OverlayHoldShows)) m_s.OverlayHoldShows = false;
        if (ImGui::RadioButton(I18n::TrId("settings_overlay_hold_shows"), m_s.OverlayHoldShows)) m_s.OverlayHoldShows = true;
        ImGui::EndDisabled();
    }

    // A small box before the heading: minus while the list is open, plus while it is minimized.
    static void DrawFoldButton(bool folded, bool lit) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float h = ImGui::GetFontSize();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const ImVec2 c(at.x + h * 0.5f, at.y + h * 0.5f);
        const float arm = h * 0.25f;
        const ImU32 col = lit ? IM_COL32(255, 255, 255, 255) : IM_COL32(170, 200, 220, 255);
        dl->AddRectFilled(at, ImVec2(at.x + h, at.y + h), lit ? IM_COL32(90, 130, 160, 200) : IM_COL32(60, 75, 90, 160), 3.f);
        dl->AddLine(ImVec2(c.x - arm, c.y), ImVec2(c.x + arm, c.y), col, 2.f);
        if (folded) dl->AddLine(ImVec2(c.x, c.y - arm), ImVec2(c.x, c.y + arm), col, 2.f);
        ImGui::Dummy(ImVec2(h, h));
        ImGui::SameLine();
    }

    const char* NoRewardText(const RuneshapeEntry& rs) const {
        return Rerolled(rs) ? "Rerolled, reward not readable" : "No reward known";
    }

    std::string RuneshapeRowName(const RuneshapeEntry& rs) const {
        const int shown = ShownReward(rs);
        std::string name = shown < 0 ? std::string(NoRewardText(rs)) : RewardText(rs.Rewards[shown]);
        if (rs.Device.isUnique) name += " [U]";
        return name;
    }

    // A picture in a square cell of a row, left empty when there is none; moves x to the next cell.
    static void RowIcon(ImDrawList* dl, float& x, float y, float h, ID3D11ShaderResourceView* icon, float alpha) {
        if (icon) {
            dl->AddImage(IconId(icon), ImVec2(x, y), ImVec2(x + h, y + h), ImVec2(0.f, 0.f), ImVec2(1.f, 1.f),
                         ImGui::ColorConvertFloat4ToU32(ImVec4(1.f, 1.f, 1.f, alpha)));
        }
        x += h + 5.f;
    }

    // The game's picture of a rune, which ships with the program.
    ID3D11ShaderResourceView* RuneIconByRow(int row) {
        if (row < 0 || row >= ExpPlan::kRuneCount) return nullptr;
        return Icon(std::string("Resources/runeshape/runes/") + ExpPlan::kRunes[row] + ".png");
    }

    // The devices to mark on a map with their places, dearest last, so that the dearer cover the
    // cheaper; the one under the mouse in the list comes after them all.
    std::vector<std::pair<const RuneshapeEntry*, RuneshapePos>> RuneshapeMarkers(const PluginSDK::PriceRates& rates) const {
        std::vector<std::pair<const RuneshapeEntry*, RuneshapePos>> out;
        const float minChaos = RuneshapeMinChaos(rates);
        for (const auto& rs : m_runeshapes) {
            const bool hovered = rs.Device.entityId == m_hoveredRuneshape;
            if (!hovered && (rs.Device.completed || (rs.BestChaos < minChaos && !rs.Device.isUnique && SlotPromiseOf(rs) == SlotPromise::None && !OffersPriority(rs) && !WorthReroll(rs)))) continue;
            const auto it = m_runeshapePos.find(rs.Device.entityId);
            if (it != m_runeshapePos.end()) out.emplace_back(&rs, it->second);
        }
        std::reverse(out.begin(), out.end());
        std::stable_partition(out.begin(), out.end(),
            [&](const auto& m) { return m.first->Device.entityId != m_hoveredRuneshape; });
        return out;
    }

    // A line from the row under the mouse to its marker, with a pulsing ring around the marker.
    void PointAtRuneshape(ImDrawList* dl, const ImVec2& pt, float r, ImU32 color) const {
        const bool toRight = pt.x > (m_hoveredRowMin.x + m_hoveredRowMax.x) * 0.5f;
        const ImVec2 from(toRight ? m_hoveredRowMax.x : m_hoveredRowMin.x, (m_hoveredRowMin.y + m_hoveredRowMax.y) * 0.5f);
        dl->AddLine(from, pt, IM_COL32(0, 0, 0, 190), 4.5f);
        dl->AddLine(from, pt, color, 2.f);
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 6.f);
        dl->AddCircle(pt, r + 5.f + 5.f * pulse, IM_COL32(0, 0, 0, 200), 32, 5.f);
        dl->AddCircle(pt, r + 5.f + 5.f * pulse, color, 32, 2.5f);
    }

    // Number, picture and price of each best reward; the name too for the row under the mouse.
    void DrawRuneshapesOnMap(ImDrawList* dl, float playerZ) {
        if (!m_s.ShowRuneshapeMapTags && !m_hoveredRuneshape) return;
        const PluginSDK::PriceRates rates = ctx()->Prices.GetRates();
        for (const auto& [rs, pos] : RuneshapeMarkers(rates)) {
            const bool hovered = rs->Device.entityId == m_hoveredRuneshape;
            if (!hovered && !m_s.ShowRuneshapeMapTags) continue;
            float sx = 0.f, sy = 0.f;
            if (!ctx()->Render.GridToLargeMap(pos.GridX, pos.GridY, pos.TerrainZ - playerZ, sx, sy)) continue;
            const ImVec4 color = RuneshapeColor(*rs, rates);
            const ImU32 col = ImGui::ColorConvertFloat4ToU32(color);
            const float r = (hovered ? 13.f : 10.f) * m_s.RuneshapeHudScale;
            if (hovered) PointAtRuneshape(dl, ImVec2(sx, sy), r, col);
            DrawRuneshapeBadge(dl, ImVec2(sx, sy), r, rs->Number, color);
            const SlotPromise promise = SlotPromiseOf(*rs);
            DrawPromiseRing(dl, ImVec2(sx, sy), r, promise);
            if (const auto* reroll = RerollOf(*rs)) DrawRerollMark(dl, ImVec2(sx + r * 0.85f, sy - r * 0.85f), r * 0.42f, reroll->Is);

            if (!hovered && rs->BestChaos <= 0.f && promise == SlotPromise::None && !OffersPriority(*rs) && !WorthReroll(*rs)) continue;
            std::string text = FormatRuneshapePrice(ShownChaos(*rs), rates);
            if (hovered) text = RuneshapeRowName(*rs) + "  " + text;
            if (promise != SlotPromise::None) text += "  " + PromiseText(promise);
            if (hovered || WorthReroll(*rs)) text += "  " + RerollText(*rs);
            const int shown = ShownReward(*rs);
            ID3D11ShaderResourceView* icon = shown < 0 ? nullptr : RewardIcon(rs->Rewards[shown]);
            const ImVec2 ts = ImGui::CalcTextSize(text.c_str());
            const float iconW = icon ? ts.y + 7.f : 0.f;
            const ImVec2 tp(sx - (ts.x + iconW) * 0.5f, sy + r + 6.f);
            dl->AddRectFilled(ImVec2(tp.x - 4.f, tp.y - 2.f), ImVec2(tp.x + iconW + ts.x + 4.f, tp.y + ts.y + 2.f),
                              IM_COL32(10, 10, 18, 225), 3.f);
            if (icon) {
                dl->AddImage(IconId(icon), ImVec2(tp.x, tp.y - 1.f), ImVec2(tp.x + ts.y + 2.f, tp.y + ts.y + 1.f));
            }
            dl->AddText(ImVec2(tp.x + iconW, tp.y), col, text.c_str());
        }
    }

    // Corner minimap: number and price inside its frame. The row under the mouse is pointed at even
    // when its device lies outside, from the edge of the frame on that side.
    void DrawRuneshapesOnMinimap() const {
        if ((!m_s.ShowRuneshapeMinimap && !m_hoveredRuneshape) || m_runeshapes.empty()) return;
        const PluginSDK::MapTransform t = ctx()->Render.GetMiniMapTransform();
        if (!t.IsVisible || m_miniMapHalf.x <= 0.f || m_miniMapHalf.y <= 0.f) return;
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        const PluginSDK::Entity player = ctx()->Entities.GetPlayer();
        if (!dl || !player.IsValid) return;
        const bool largeMapOpen = ctx()->Render.GetLargeMapTransform().IsVisible;
        const PluginSDK::PriceRates rates = ctx()->Prices.GetRates();
        const float scale = m_s.RuneshapeHudScale;
        for (const auto& [rs, pos] : RuneshapeMarkers(rates)) {
            const bool hovered = rs->Device.entityId == m_hoveredRuneshape;
            if (!hovered && !m_s.ShowRuneshapeMinimap) continue;
            float sx = 0.f, sy = 0.f;
            if (!ctx()->Render.GridToMiniMap(pos.GridX, pos.GridY, pos.TerrainZ - player.TerrainHeight, sx, sy)) continue;
            const float r = (hovered ? 10.f : 7.5f) * scale;
            const float dx = sx - t.CenterX, dy = sy - t.CenterY;
            const float over = (std::max)(std::abs(dx) / m_miniMapHalf.x, std::abs(dy) / m_miniMapHalf.y);
            if (over > 1.f) {
                if (!hovered) continue;
                sx = t.CenterX + dx / over;
                sy = t.CenterY + dy / over;
            }
            const ImVec4 color = RuneshapeColor(*rs, rates);
            const ImU32 col = ImGui::ColorConvertFloat4ToU32(color);
            if (hovered && !largeMapOpen) PointAtRuneshape(dl, ImVec2(sx, sy), r, col);
            DrawRuneshapeBadge(dl, ImVec2(sx, sy), r, rs->Number, color);
            const SlotPromise promise = SlotPromiseOf(*rs);
            DrawPromiseRing(dl, ImVec2(sx, sy), r, promise);
            if (const auto* reroll = RerollOf(*rs)) DrawRerollMark(dl, ImVec2(sx + r * 0.85f, sy - r * 0.85f), r * 0.42f, reroll->Is);
            if (rs->BestChaos <= 0.f) continue;
            const std::string price = FormatRuneshapePrice(ShownChaos(*rs), rates);
            const float size = ImGui::GetFontSize() * 0.8f * scale;
            const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.f, price.c_str());
            const ImVec2 tp(sx - ts.x * 0.5f, sy + r + 2.f);
            dl->AddRectFilled(ImVec2(tp.x - 2.f, tp.y), ImVec2(tp.x + ts.x + 2.f, tp.y + ts.y),
                              IM_COL32(10, 10, 18, 200), 2.f);
            dl->AddText(ImGui::GetFont(), size, tp, col, price.c_str());
        }
    }

    // The map's modifiers about Remnants, e.g. "+1 Verisium Remnant with at least 7 Rune slots".
    // `promised`: one of them adds or promises a single Remnant of its own.
    std::string RemnantMods(bool& promised) {
        std::string out;
        promised = false;
        for (const auto& m : ctx()->Game.GetAreaMods()) {
            const std::string id = AsciiLower(m.statId), text = AsciiLower(m.text);
            if (id.find("remnant") == std::string::npos && text.find("remnant") == std::string::npos) continue;
            if (id.find("at_least_1_expedition2_remnant_with_at_least_x_slots") != std::string::npos) m_promisedSlots = static_cast<int>(m.value);
            if (id.find("expedition2_remnants_have_at_least_x_slots") != std::string::npos) m_leastSlots = static_cast<int>(m.value);
            out += " [" + m.statId + "=" + std::to_string(m.value) + " " + m.text + "]";
            if (id.find("at_least_1_expedition2_remnant") != std::string::npos ||
                text.find("remnant with at least") != std::string::npos) promised = true;
        }
        return out;
    }

    // The Remnant that "+1 with at least N slots" made keeps N slots or more through every reroll.
    // So it is among those never seen with fewer: when a single one is left, that is it. With several
    // it is likely the one with the lowest id of all Remnants, as on the maps recorded so far (two on
    // Dec 28); nothing in the game's data says so.
    enum class SlotPromise { None, Maybe, Likely, Sure };
    SlotPromise SlotPromiseOf(const RuneshapeEntry& rs) const {
        const auto fits = [&](const RuneshapeEntry& r) {
            const auto it = m_runeshapeOffers.find(r.Device.entityId);
            return it != m_runeshapeOffers.end() && it->second.LeastHoles >= m_promisedSlots;
        };
        if (m_promisedSlots <= 0 || rs.Device.completed || !fits(rs)) return SlotPromise::None;
        bool single = true, lowest = true;
        for (const auto& other : m_runeshapes) {
            if (&other == &rs) continue;
            if (other.Device.holeCount <= 0 || fits(other)) single = false;   // not read yet, or fits as well
            if (other.Device.entityId < rs.Device.entityId) lowest = false;
        }
        return single ? SlotPromise::Sure : lowest ? SlotPromise::Likely : SlotPromise::Maybe;
    }

    std::string PromiseText(SlotPromise promise) const {
        if (promise == SlotPromise::None) return "";
        return std::to_string(m_promisedSlots) + (promise == SlotPromise::Sure ? "+ safe" : promise == SlotPromise::Likely ? "+ likely" : "+ ?");
    }

    static ImVec4 PromiseColor(SlotPromise promise) {
        return promise == SlotPromise::Sure   ? ImVec4(0.45f, 0.95f, 0.58f, 1.f)
             : promise == SlotPromise::Likely ? ImVec4(0.40f, 0.85f, 1.00f, 1.f) : ImVec4(1.00f, 0.72f, 0.25f, 1.f);
    }

    // Around the badge on a map.
    static void DrawPromiseRing(ImDrawList* dl, const ImVec2& at, float r, SlotPromise promise) {
        if (promise == SlotPromise::None) return;
        dl->AddCircle(at, r + 3.f, IM_COL32(0, 0, 0, 200), 32, 4.f);
        dl->AddCircle(at, r + 3.f, ImGui::ColorConvertFloat4ToU32(PromiseColor(promise)), 32, 2.f);
    }

    // Nothing known in the game's data tells the Remnant that such a modifier made from one that
    // merely has as many slots. So on these maps each Remnant is written down as first seen and again
    // after each reroll, one per scan, to find what differs.
    void RecordRemnants() {
        if (m_runeshapes.empty() || m_remnantsRecorded.size() >= m_runeshapes.size()) return;
        const auto now = std::chrono::steady_clock::now();
        if (now < m_remnantModsAt) return;
        bool promised = false;
        const std::string mods = RemnantMods(promised);
        if (!promised) {
            m_remnantModsAt = now + std::chrono::seconds(5);
            return;
        }
        for (const auto& rs : m_runeshapes) {
            if (!m_remnantsRecorded.insert(rs.Device.entityId).second) continue;
            RecordRemnant(rs.Device, "first seen; map:" + mods);
            if (m_promisedSlots > 0 && m_remnantsRecorded.size() >= m_runeshapes.size()) LogSlotPromise();
            return;
        }
    }

    // Which Remnants fit, and whether the one with the lowest id is among them: when it is not, the
    // guess in SlotPromiseOf is wrong.
    void LogSlotPromise() const {
        uint64_t lowest = UINT64_MAX;
        bool fits = false;
        std::string ids;
        for (const auto& rs : m_runeshapes) {
            const SlotPromise promise = SlotPromiseOf(rs);
            if (promise != SlotPromise::None) ids += " " + std::to_string(rs.Device.entityId) + " (" + PromiseText(promise) + ")";
            if (rs.Device.entityId > lowest) continue;
            lowest = rs.Device.entityId;
            fits = promise != SlotPromise::None;
        }
        LogExpedition("promised slots: fitting" + (ids.empty() ? std::string(" none") : ids) + "; lowest id " +
                      std::to_string(lowest) + (fits ? " fits" : " does NOT fit"));
    }

    // One Remnant as the game holds it, into config/remnant_log.txt: its states, its stats and the
    // start of each of its components.
    void RecordRemnant(const PluginSDK::Runeshape& device, const std::string& why) const {
        const std::filesystem::path file = DirectoryPath() / "config" / "remnant_log.txt";
        std::error_code ec;
        const auto size = std::filesystem::file_size(file, ec);
        if (!ec && size > 12 * 1024 * 1024) return;
        std::ofstream out(file, std::ios::app);
        if (!out) return;
        char clock[32]{};
        const std::time_t t = std::time(nullptr);
        if (const std::tm* tm = std::localtime(&t)) std::strftime(clock, sizeof(clock), "%Y-%m-%d %H:%M:%S", tm);
        out << "\n--- " << clock << " " << m_areaId << " id=" << device.entityId << " slots=" << device.holeCount
            << " rune=" << device.anchorName << " place=" << device.anchorPos << " unique=" << device.isUnique
            << " completed=" << device.completed << " " << why << "\n";
        for (const auto type : { PluginSDK::EntityType::ExpeditionMarker, PluginSDK::EntityType::ExpeditionRemnant,
                                 PluginSDK::EntityType::OtherImportant }) {
            for (const auto& e : ctx()->Game.GetSnapshot(type).Entities) {
                if (!e.IsValid || static_cast<uint64_t>(e.Id) != device.entityId) continue;
                out << "grid=(" << e.GridPositionX << "," << e.GridPositionY << ") type=" << static_cast<int>(e.EntityType)
                    << " subtype=" << static_cast<int>(e.EntitySubtype) << " state=" << static_cast<int>(e.EntityState)
                    << " rarity=" << e.Rarity << "\nstates:";
                for (const auto& [name, value] : ReadNamedStates(e)) out << " " << name << "=" << value;
                out << "\nstats:";
                if (e.Components.HasStats()) {
                    for (const auto& st : ctx()->Components.EnumerateStats(e.Components.Stats)) out << " " << st.Key << "=" << st.Value;
                }
                out << "\n";
                WriteMemory(out, "entity", e.Address, 0x100);
                WriteComponents(out, e.Address);
                WriteStations(out, e.Address, e.Components.StateMachine);
                return;
            }
        }
        out << "not listed as an entity\n";
    }

    void WriteMemory(std::ostream& out, const std::string& name, uintptr_t at, size_t size) const {
        std::vector<uint64_t> words(size / sizeof(uint64_t));
        out << name << " @" << std::hex << at << ":";
        if (at && ctx()->Memory.Read(at, words.data(), size)) {
            for (const uint64_t w : words) out << " " << w;
        } else {
            out << " unreadable";
        }
        out << std::dec << "\n";
    }

    // The slots are not in the entity: they are in an object that listens to its StateMachine, whose
    // list of listeners is at +0x20. Each entry leads to a listener, a part of that object, 0xA0 into it, and the object
    // points back at the entity from +0x10. What it points to is written down too.
    uintptr_t StationOf(uintptr_t entity, uintptr_t machine) const {
        const auto& mem = ctx()->Memory;
        uintptr_t list[2]{};
        if (!machine || !mem.Read(machine + 0x20, list, sizeof(list)) || list[1] <= list[0]) return 0;
        const size_t count = (std::min)(static_cast<size_t>((list[1] - list[0]) / sizeof(uintptr_t)), size_t{32});
        for (size_t i = 0; i < count; ++i) {
            uintptr_t entry = 0, listener = 0, owner = 0;
            if (!mem.Read(list[0] + i * sizeof(uintptr_t), &entry, sizeof(entry)) || entry < 0x10000) continue;
            if (!mem.Read(entry, &listener, sizeof(listener)) || listener < 0x10000) continue;
            if (mem.Read(listener - 0xA0 + 0x10, &owner, sizeof(owner)) && owner == entity) return listener - 0xA0;
        }
        return 0;
    }

    void WriteStations(std::ostream& out, uintptr_t entity, uintptr_t machine) const {
        const auto& mem = ctx()->Memory;
        uintptr_t list[2]{};
        if (!machine || !mem.Read(machine + 0x20, list, sizeof(list)) || list[1] <= list[0]) return;
        const size_t count = (std::min)(static_cast<size_t>((list[1] - list[0]) / sizeof(uintptr_t)), size_t{32});
        for (size_t i = 0; i < count; ++i) {
            uintptr_t entry = 0, listener = 0, owner = 0;
            if (!mem.Read(list[0] + i * sizeof(uintptr_t), &entry, sizeof(entry)) || entry < 0x10000) continue;
            if (!mem.Read(entry, &listener, sizeof(listener)) || listener < 0x10000) continue;
            const uintptr_t station = listener - 0xA0;
            if (!mem.Read(station + 0x10, &owner, sizeof(owner)) || owner != entity) {
                WriteMemory(out, "listener", listener, 0x80);
                continue;
            }
            WriteMemory(out, "station", station, 0x200);
            if (uintptr_t row = 0; mem.Read(station + 0x60, &row, sizeof(row)) && row >= 0x10000) WriteMemory(out, "inscribed", row, 0x100);
            uintptr_t fields[0x140 / sizeof(uintptr_t)]{};
            if (!mem.Read(station, fields, sizeof(fields))) continue;
            for (size_t f = 1; f < std::size(fields); ++f) {
                if (fields[f] < 0x10000000 || fields[f] >= 0x7FF000000000 || (fields[f] & 7) || fields[f] == entity) continue;
                char name[24]{};
                std::snprintf(name, sizeof(name), "station+%zx", f * sizeof(uintptr_t));
                WriteMemory(out, name, fields[f], 0x80);
            }
        }
    }

    // An entity holds a list of its components at +0x10. Their names are in its type's lookup table:
    // pairs of a name and a row in that list.
    void WriteComponents(std::ostream& out, uintptr_t entity) const {
        const auto& mem = ctx()->Memory;
        uintptr_t list[2]{}, details = 0, lookup = 0, table[2]{};
        if (!entity || !mem.Read(entity + 0x10, list, sizeof(list)) || list[1] <= list[0]) return;
        const size_t count = (std::min)(static_cast<size_t>((list[1] - list[0]) / sizeof(uintptr_t)), size_t{32});
        std::vector<std::string> names(count, "component");
        if (mem.Read(entity + 0x8, &details, sizeof(details)) && details &&
            mem.Read(details + 0x28, &lookup, sizeof(lookup)) && lookup &&
            mem.Read(lookup + 0x28, table, sizeof(table)) && table[1] > table[0]) {
            struct Named { uintptr_t Name; int64_t Row; };
            const size_t rows = (std::min)(static_cast<size_t>((table[1] - table[0]) / sizeof(Named)), size_t{64});
            for (size_t i = 0; i < rows; ++i) {
                Named row{};
                char text[33]{};
                if (!mem.Read(table[0] + i * sizeof(Named), &row, sizeof(row))) break;
                const auto at = static_cast<size_t>(static_cast<uint32_t>(row.Row));
                if (at >= count || !row.Name || !mem.Read(row.Name, text, sizeof(text) - 1)) continue;
                const std::string name(text);
                if (!name.empty() && std::all_of(name.begin(), name.end(), [](char c) { return c > 0x20 && c < 0x7F; })) names[at] = name;
            }
        }
        for (size_t i = 0; i < count; ++i) {
            uintptr_t component = 0;
            if (mem.Read(list[0] + i * sizeof(uintptr_t), &component, sizeof(component))) WriteMemory(out, names[i], component, 0x200);
        }
    }

    // Every rune device the host knows, with its place and what each reward's price and picture are.
    void DumpRuneshapes(std::ostream& out) {
        const auto devices = ctx()->Runeshape.Runeshapes();
        out << "\n=== RUNE DEVICES (" << devices.size() << ") ===\n";
        for (const auto& d : devices) {
            RecordRemnant(d, "dump button");
            out << "id=" << d.entityId << " rune=" << d.anchorName << " runeIdx=" << d.anchorRuneIdx
                << " holes=" << d.holeCount << " unique=" << d.isUnique << " completed=" << d.completed;
            const auto pos = m_runeshapePos.find(d.entityId);
            if (pos != m_runeshapePos.end()) out << " grid=(" << pos->second.GridX << "," << pos->second.GridY << ")\n";
            else out << " grid=unknown\n";
            for (const auto& reward : ctx()->Runeshape.Rewards(d.entityId)) {
                out << "    " << reward.count << "x " << reward.name << " chaos=" << reward.totalChaos
                    << " priced=" << reward.priced << " runes=" << reward.propagatingRunes
                    << " icon=" << ctx()->Prices.LookupPrice(reward.name).iconPath << "\n";
            }
        }
    }

    // ---- Expedition planner -------------------------------------------------------------------

    struct ExpMark {
        ExpPlan::Kind Kind = ExpPlan::Kind::Monster;
        float         X = 0.f;
        float         Y = 0.f;
        float         Z = 0.f;
        std::string   Model;   // the marker's model file, which tells its kind
        std::vector<std::string> Mods;   // of a relic
        int           Chest = -1;    // row of ExpChests::kTypes
        int           IconTries = 0;   // kChestIconTries once its icon is known
        bool          Caught = false;    // by the route or an explosive placed
        bool          Over = false;      // its detonator has gone off
    };

    struct ExpPoint {
        uint32_t Id = 0;
        float    X = 0.f;
        float    Y = 0.f;
        float    Z = 0.f;
        float    WorldX = 0.f;
        float    WorldY = 0.f;
    };

    static std::string AsciiLower(const std::string& text) {
        std::string out = text;
        for (char& c : out) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        return out;
    }

    static std::string AsciiLower(const std::wstring& text) {
        std::string out;
        out.reserve(text.size());
        for (const wchar_t c : text) out.push_back(c < 128 ? static_cast<char>(c) : '?');
        return AsciiLower(out);
    }

    float ExpTransferWeight(int rune) const {
        return m_s.ExpTransferWeights[rune] < 0.f ? m_s.ExpRuneWeights[rune] : m_s.ExpTransferWeights[rune];
    }

    // 0 ignores a target; 100 always goes for it.
    static float ExpTargetValue(float weight) { return weight >= 100.f ? 1000.f : weight; }

    void ClearExpedition() {
        m_expMarks.clear();
        m_expPicks.clear();
        m_expPicksOnly = false;
        m_expEncounters.clear();
        m_expHenges = {};
        m_expHengeSite.clear();
        m_expPlaced.clear();
        m_expPlacedKnown.clear();
        m_expPlacedSeen.clear();
        m_expMissing.clear();
        m_expTogether.clear();
        m_expChain.clear();
        m_expLongest = 0.f;
        m_expSpent.clear();
        ForgetExplosivesLeft();
        m_expPlacedBefore.clear();
        m_expRemnants.clear();
        m_expMarksBefore.clear();
        m_expChestKinds.clear();
        m_expChestTotals = {};
        m_expDetonators.clear();
        m_expDetonated.clear();
        m_expRemnantsNear = 0;
        m_expAdvice.clear();
        m_rerolls.clear();
        m_rerollBest.clear();
        m_rerollsLogged.clear();
        m_expHeldDevice = 0;
        m_expFrameDevice = 0;
        m_expFrameRow = 0;
        m_expRerolled = false;
        m_expSettled = false;
        m_expNewTargets = false;
        m_expReplans.clear();
        m_expStart = {};
        m_expCableGround = 2;
        m_expSolver.Cancel();
        m_expBombs.clear();
        m_expNodes.clear();
        m_expDone = 0;
        m_expPlacedAtPlan = 0;
        m_expTargetSig = 0;
        m_expSettingSig = 0;
        m_expOnlyIfBetter = false;
        m_expStatus = "";
        m_lastExpPlanTime = {};
    }

    // Every marker looks the same by path; its model tells a chest from a monster flag. An unknown
    // model counts as a monster flag, by far the commonest.
    static ExpPlan::Kind ExpKindOfModel(const std::string& model) {
        auto has = [&](const char* word) { return model.find(word) != std::string::npos; };
        if (has("heathhenge")) return ExpPlan::Kind::Henge;
        if (has("strongbox")) return ExpPlan::Kind::Strongbox;
        if (has("logbook")) return ExpPlan::Kind::Logbook;
        if (has("currency") || has("chest") || has("waystone") || has("sealed")) return ExpPlan::Kind::Chest;
        if (has("elite")) return ExpPlan::Kind::Elite;
        if (has("boss") || has("cave") || has("entrance")) return ExpPlan::Kind::Other;
        return ExpPlan::Kind::Monster;
    }

    // The name of an entity's minimap icon: the first thing in its row of the game's icon table.
    std::string MinimapIconName(const PluginSDK::Entity& e) const {
        if (!e.Components.HasMinimapIcon()) return {};
        const auto icon = ctx()->Components.ReadMinimapIcon(e.Components.MinimapIcon);
        uint64_t text = 0;
        if (!icon.Valid || !ctx()->Memory.Read(icon.DatRowAddress, &text, sizeof(text)) || !TempleDump::PlausiblePointer(text)) return {};
        std::string name;
        for (const wchar_t c : ctx()->Memory.ReadWString(static_cast<uintptr_t>(text))) {
            if (c < 32 || c > 126 || name.size() >= 64) return {};
            name += static_cast<char>(c);
        }
        return name;
    }

    // Whether no blast has reached a Verisium Sentry yet. The first time it is seen, what the game holds
    // about it goes into the log: whether its rune can be read there is not known yet.
    bool SentryIsBuried(const PluginSDK::Entity& e, bool first) const {
        const auto states = ReadNamedStates(e);
        const bool buried = std::none_of(states.begin(), states.end(), [](const auto& s) { return s.first == "activated" && s.second >= 1; });
        if (!first || !buried) return buried;
        std::string line = "sentry: id=" + std::to_string(e.Id) + " at " + std::to_string(static_cast<int>(e.GridPositionX)) + "," +
                           std::to_string(static_cast<int>(e.GridPositionY)) + ", " + AsciiLower(e.Path) + ", icon " + MinimapIconName(e) + ", states";
        for (const auto& [name, value] : states) line += " " + name + "=" + std::to_string(value);
        line += ", stats";
        if (e.Components.HasStats()) {
            for (const auto& st : ctx()->Components.EnumerateStats(e.Components.Stats)) line += " " + std::to_string(st.Key) + "=" + std::to_string(st.Value);
        }
        line += ", mods";
        for (const auto& id : ReadModAndBuffIds(e)) line += " " + id;
        LogExpedition(line);
        return true;
    }

    static constexpr int kChestIconTries = 5;

    // The type of a chest, and one line in the log for each kind of icon and model in the area.
    void ReadChestType(const PluginSDK::Entity& e, ExpMark& mark, const std::string& path, int& readsLeft) {
        const std::string& model = mark.Model.empty() ? path : mark.Model;
        if (mark.Chest < 0) mark.Chest = ExpChests::FromModel(model);
        if (readsLeft <= 0) return;
        --readsLeft;
        ++mark.IconTries;
        const std::string icon = MinimapIconName(e);
        const int type = ExpChests::FromIcon(icon);
        if (type >= 0) {
            mark.Chest = type;
            mark.IconTries = kChestIconTries;
        }
        if (m_expChestKinds.size() < 40 && m_expChestKinds.insert(icon + "|" + model).second) {
            LogExpedition("chest: " + std::string(ExpChests::kTypes[mark.Chest].Id) + ", icon " + (icon.empty() ? "unknown" : icon) + ", model " + model);
        }
    }

    // Moor of Fallen Skies: its Remnant starts without rune slots and gets one for each Runic Henge
    // blown up, of which there are eight.
    static constexpr int kHengesOnMoor = 8;
    bool OnMoorOfFallenSkies() const { return m_areaId.find("LogBook_Heath") != std::string::npos; }

    // Reads markers, detonators and placed explosives twice a second. Places are remembered, as the
    // game drops far objects; one that is gone while the player stands near it is forgotten.
    void ScanExpedition() {
        const PluginSDK::EntityType types[] = {
            PluginSDK::EntityType::ExpeditionMarker,
            PluginSDK::EntityType::ExpeditionRemnant,
            PluginSDK::EntityType::Chest,
            PluginSDK::EntityType::OtherImportant,
            PluginSDK::EntityType::Renderable,
            PluginSDK::EntityType::Unidentified,
        };
        std::unordered_set<uint32_t> seen;
        std::unordered_set<uint32_t> placedSeen;
        PluginSDK::Entity player;
        int modelReads = 40;
        bool goneNear = false;   // an explosive near the player is not there any more
        for (const auto type : types) {
            // The last three hold thousands of objects: only where there is an Expedition.
            if (type == PluginSDK::EntityType::OtherImportant && m_expMarks.empty() && m_runeshapes.empty() && !OnMoorOfFallenSkies()) return;
            const PluginSDK::Snapshot s = ctx()->Game.GetSnapshot(type);
            if (s.Player.IsValid) player = s.Player;
            for (const auto& e : s.Entities) {
                if (!e.IsValid) continue;
                const bool marker = e.EntityType == PluginSDK::EntityType::ExpeditionMarker ||
                                    e.EntityType == PluginSDK::EntityType::ExpeditionRemnant;
                // A buried Verisium Sentry is the one thing without "Expedition" in its path.
                const bool sentry = e.Path.find(L"MiscellaneousObjects/Sentinel/") != std::wstring::npos;
                if (!marker && !sentry && e.Path.find(L"xpedition") == std::wstring::npos) continue;
                const std::string path = AsciiLower(e.Path);
                auto has = [&](const char* word) { return path.find(word) != std::string::npos; };
                if (has("expeditiondetonator")) {
                    // Listed awake and asleep under two ids, it is still one detonator.
                    const bool twin = std::any_of(m_expDetonators.begin(), m_expDetonators.end(), [&](const auto& d) {
                        return d.first != e.Id && std::hypot(d.second.X - e.GridPositionX, d.second.Y - e.GridPositionY) < 5.f;
                    });
                    if (!twin) m_expDetonators[e.Id] = { e.Id, e.GridPositionX, e.GridPositionY, e.TerrainHeight, e.WorldX, e.WorldY };
                    continue;
                }
                if (has("expeditionexplosive")) {
                    if (Spent(e.Id)) continue;
                    if (!e.IsSleeping && !has("fuse") && !has("indicator")) {
                        placedSeen.insert(e.Id);
                        m_expPlacedKnown[e.Id] = { e.Id, e.GridPositionX, e.GridPositionY, e.TerrainHeight, e.WorldX, e.WorldY };
                    }
                    continue;
                }
                if (has("expedition2encounter")) {
                    // Remnants come from the rune list, but one without any slot may be missing there.
                    if (OnMoorOfFallenSkies()) m_expEncounters[e.Id] = { e.Id, e.GridPositionX, e.GridPositionY, e.TerrainHeight, e.WorldX, e.WorldY };
                    continue;
                }
                if (has("indicator")) continue;

                ExpPlan::Kind kind = ExpPlan::Kind::Monster;
                std::string model;
                std::vector<std::string> mods;
                const auto known = m_expMarks.find(e.Id);
                const auto readModel = [&] {
                    if (!e.Components.HasAnimated() || modelReads <= 0) return;
                    --modelReads;
                    const auto animated = ctx()->Components.ReadAnimated(e.Components.Animated);
                    if (animated.Valid) model = AsciiLower(animated.Path);
                };
                if (sentry) {
                    if (!SentryIsBuried(e, known == m_expMarks.end())) continue;
                    kind = ExpPlan::Kind::Sentry;
                    model = path;
                } else if (ExpPlan::Node own; SetOwnBlast(own, path)) {
                    kind = ExpPlan::Kind::Explodes;
                    model = path;
                    if (known == m_expMarks.end()) {
                        char text[160];
                        std::snprintf(text, sizeof(text), "explodes: %.60s at %.0f,%.0f, list %d, blast %.0f", path.c_str() + path.rfind('/') + 1,
                                      e.GridPositionX, e.GridPositionY, static_cast<int>(type), own.Blast);
                        LogExpedition(text);
                    }
                } else if (known != m_expMarks.end() && known->second.Kind == ExpPlan::Kind::Henge) {
                    kind = ExpPlan::Kind::Henge;
                    model = known->second.Model;
                } else if (has("heathhenge")) {
                    kind = ExpPlan::Kind::Henge;
                } else if (e.EntityType == PluginSDK::EntityType::ExpeditionRemnant || has("expeditionrelic")) {
                    kind = ExpPlan::Kind::Relic;
                    if (known != m_expMarks.end()) mods = known->second.Mods;
                    if (mods.empty() && e.Components.OMP) {
                        for (const auto& mod : ctx()->Components.EnumerateMonsterMods(e.Components.OMP)) {
                            mods.push_back(mod.Id);
                            m_s.ExpRelicMods.try_emplace(mod.Id, 0.f);   // gives it a slider
                        }
                    }
                    if (OnMoorOfFallenSkies()) {
                        if (known != m_expMarks.end()) model = known->second.Model;
                        if (model.empty()) readModel();
                        const bool named = std::any_of(mods.begin(), mods.end(), [](const std::string& mod) {
                            return AsciiLower(mod).find("runichenge") != std::string::npos;
                        });
                        if (named || ExpKindOfModel(model) == ExpPlan::Kind::Henge) kind = ExpPlan::Kind::Henge;
                    }
                } else if (has("subareaentrance")) {
                    kind = ExpPlan::Kind::Other;
                } else if (marker) {
                    if (known != m_expMarks.end() && !known->second.Model.empty()) {
                        kind = known->second.Kind;
                        model = known->second.Model;
                    } else {
                        readModel();
                        kind = ExpKindOfModel(model);
                    }
                } else if (type == PluginSDK::EntityType::Chest && !has("shatterable")) {
                    if (e.IsChestOpened) continue;
                    kind = ExpKindOfModel(path);
                    if (kind == ExpPlan::Kind::Monster || kind == ExpPlan::Kind::Other) kind = ExpPlan::Kind::Chest;
                } else {
                    continue;
                }
                seen.insert(e.Id);
                ExpMark mark{ kind, e.GridPositionX, e.GridPositionY, e.TerrainHeight, std::move(model), std::move(mods) };
                if (kind == ExpPlan::Kind::Chest) {
                    if (known != m_expMarks.end() && known->second.Chest >= 0) {
                        mark.Chest = known->second.Chest;
                        mark.IconTries = known->second.IconTries;
                        mark.Caught = known->second.Caught;
                    }
                    if (mark.IconTries < kChestIconTries) ReadChestType(e, mark, path, modelReads);
                }
                m_expMarks[e.Id] = std::move(mark);
            }
        }
        if (player.IsValid) {
            std::erase_if(m_expMarks, [&](const auto& entry) {
                return !seen.count(entry.first) &&
                       std::hypot(entry.second.X - player.GridPositionX, entry.second.Y - player.GridPositionY) < 100.f;
            });
            const auto away = [&](const ExpPoint& p) {
                return std::hypot(p.X - player.GridPositionX, p.Y - player.GridPositionY);
            };
            const bool still = std::hypot(m_expPlayerX - player.GridPositionX, m_expPlayerY - player.GridPositionY) < 1.f;
            goneNear = ExpPlan::ForgetTakenBack(m_expPlacedKnown, placedSeen, m_expPlacedSeen, player.GridPositionX,
                                                player.GridPositionY, still);
            m_expPlacedSeen = placedSeen;
            if (!placedSeen.empty()) {
                const uint32_t newest = *std::max_element(placedSeen.begin(), placedSeen.end());
                for (const uint32_t id : placedSeen) m_expTogether[id] = (std::max)(m_expTogether[id], newest);
            }
            // Listed again, or too far away to be listed: not missing.
            for (const auto& [id, p] : m_expPlacedKnown) {
                if (placedSeen.count(id) || away(p) >= 80.f) m_expMissing.erase(id);
                else ++m_expMissing[id];
            }
            m_expPlayerX = player.GridPositionX;
            m_expPlayerY = player.GridPositionY;
        }
        // Entity ids count up, so the ids give the order of placing.
        std::vector<ExpPoint> placed;
        for (const auto& [id, p] : m_expPlacedKnown) {
            if (!m_expUndone.count(id)) placed.push_back(p);
        }
        std::sort(placed.begin(), placed.end(), [](const ExpPoint& a, const ExpPoint& b) { return a.Id < b.Id; });
        const float longest = m_expLongest > 0.f ? m_expLongest * 1.05f : 1e9f;
        const auto takeOut = [&](int i) {
            const ExpPoint& p = placed[static_cast<size_t>(i)];
            LogExpedition("taken back: explosive " + std::to_string(i + 1) + " of " + std::to_string(placed.size()) + " at " +
                          std::to_string(std::lround(p.X)) + "," + std::to_string(std::lround(p.Y)));
            m_expUndone.insert(p.Id);
            if (!placedSeen.count(p.Id)) m_expPlacedKnown.erase(p.Id);
            placed.erase(placed.begin() + i);
        };
        // The game takes back the explosive placed last.
        if (const int left = ReadExplosivesLeft(static_cast<int>(placed.size())); left >= 0) {
            if (m_expTakenBack.Observe(left, placed.empty() ? 0 : placed.back().Id)) takeOut(static_cast<int>(placed.size()) - 1);
            const bool trusted = m_expCounter.Trusted();
            const int there = m_expCounter.Observe(left, static_cast<int>(placed.size()), m_expEstimate);
            if (!trusted && m_expCounter.Trusted()) {
                LogExpedition("explosives by the game: " + std::to_string(m_expCounter.Total()) + ", by the map: " + std::to_string(m_expEstimate));
                if (m_expCounter.Total() != m_expEstimate) {
                    m_expReplanNow = true;
                    m_expReplanWhy = "the game's number of explosives";
                }
            }
            if (there >= 0) {
                while (static_cast<int>(placed.size()) > there) takeOut(ExpPlan::ReplacedOne(placed, m_expStart, placedSeen, m_expMissing, m_expTogether, longest, true));
            }
        }
        // One taken back while another was placed right after it. When they go off, their targets go first.
        for (int i = 0; (i = ExpPlan::ReplacedOne(placed, m_expStart, placedSeen, m_expMissing, m_expTogether, longest, false)) >= 0;) takeOut(i);
        // They went off if a target they had caught is gone too, else it was an undo.
        if (goneNear || placed.size() < m_expPlacedBefore.size()) {
            const bool wentOff = std::any_of(m_expMarksBefore.begin(), m_expMarksBefore.end(), [&](const auto& mark) {
                return !m_expMarks.count(mark.first) &&
                       std::any_of(m_expPlacedBefore.begin(), m_expPlacedBefore.end(), [&](const ExpPoint& p) {
                           return std::hypot(p.X - mark.second.X, p.Y - mark.second.Y) <= m_expEffBlastRadius;
                       });
            });
            if (wentOff && m_expStart.Id != 0) {
                m_expDetonated.insert(m_expStart.Id);
                m_expSpent.insert(m_expSpent.end(), m_expPlacedBefore.begin(), m_expPlacedBefore.end());
                for (const auto& [id, p] : m_expPlacedKnown) m_expSpent.push_back(p);
                m_expPlacedKnown.clear();   // the rest of the chain goes with them
                m_expMissing.clear();
                ForgetExplosivesLeft();
                placed.clear();
            }
        }
        if (placed.size() != m_expPlacedBefore.size()) {
            LogExpedition("explosives " + std::to_string(m_expPlacedBefore.size()) + ">" + std::to_string(placed.size()) + " listed=" +
                          std::to_string(placedSeen.size()) + " total=" + std::to_string(m_expEffCharges) +
                          (m_expCounter.Trusted() ? " (game)" : " (estimate)") + " taken back=" + std::to_string(m_expUndone.size()));
        }
        const bool more = placed.size() == m_expPlacedBefore.size() + 1;
        m_expPlacedBefore = placed;
        m_expMarksBefore = m_expMarks;
        m_expPlaced = std::move(placed);
        if (more) LearnFromPlaced();
    }

    // Explosives go off one after another and stay listed until then. Ids count up, so those placed
    // for the next detonator have higher ones.
    bool Spent(uint32_t id) const {
        return std::any_of(m_expSpent.begin(), m_expSpent.end(), [&](const ExpPoint& p) { return id <= p.Id; });
    }

    void ForgetExplosivesLeft() {
        m_expCounter.Reset();
        m_expTakenBack.Reset();
        m_expCounterTries = 0;
        m_expUndone.clear();
    }

    // "" or not a number: -1.
    static int SmallNumber(const std::string& text) {
        if (text.empty() || text.size() > 2 || text.find_first_not_of("0123456789") != std::string::npos) return -1;
        return std::stoi(text);
    }

    // The number the game shows beside its undo button; -1 while it is not on screen or not found.
    // No name of that control is known, so it is searched by its text and its place.
    int ReadExplosivesLeft(int placed) {
        if (m_expStart.Id == 0 || !ctx()->Ui.HasFindElements()) return -1;
        const PluginSDK::ScreenSize screen = ctx()->Game.GetScreenSize();
        if (screen.Height < 100.f) return -1;
        const auto inPlace = [&](uintptr_t node) {
            float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
            if (!ctx()->Ui.ComputeScreenRect(node, x, y, w, h)) return false;
            // In heights of the screen, as the game scales its bars by that. Seen at 1920 wide; on a
            // wider screen it keeps its distance from either the middle or the right edge.
            const float mid = x + w * 0.5f, up = (screen.Height - (y + h * 0.5f)) / screen.Height;
            const float right = (screen.Width - mid) / screen.Height, middle = (mid - screen.Width * 0.5f) / screen.Height;
            return std::fabs(up - 0.128f) < 0.05f && (std::fabs(right - 0.589f) < 0.06f || std::fabs(middle - 0.303f) < 0.06f);
        };
        if (m_expCounterAt) {
            const int left = ctx()->Ui.IsVisible(m_expCounterAt) ? SmallNumber(ctx()->Ui.GetStringId(m_expCounterAt)) : -1;
            if (left >= 0 && inPlace(m_expCounterAt)) {
                m_expCounterTries = 0;
                return left;
            }
            // Kept: the game shows and hides the same control.
        }
        // A search reads much of the game's interface, so it runs seldom.
        const auto now = std::chrono::steady_clock::now();
        if (now - m_expCounterSearch < std::chrono::milliseconds(m_expCounterTries < 16 ? 500 : m_expCounterTries < 80 ? 1000 : 10000)) return -1;
        m_expCounterSearch = now;
        const int total = m_expCounter.Trusted() ? m_expCounter.Total() : m_expEstimate;
        const int number = ExpPlan::NumberToTry(m_expCounterTries, (std::max)(0, total - placed));
        ++m_expCounterTries;
        uintptr_t found = 0;
        for (const uintptr_t node : ctx()->Ui.FindElements(0, std::to_string(number), PluginSDK::UiMatchKind::StringId, 20, true, 16)) {
            if (!inPlace(node)) continue;
            // The same text can sit in a control and in its child: the deeper one comes later.
            found = node;
        }
        if (found) m_expCounterAt = found;
        return found ? number : -1;
    }

    // Blast radius, distance and number of explosives after the map's own modifiers.
    void ComputeExpeditionLimits(bool grand) {
        m_expModRadiusPct = 0;
        m_expModPlacePct  = 0;
        m_expModChargePct = 0;
        int flatCharges = 0;
        float area = 1.f;   // more area of effect is less radius: it grows with the square
        bool single = false;
        std::string seen;
        if (m_s.ExpAutoScaleMods) {
            for (const auto& m : ctx()->Game.GetAreaMods()) {
                const std::string id  = AsciiLower(m.statId);
                const std::string txt = AsciiLower(m.text);
                auto either = [&](const char* inId, const char* inText) {
                    return id.find(inId) != std::string::npos || txt.find(inText) != std::string::npos;
                };
                if (!either("expedition_expl", "explosive") && !either("expedition_maximum_placement", "placement range")) continue;
                seen += " " + (m.statId.empty() ? std::string("mod") : m.statId) + "=" + std::to_string(m.value);
                if (txt.find("number of explosives is one") != std::string::npos ||
                    txt.find("huge explosive") != std::string::npos) {
                    single = true;
                } else if (either("area_of_effect", "area of effect")) {
                    area *= 1.f + static_cast<float>(m.value) / 100.f;
                } else if (either("radius", "explosive radius")) {
                    m_expModRadiusPct += m.value;
                } else if (either("placement", "placement range") || either("explosives_range", "placement distance")) {
                    m_expModPlacePct += m.value;
                } else if (either("expedition_explosives", "number of expedition explosives") ||
                           either("number_of_explosive", "additional explosive")) {
                    if (id.find("+%") != std::string::npos || txt.find('%') != std::string::npos) m_expModChargePct += m.value;
                    else flatCharges += m.value;
                }
            }
        }
        auto scaled = [](float base, int pct) { return base * (1.f + static_cast<float>(pct) / 100.f); };
        m_expEffBlastRadius = (std::max)(10.f, scaled(grand ? m_s.ExpBlastSize : m_s.ExpMapBlastSize, m_expModRadiusPct) * std::sqrt((std::max)(0.f, area)));
        m_expEffPlaceDist   = (std::max)(20.f, scaled(grand ? m_s.ExpPlaceRange : m_s.ExpMapPlaceRange, m_expModPlacePct));
        char limits[96];
        std::snprintf(limits, sizeof(limits), "%s: radius %.1f, distance %.1f, mods:", grand ? "Grand Expedition" : "normal map",
                      m_expEffBlastRadius, m_expEffPlaceDist);
        seen = limits + (seen.empty() ? " none" : seen);
        if (seen != m_expLimitsLogged) {
            m_expLimitsLogged = seen;
            LogExpedition(seen);
        }
        const int base = (grand ? m_s.ExpGrandCharges : m_s.ExpCharges) + flatCharges;
        m_expEffCharges = single ? 1
            : std::clamp(static_cast<int>(std::floor(scaled(static_cast<float>(base), m_expModChargePct) + 0.01f)), 1, 60);
        m_expEstimate = m_expEffCharges;
        if (m_expCounter.Trusted()) m_expEffCharges = m_expCounter.Total();
    }

    // Draws the route to an expensive reward, the more the dearer it is: 20 for 0.01 Divine, 1000 for 1,
    // never over 2000. An equal bonus for all would tell nothing apart once most rewards count.
    static float ExpensiveBonus(float divines) { return divines > 0.f ? 2000.f * divines / (divines + 1.f) : 0.f; }

    void LoadRecipesOnce() {
        if (m_expRecipesAsked) return;
        m_expRecipesAsked = true;
        std::ifstream in(DirectoryPath().parent_path().parent_path() / "Resources" / "runeshape" / "expedition2_recipes.json", std::ios::binary);
        const std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        m_expRunesOfRewards = ExpRecipes::Parse(json);
        LogExpedition("recipes read: " + std::to_string(m_expRunesOfRewards.size()));
    }

    // The runes a Remnant has with one of its rewards.
    uint64_t OwnRunes(const RuneshapeEntry& rs, int row) const { return RunesWith(rs, row).Mask; }

    struct RuneSet {
        uint64_t         Mask = 0;
        std::vector<int> Slots;   // in the order of the combination; -1 = not known
    };

    const RuneSet& RunesWith(const RuneshapeEntry& rs, int row) const {
        ExpRecipes::Offer offer;
        offer.Anchor = rs.Device.anchorRuneIdx;
        offer.AnchorPos = rs.Device.anchorPos;
        if (row >= 0) {
            const auto& reward = rs.Rewards[row];
            offer.Name = reward.name;
            offer.Count = reward.count;
            offer.Size = reward.recipeSize;
            offer.Golden = ExpPlan::RuneMask(reward.propagatingRunes);
        }
        // Asked for in every frame, so each answer is kept.
        std::string key = std::to_string(m_expRunesOfRewards.size()) + '|' + std::to_string(offer.Anchor) + '|' +
                          std::to_string(offer.AnchorPos) + '|' + std::to_string(offer.Golden) + '|' +
                          std::to_string(offer.Count) + '|' + std::to_string(offer.Size) + '|' + offer.Name;
        const auto kept = m_expRuneSets.find(key);
        if (kept != m_expRuneSets.end()) return kept->second;
        if (m_expRuneSets.size() > 2000) m_expRuneSets.clear();
        RuneSet set;
        set.Mask = ExpRecipes::RunesOf(m_expRunesOfRewards, offer, &set.Slots);
        if (set.Slots.empty() && row >= 0) {   // no such combination: the golden runes, then dark slots
            for (int r = 0; r < ExpPlan::kRuneCount; ++r) {
                if (offer.Golden >> r & 1) set.Slots.push_back(r);
            }
            if (offer.Size > static_cast<int>(set.Slots.size())) set.Slots.resize(offer.Size, -1);
        }
        return m_expRuneSets.emplace(std::move(key), std::move(set)).first->second;
    }

    // The settings' weights of these runes together. The same rune twice counts once.
    float RuneWeights(uint64_t runes) const {
        float sum = 0.f;
        for (int r = 0; r < ExpPlan::kRuneCount; ++r) {
            if (runes >> r & 1) sum += m_s.ExpRuneWeights[r];
        }
        return sum;
    }

    // The rune weight of the planned route: what the rewards taken bring, and what is carried to them.
    std::pair<float, float> PlannedRuneWeight() const {
        float own = 0.f, carried = 0.f;
        for (const auto& rs : m_runeshapes) {
            const ExpAdvice* advice = AdviceFor(rs);
            if (!advice || !advice->OnRoute) continue;
            const uint64_t has = OwnRunes(rs, ShownReward(rs));
            own += RuneWeights(has);
            for (int r = 0; r < ExpPlan::kRuneCount; ++r) {
                if ((advice->Carried & ~has) >> r & 1) carried += ExpTransferWeight(r);
            }
        }
        return { own, carried };
    }

    // The value of a combination of `used` runes by its waves, its runes and the price of its reward.
    ExpPlan::Option CombinationOption(int used, uint64_t own, float divines, bool expensive) const {
        ExpPlan::Option o;
        o.Receives = std::clamp(static_cast<float>(used) / 4.f, 0.5f, 3.f);
        o.Value = ExpTargetValue(m_s.ExpWeightRemnant) + m_s.ExpWeightRemnant * (o.Receives - 1.f);
        o.Own = own;
        o.Value += RuneWeights(own) * o.Receives;
        // Half of it for a reward that is not expensive enough to go first, so that golden runes do.
        o.Value += (expensive ? 1.f : 0.5f) * ExpensiveBonus(divines);
        return o;
    }

    // What a Remnant brings with one of its rewards (-1: not known which). The route and the suggested
    // reward both go by this. Each rune of a combination brings one more wave, whose monsters drop loot
    // besides the reward and gain from every rune there, its own or carried; the Remnant weight stands
    // for four.
    ExpPlan::Option RewardOption(const RuneshapeEntry& rs, int row, float divineInChaos, bool expensive) const {
        const int used = row >= 0 && rs.Rewards[row].recipeSize > 0 ? rs.Rewards[row].recipeSize : rs.Device.holeCount;
        ExpPlan::Option o = CombinationOption(used, OwnRunes(rs, row), row >= 0 && divineInChaos > 0.f ? rs.Rewards[row].totalChaos / divineInChaos : 0.f, expensive);
        if (row >= 0) o.Carries = ExpPlan::RuneMask(rs.Rewards[row].propagatingRunes);
        // On the scale of the prices: 100 is worth as much as the dearest reward there can be.
        if (m_s.ExpRewardsLeadRoute) o.Value += RewardPriority(rs, row) * 20.f;
        return o;
    }

    // The priority the player gave to a reward, 0 for none.
    float RewardPriority(const RuneshapeEntry& rs, int row) const {
        if (row < 0) return 0.f;
        return ExpRewards::PriorityOf(m_s.ExpRewardPriorities, rs.Rewards[row].name, rs.Rewards[row].recipeSize);
    }

    // The rewards to choose from: those `shown` (empty = all). Only those with the highest priority when
    // any has one, else the dearest alone when it is expensive enough to go first.
    std::vector<int> RewardChoices(const RuneshapeEntry& rs, float divineInChaos, const std::vector<bool>& shown, bool& expensive) const {
        std::vector<int> rows;
        for (size_t i = 0; i < rs.Rewards.size(); ++i) {   // dearest first
            if (shown.empty() || (i < shown.size() && shown[i])) rows.push_back(static_cast<int>(i));
        }
        float highest = 0.f;
        for (const int row : rows) highest = (std::max)(highest, RewardPriority(rs, row));
        if (highest > 0.f) {
            std::erase_if(rows, [&](int row) { return RewardPriority(rs, row) < highest; });
            expensive = false;
            return rows;
        }
        const float dearest = rows.empty() ? 0.f : rs.Rewards[rows.front()].totalChaos;
        expensive = m_s.ExpPrioritizeExpensive && divineInChaos > 0.f && dearest > 0.f && dearest >= m_s.ExpMinDivPriority * divineInChaos;
        if (expensive) rows.resize(1);
        return rows;
    }

    // A Remnant as a target of the route, with every reward it can be taken with.
    ExpPlan::Node RemnantNode(const RuneshapeEntry& rs, float divineInChaos) const {
        ExpPlan::Node n;
        n.Type = ExpPlan::Kind::Remnant;
        n.EntityId = rs.Device.entityId;
        n.Size = static_cast<float>((std::max)(1, rs.Device.holeCount));
        bool expensive = false;
        std::vector<int> rows = RewardChoices(rs, divineInChaos, ListedRewards(rs), expensive);
        const int picked = PickedReward(rs);
        if (picked >= 0) {
            expensive = m_s.ExpPrioritizeExpensive && divineInChaos > 0.f && rs.Rewards[picked].totalChaos >= m_s.ExpMinDivPriority * divineInChaos;
            rows.assign(1, picked);
        }
        if (picked < 0 && Rerolled(rs)) rows.assign(1, ShownReward(rs));
        if (rows.empty()) rows.push_back(-1);
        for (const int row : rows) n.Options.push_back(RewardOption(rs, row, divineInChaos, expensive));
        // The best of each, for what a route could still find there.
        n.Own = ~uint64_t{0};
        for (const auto& o : n.Options) {
            n.Value = (std::max)(n.Value, o.Value);
            n.Receives = (std::max)(n.Receives, o.Receives);
            n.Own &= o.Own;
        }
        // With an explosive beside it already, it passes on what is suggested there.
        const auto advice = m_expAdvice.find(rs.Device.entityId);
        const int taken = picked >= 0 ? picked : advice == m_expAdvice.end() ? -1 : advice->second.Reward;
        if (taken >= 0 && taken < static_cast<int>(rs.Rewards.size())) n.Carries = ExpPlan::RuneMask(rs.Rewards[taken].propagatingRunes);
        return n;
    }

    // What the runes carried to a Remnant add there, and what a golden rune adds to those after it.
    float ReceivedWorth(const ExpPlan::Option& o, uint64_t carried) const {
        float sum = 0.f;
        for (int r = 0; r < ExpPlan::kRuneCount; ++r) {
            if ((carried & ~o.Own) >> r & 1) sum += ExpTransferWeight(r) * o.Receives;
        }
        return sum;
    }
    float CarriedWorth(int rune, const RuneReach& reach) const {
        return reach.Remnants[rune] ? ExpTransferWeight(rune) * reach.Gain[rune] : 0.f;
    }

    // The reward to take at a Remnant, given the runes that are carried to it already and what comes
    // after it. The same rune does not stack, so it carries only what is new, and only to Remnants
    // that do not have it themselves.
    // `shown`: only these rows can be taken; empty = all.
    ExpAdvice AdviseReward(const RuneshapeEntry& rs, uint64_t carried, const RuneReach& reach, float divineInChaos,
                           const std::vector<bool>& shown = {}) const {
        ExpAdvice best;
        best.Carried = carried;
        best.Reach = reach;
        const std::vector<int> rows = RewardChoices(rs, divineInChaos, shown, best.Expensive);
        float bestGain = -1e9f;
        for (const int row : rows) {
            const ExpPlan::Option o = RewardOption(rs, row, divineInChaos, best.Expensive);
            const uint64_t fresh = o.Carries & ~carried;
            float gain = o.Value + ReceivedWorth(o, carried);
            for (int r = 0; r < ExpPlan::kRuneCount; ++r) {
                if (fresh >> r & 1) gain += CarriedWorth(r, reach);
            }
            if (gain <= bestGain) continue;
            bestGain = gain;
            best.Reward = row;
            best.Worth = gain;
            best.Priority = RewardPriority(rs, row);
            best.Carries = fresh;
        }
        for (int r = 0; r < ExpPlan::kRuneCount; ++r) {
            if (best.Carries >> r & 1) best.Later = (std::max)(best.Later, reach.Remnants[r]);
        }
        return best;
    }

    // Which rewards the game's own list showed for a Remnant; empty while that is not known. It names
    // only what the player has discovered.
    std::vector<bool> ListedRewards(const RuneshapeEntry& rs) const {
        std::vector<bool> shown;
        const auto listed = m_runeshapeListed.find(rs.Device.entityId);
        if (listed == m_runeshapeListed.end()) return shown;
        for (const auto& reward : rs.Rewards) shown.push_back(listed->second.count(RuneshapeLabel(reward)) > 0);
        if (std::find(shown.begin(), shown.end(), true) == shown.end()) shown.clear();
        return shown;
    }

    // Goes through the explosives on the ground and the route after them, in order.
    void AdviseExpedition() {
        if (m_expBombs.empty() && m_expSolver.Running()) return;   // the last advice stands until the route is ready
        struct Target { uint64_t Remnant = 0; float Receives = 0.f; };
        struct Stage { std::vector<Target> Targets; ExpPlan::Bomb* Bomb = nullptr; };
        std::vector<Stage> stages;
        std::unordered_set<uint64_t> taken;
        for (const auto& blast : PlacedBlasts()) {
            Stage stage;
            for (const auto& [id, n] : m_expRemnants) {
                if (!InBlast(blast, n.X, n.Y) || !taken.insert(id).second) continue;
                stage.Targets.push_back({ id, n.Receives });
            }
            stages.push_back(std::move(stage));
        }
        for (size_t i = m_expDone; i < m_expBombs.size(); ++i) {
            Stage stage;
            stage.Bomb = &m_expBombs[i];
            for (const size_t row : m_expBombs[i].Hits) {
                const ExpPlan::Node& n = m_expNodes[row];
                if (n.Type == ExpPlan::Kind::Remnant && !taken.insert(n.EntityId).second) continue;
                stage.Targets.push_back({ n.Type == ExpPlan::Kind::Remnant ? n.EntityId : 0, n.Receives });
            }
            stages.push_back(std::move(stage));
        }

        m_expAdvice.clear();
        const float divine = ctx()->Prices.GetRates().divineInChaos;
        std::unordered_map<uint64_t, const RuneshapeEntry*> entries;
        for (const auto& rs : m_runeshapes) {
            entries[rs.Device.entityId] = &rs;
            m_expAdvice[rs.Device.entityId] = AdviseReward(rs, 0, {}, divine, ListedRewards(rs));   // off the route: the dearest
        }
        // What a Remnant has itself depends on the reward taken there, and that on what comes after it:
        // begin with its own rune alone and repeat until the suggestions agree.
        std::unordered_map<uint64_t, uint64_t> own;
        for (const auto& [id, rs] : entries) own[id] = OwnRunes(*rs, PickedReward(*rs));
        for (int pass = 0; pass < 4; ++pass) {
            const auto before = own;
            AdviseStages(stages, entries, own, divine);
            if (own == before) break;
        }
        AdviseRerolls(divine);
    }

    // Asks for the price of every reward a reroll can give, a few in each frame; again after ten minutes.
    void PriceRerolls() {
        if (!m_s.ExpRerollAdvice || m_runeshapes.empty() || m_expRunesOfRewards.empty() || !ctx()->Prices.GetStatus().loaded) return;
        const auto now = std::chrono::steady_clock::now();
        if (m_rerollKeys.size() != m_expRunesOfRewards.size()) {
            m_rerollKeys.clear();
            for (const auto& r : m_expRunesOfRewards) m_rerollKeys.push_back(ExpRewards::KeyOf(r.Name, static_cast<int>(r.Runes.size())));
            m_rerollUnits.assign(m_rerollKeys.size(), 0.f);
            m_rerollPriced = 0;
            m_rerollsPriced = false;
        }
        if (m_rerollsPriced && now < m_rerollPricesAt) return;
        for (int left = 4; left > 0 && m_rerollPriced < m_rerollKeys.size(); --left, ++m_rerollPriced) {
            const std::string& key = m_rerollKeys[m_rerollPriced];
            const auto known = ExpRewards::ByKey().find(key);
            const auto price = ctx()->Prices.LookupPrice(known == ExpRewards::ByKey().end() ? key : known->second->Name);
            m_rerollUnits[m_rerollPriced] = price.found ? price.chaos : 0.f;
        }
        if (m_rerollPriced < m_rerollKeys.size()) return;
        if (!m_rerollsPriced) {
            const auto found = std::count_if(m_rerollUnits.begin(), m_rerollUnits.end(), [](float chaos) { return chaos > 0.f; });
            LogExpedition("reroll odds: " + std::to_string(m_rerollUnits.size()) + " combinations, " + std::to_string(found) + " with a price");
        }
        m_rerollPriced = 0;
        m_rerollsPriced = true;
        m_rerollPricesAt = now + std::chrono::minutes(10);
    }

    // Which Remnants are worth a Liquid Verisium: the best reward that can be chosen now against what the
    // game may inscribe instead, with the runes carried there and the Remnants after it. One off the
    // route has to beat the least that the route takes as well, to become worth the way.
    void AdviseRerolls(float divine) {
        using ExpRerolls::Verdict;
        m_rerolls.clear();
        m_rerollBest.clear();
        m_rerollsUsed = 0;
        for (const auto& rs : m_runeshapes) m_rerollsUsed += Rerolled(rs);
        // On the Moor of Fallen Skies the henges give the Remnant its slots.
        if (!m_s.ExpRerollAdvice || !m_s.ShowExpeditionPlanner || !m_rerollsPriced || divine <= 0.f || OnMoorOfFallenSkies()) return;

        struct Outcome { ExpPlan::Option Option; int Runes = 0; };
        std::vector<Outcome> outcomes;
        for (size_t i = 0; i < m_expRunesOfRewards.size(); ++i) {
            const auto& recipe = m_expRunesOfRewards[i];
            uint64_t own = 0;
            for (const int rune : recipe.Runes) {
                if (rune >= 0) own |= uint64_t{1} << rune;
            }
            const float divines = m_rerollUnits[i] * static_cast<float>(recipe.Count) / divine;
            Outcome outcome{ CombinationOption(static_cast<int>(recipe.Runes.size()), own, divines,
                                               m_s.ExpPrioritizeExpensive && divines > 0.f && divines >= m_s.ExpMinDivPriority),
                             static_cast<int>(recipe.Runes.size()) };
            const auto priority = m_s.ExpRewardPriorities.find(m_rerollKeys[i]);
            if (m_s.ExpRewardsLeadRoute && priority != m_s.ExpRewardPriorities.end()) outcome.Option.Value += priority->second * 20.f;
            outcomes.push_back(outcome);
        }
        float least = 0.f;
        for (const auto& rs : m_runeshapes) {
            const ExpAdvice* advice = AdviceFor(rs);
            if (advice && advice->OnRoute && (least <= 0.f || advice->Worth < least)) least = advice->Worth;
        }

        std::vector<ExpRerolls::Rating> ratings;
        std::vector<uint64_t> ids;
        std::map<int, std::vector<float>> chances;   // by the slots it keeps
        for (const auto& rs : m_runeshapes) {
            if (rs.Device.completed) continue;
            ExpRerolls::Rating rating;
            if (Rerolled(rs)) {
                rating.Is = Verdict::Done;
                m_rerolls[rs.Device.entityId] = rating;
                continue;
            }
            const ExpAdvice* advice = AdviceFor(rs);
            if (!advice || PickedReward(rs) >= 0) continue;
            // Off the route only what an explosive could still catch.
            if (!advice->OnRoute && (m_expPicksOnly || (m_expStart.Id != 0 && (!m_expRemnants.count(rs.Device.entityId) ||
                                                                             static_cast<int>(m_expPlaced.size()) >= m_expEffCharges)))) continue;
            const SlotPromise promise = SlotPromiseOf(rs);
            const bool promised = promise == SlotPromise::Sure || promise == SlotPromise::Likely;
            const int keeps = (std::max)(m_leastSlots, promised ? m_promisedSlots : 0);
            auto& chance = chances[keeps];
            if (chance.empty()) chance = ExpRerolls::Chances(m_expRunesOfRewards, keeps, m_areaLevel);
            std::array<float, ExpPlan::kRuneCount> carries{};
            for (int r = 0; r < ExpPlan::kRuneCount; ++r) {
                if (!(advice->Carried >> r & 1)) carries[r] = CarriedWorth(r, advice->Reach);
            }
            std::vector<float> worth;
            for (size_t i = 0; i < outcomes.size(); ++i) {
                const auto& option = outcomes[i].Option;
                float w = option.Value + ReceivedWorth(option, advice->Carried);
                // One of its slots gets the gold border, and which one is chance too.
                for (const int rune : m_expRunesOfRewards[i].Runes) {
                    if (rune >= 0) w += carries[rune] / static_cast<float>(outcomes[i].Runes);
                }
                worth.push_back(w);
            }
            rating = ExpRerolls::Rate(chance, worth, advice->OnRoute ? advice->Worth : (std::max)(advice->Worth, least));
            rating.OnRoute = advice->OnRoute;
            // Below the player's price limit such a Remnant has little to lose. Without a limit the odds decide.
            rating.Safe = m_s.ExpRerollKeepDiv > 0.f && (promised || m_leastSlots >= kManySlots);
            rating.Is = ExpRerolls::Judge(rating, KeepsReward(rs, *advice, divine, keeps), m_s.ExpRerollEager);
            ids.push_back(rs.Device.entityId);
            ratings.push_back(rating);
        }
        const int most = m_s.ExpRerollMost > 0 ? (std::max)(0, m_s.ExpRerollMost - m_rerollsUsed) : static_cast<int>(ratings.size());
        for (const size_t i : ExpRerolls::Limit(ratings, most)) m_rerollBest.push_back(ids[i]);
        for (size_t i = 0; i < ids.size(); ++i) m_rerolls[ids[i]] = ratings[i];
        LogRerolls();
    }

    static constexpr int kManySlots = 7;   // all Remnants of a map keeping this many counts as safe

    // A reward the player does not want to lose: by its price, its number in the settings or its runes.
    // The runes do not count where every reroll gives as many.
    bool KeepsReward(const RuneshapeEntry& rs, const ExpAdvice& advice, float divine, int keeps) const {
        if (advice.Priority > 0.f) return true;
        const std::vector<bool> shown = ListedRewards(rs);
        for (size_t i = 0; i < rs.Rewards.size() && m_s.ExpRerollKeepDiv > 0.f; ++i) {
            if ((shown.empty() || shown[i]) && rs.Rewards[i].totalChaos >= m_s.ExpRerollKeepDiv * divine) return true;
        }
        const int limit = m_s.ExpRerollKeepRunes;
        return limit > 0 && keeps < limit && rs.Rewards[advice.Reward].recipeSize >= limit;
    }

    // Written when a verdict changes, to compare with what the rerolls gave.
    void LogRerolls() {
        std::map<uint64_t, std::string> now;
        std::string signature;
        for (const auto& rs : m_runeshapes) {
            const auto it = m_rerolls.find(rs.Device.entityId);
            if (it == m_rerolls.end() || it->second.Is == ExpRerolls::Verdict::Done) continue;
            const auto& rating = it->second;
            char text[96];
            std::snprintf(text, sizeof(text), "; id=%llu %s %.0f%% gain %.0f%s%s ", static_cast<unsigned long long>(rs.Device.entityId),
                          RerollWord(rating.Is), rating.Chance * 100.f, rating.Gain, rating.OnRoute ? " on route" : "", rating.Safe ? " keeps slots" : "");
            const ExpAdvice* advice = AdviceFor(rs);
            now[rs.Device.entityId] = text + (advice ? RuneshapeLabel(rs.Rewards[advice->Reward]) : std::string());
            signature += std::to_string(rs.Device.entityId) + RerollWord(rating.Is);
        }
        if (signature == m_rerollsLogged || now.empty()) return;
        m_rerollsLogged = signature;
        std::string line = "reroll advice:";
        for (const auto& [id, text] : now) line += text;
        LogExpedition(line);
    }

    static const char* RerollWord(ExpRerolls::Verdict verdict) {
        using ExpRerolls::Verdict;
        return verdict == Verdict::Keep ? "keep" : verdict == Verdict::Optional ? "optional" : verdict == Verdict::Reroll ? "reroll"
             : verdict == Verdict::Done ? "rerolled" : "";
    }

    const ExpRerolls::Rating* RerollOf(const RuneshapeEntry& rs) const {
        const auto it = m_rerolls.find(rs.Device.entityId);
        return it == m_rerolls.end() || rs.Device.completed ? nullptr : &it->second;
    }

    bool WorthReroll(const RuneshapeEntry& rs) const {
        const auto* rating = RerollOf(rs);
        return rating && rating->Is == ExpRerolls::Verdict::Reroll;
    }

    // "reroll 72%": how likely the result is better.
    std::string RerollText(const RuneshapeEntry& rs) const {
        const auto* rating = RerollOf(rs);
        if (!rating) return {};
        std::string text = RerollWord(rating->Is);
        if (rating->Is == ExpRerolls::Verdict::Optional || rating->Is == ExpRerolls::Verdict::Reroll) {
            text += " " + std::to_string(std::lround(rating->Chance * 100.f)) + "%";
        }
        return text;
    }

    static ImVec4 RerollColor(ExpRerolls::Verdict verdict) {
        using ExpRerolls::Verdict;
        return verdict == Verdict::Keep     ? ImVec4(0.40f, 0.88f, 0.45f, 1.f)
             : verdict == Verdict::Optional ? ImVec4(1.00f, 0.82f, 0.25f, 1.f)
             : verdict == Verdict::Reroll   ? ImVec4(1.00f, 0.36f, 0.32f, 1.f) : ImVec4(0.66f, 0.70f, 0.76f, 1.f);
    }

    // A coloured dot; a lock for one that was rerolled.
    static void DrawRerollMark(ImDrawList* dl, const ImVec2& c, float r, ExpRerolls::Verdict verdict, float fade = 1.f) {
        using ExpRerolls::Verdict;
        if (verdict == Verdict::None) return;
        ImVec4 color = RerollColor(verdict);
        color.w *= fade;
        const ImU32 fill = ImGui::ColorConvertFloat4ToU32(color), dark = IM_COL32(8, 9, 14, static_cast<int>(230.f * fade));
        if (verdict != Verdict::Done) {
            dl->AddCircleFilled(c, r + 1.5f, dark, 20);
            dl->AddCircleFilled(c, r, fill, 20);
            return;
        }
        const ImVec2 from(c.x - r * 0.85f, c.y - r * 0.15f), to(c.x + r * 0.85f, c.y + r);
        dl->AddRectFilled(ImVec2(from.x - 1.5f, c.y - r - 1.5f), ImVec2(to.x + 1.5f, to.y + 1.5f), dark, 2.f);
        dl->AddRect(ImVec2(c.x - r * 0.5f, c.y - r * 0.9f), ImVec2(c.x + r * 0.5f, c.y + r * 0.4f), fill, r * 0.45f, 0, (std::max)(1.f, r * 0.28f));
        dl->AddRectFilled(from, to, fill, 1.f);
    }

    // "Liquid Verisium: reroll 3, 7   off the route 5   used 1 of 4", the best first.
    void DrawRerollLine() const {
        if (m_rerolls.empty()) return;
        std::string there, off;
        for (const uint64_t id : m_rerollBest) {
            for (const auto& rs : m_runeshapes) {
                if (rs.Device.entityId != id || !WorthReroll(rs)) continue;
                std::string& list = RerollOf(rs)->OnRoute ? there : off;
                list += (list.empty() ? "" : ", ") + std::to_string(rs.Number);
            }
        }
        const ImVec4 red = RerollColor(ExpRerolls::Verdict::Reroll);
        const float gap = ImGui::GetFontSize();
        const bool spent = m_s.ExpRerollMost > 0 && m_rerollsUsed >= m_s.ExpRerollMost;
        if (there.empty() && off.empty()) ImGui::TextDisabled(spent ? "Liquid Verisium: limit reached" : "Liquid Verisium: nothing has to be rerolled");
        else if (!there.empty()) ImGui::TextColored(red, "Liquid Verisium: reroll %s", there.c_str());
        else ImGui::TextColored(red, "Liquid Verisium: off the route %s", off.c_str());
        if (!there.empty() && !off.empty()) {
            ImGui::SameLine(0.f, gap);
            ImGui::TextColored(red, "off the route %s", off.c_str());
        }
        if (m_s.ExpRerollMost > 0) {
            ImGui::SameLine(0.f, gap);
            ImGui::TextDisabled("used %d of %d", m_rerollsUsed, m_s.ExpRerollMost);
        }
    }

    // One pass of AdviseExpedition over the explosives; `own` takes the runes of what is suggested.
    template <typename Stages, typename Entries>
    void AdviseStages(const Stages& stages, const Entries& entries, std::unordered_map<uint64_t, uint64_t>& own, float divine) {
        const auto had = own;
        uint64_t carried = 0;
        for (size_t i = 0; i < stages.size(); ++i) {
            RuneReach reach;
            for (size_t k = i + 1; k < stages.size(); ++k) {
                for (const auto& target : stages[k].Targets) {
                    const auto has = had.find(target.Remnant);
                    const uint64_t runes = has == had.end() ? 0 : has->second;
                    reach.All += target.Remnant != 0;
                    for (int r = 0; r < ExpPlan::kRuneCount; ++r) {
                        if (runes >> r & 1) continue;
                        reach.Gain[r] += target.Receives;
                        reach.Remnants[r] += target.Remnant != 0;
                    }
                }
            }
            const uint64_t before = carried;
            bool known = true;
            for (const auto& target : stages[i].Targets) {
                if (!target.Remnant) continue;
                const auto rs = entries.find(target.Remnant);
                if (rs == entries.end()) {
                    known = false;
                    continue;
                }
                ExpAdvice advice = AdviseReward(*rs->second, carried, reach, divine, ListedRewards(*rs->second));
                advice.OnRoute = true;
                const int picked = PickedReward(*rs->second);
                const int chosen = picked < 0 && Rerolled(*rs->second) ? ShownReward(*rs->second) : picked;
                const int row = chosen < 0 && !Rerolled(*rs->second) ? advice.Reward : chosen;
                if (chosen >= 0) carried |= ExpPlan::RuneMask(rs->second->Rewards[chosen].propagatingRunes);
                else if (row >= 0) carried |= advice.Carries;
                own[target.Remnant] = OwnRunes(*rs->second, row);
                m_expAdvice[target.Remnant] = advice;
            }
            // The rings and the rune window show what the suggested rewards carry.
            if (stages[i].Bomb && known) stages[i].Bomb->NewRunes = carried & ~before;
        }
    }

    void UpdateExpeditionPlan() {
        const auto now = std::chrono::steady_clock::now();
        PriceRerolls();
        if (now - m_lastExpPlanTime >= std::chrono::milliseconds(500)) {
            m_lastExpPlanTime = now;
            ScanExpedition();
            LoadRecipesOnce();
            PrepareExpeditionPlan();
            AdviseExpedition();
            CountHenges();
            CountChests();
        }
        if (m_expSolver.Running() && m_expSolver.Step(std::chrono::microseconds(3000))) {
            const bool keep = m_expOnlyIfBetter && ExpPlan::KeepRoute(m_expBombs, m_expNodes, m_expScore, m_expSolver);
            m_expOnlyIfBetter = false;
            if (keep) return;
            m_expKept = false;
            m_expBombs = m_expSolver.Best().Bombs;
            PutOnGround(m_expBombs);
            m_expScore = m_expSolver.Best().Score;
            m_expNodes = m_expSolver.In().Nodes;
            m_expDone = 0;
            m_expPlacedAtPlan = m_expSolver.In().Placed.size();
            m_expStatus = m_expBombs.empty() ? "nothing in reach" : "";
            AdviseExpedition();
            CountHenges();
            CountChests();
            LogRewards();
            LogHengeOrder();
            LogPicks();
        }
    }

    // On the Moor: what each stop catches, in order, and how far it is from the Remnant.
    void LogHengeOrder() const {
        const int remnant = HengeRemnant(m_expNodes);
        if (remnant < 0) return;
        const ExpPlan::Node& r = m_expNodes[remnant];
        const auto remnants = std::count_if(m_expNodes.begin(), m_expNodes.end(),
                                            [](const ExpPlan::Node& n) { return n.Type == ExpPlan::Kind::Remnant; });
        char text[96];
        std::snprintf(text, sizeof(text), "stops: remnants=%d, the henges' one at %.0f,%.0f;", static_cast<int>(remnants), r.X, r.Y);
        std::string line = text;
        for (size_t i = 0; i < m_expBombs.size(); ++i) {
            const auto& b = m_expBombs[i];
            const bool last = std::find(b.Hits.begin(), b.Hits.end(), static_cast<size_t>(remnant)) != b.Hits.end();
            std::snprintf(text, sizeof(text), " %d%s%s(%.0f)", static_cast<int>(i) + 1, b.HitsHenge ? " henge" : "",
                          last ? " remnant" : "", std::hypot(b.X - r.X, b.Y - r.Y));
            line += text;
        }
        LogExpedition(line);
    }

    // With picks: which are ticked, and the Remnants each stop catches.
    void LogPicks() const {
        if (!m_expSolver.In().PicksOnly) return;
        std::string line = "picks:";
        for (const auto& n : m_expNodes) {
            if (n.Must) line += " " + std::to_string(n.EntityId);
        }
        line += "; stops:";
        for (size_t i = 0; i < m_expBombs.size(); ++i) {
            line += " " + std::to_string(ExpBombNumber(i));
            for (const size_t row : m_expBombs[i].Hits) {
                const ExpPlan::Node& n = m_expNodes[row];
                if (n.Type == ExpPlan::Kind::Remnant) line += (n.Must ? "=" : "=unticked ") + std::to_string(n.EntityId);
            }
        }
        LogExpedition(line);
    }

    // The height an explosive really stands at. The solver knows only that of the nearest target, and on a
    // slope the ring would then show a spot beside the one meant.
    void PutOnGround(std::vector<ExpPlan::Bomb>& bombs) const {
        const auto height = [&](float x, float y) {
            return ctx()->Terrain.GetTerrainHeight(static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y)));
        };
        // Only where the terrain agrees with what the game says of the detonator and the explosives.
        const auto agrees = [&](const ExpPoint& p) { return std::fabs(height(p.X, p.Y) - p.Z) < 25.f; };
        if (height(m_expStart.X, m_expStart.Y) == 0.f || !agrees(m_expStart) || !std::all_of(m_expPlaced.begin(), m_expPlaced.end(), agrees)) return;
        for (auto& b : bombs) b.Z = height(b.X, b.Y);
    }

    // Where the route wanted the explosive just placed, and where it is.
    void LogSuggested(const ExpPlan::Bomb& next, const ExpPoint& last) const {
        const size_t n = m_expPlaced.size();
        const ExpPoint& from = n > 1 ? m_expPlaced[n - 2] : m_expStart;
        const float around = m_walkable.Valid() ? CableWaysOver(2, m_expEffPlaceDist * 1.5f).Length(from.X, from.Y, next.X, next.Y) : ExpPlan::CableWays::kNone;
        char text[288];
        std::snprintf(text, sizeof(text), "suggested: explosive %d at %.0f,%.0f height %.0f, %.0f from the last at %.0f,%.0f, around walls %.0f; "
                      "placed at %.0f,%.0f height %.0f, %.0f away; terrain there %.0f, at the detonator %.0f for %.0f", static_cast<int>(n),
                      next.X, next.Y, next.Z, std::hypot(next.X - from.X, next.Y - from.Y), from.X, from.Y, around == ExpPlan::CableWays::kNone ? -1.f : around,
                      last.X, last.Y, last.Z, std::hypot(next.X - last.X, next.Y - last.Y),
                      ctx()->Terrain.GetTerrainHeight(static_cast<int>(last.X), static_cast<int>(last.Y)),
                      ctx()->Terrain.GetTerrainHeight(static_cast<int>(m_expStart.X), static_cast<int>(m_expStart.Y)), m_expStart.Z);
        LogExpedition(text);
    }

    // The ground at a grid position: 0 wall, 1 an edge that can only be shot over, 2 and up walkable.
    int GroundAt(float x, float y) const {
        return ZonePath::GetWalkableCell(m_walkable.Data(), m_walkable.Width(), m_walkable.Height(), m_walkable.SizeBytes(),
                                         static_cast<int>(x), static_cast<int>(y));
    }

    ExpPlan::CableWays CableWaysOver(int ground, float longest) const {
        return { m_walkable.Data(), m_walkable.Width(), m_walkable.Height(), m_walkable.SizeBytes(), ground, longest };
    }

    // An explosive just placed shows what the game allows. Where the way of its cable around the walls
    // is too long by our measure, the measure is too strict, and cables may cross more from now on.
    void LearnFromPlaced() {
        const size_t n = m_expPlaced.size();
        if (n == 0 || !m_walkable.Valid()) return;
        const ExpPoint& to = m_expPlaced.back();
        const ExpPoint& from = n > 1 ? m_expPlaced[n - 2] : m_expStart;
        const float limit = m_expEffPlaceDist * 1.03f;   // the places are rounded to whole cells
        const float straight = std::hypot(to.X - from.X, to.Y - from.Y);
        if (from.Id == 0 || straight > limit) return;
        const auto way = [&](int ground) { return CableWaysOver(ground, m_expEffPlaceDist * 1.5f).Length(from.X, from.Y, to.X, to.Y); };
        const auto text = [](float length) { return length == ExpPlan::CableWays::kNone ? std::string("none") : std::to_string(static_cast<int>(length + 0.5f)); };
        const float walked = way(2), shot = way(1);
        LogExpedition("cable: explosive " + std::to_string(n) + ", straight " + text(straight) + ", around walls " + text(walked) +
                      ", over edges " + text(shot) + ", limit " + text(m_expEffPlaceDist) + ", ground " +
                      std::to_string(GroundAt(from.X, from.Y)) + " to " + std::to_string(GroundAt(to.X, to.Y)));
        const int allowed = walked <= limit ? 2 : shot <= limit ? 1 : 0;
        if (allowed >= m_expCableGround) return;
        m_expCableGround = allowed;
        m_expReplanNow = true;
        m_expReplanWhy = "the game allows such a cable";
    }

    // Kept in the log when it changes: whether the Expedition window is there, and if not, why.
    void NoteWindow(const char* state) {
        const auto now = std::chrono::steady_clock::now();
        const auto away = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_expWindowSeen).count();
        const bool gap = m_expWindowSeen.time_since_epoch().count() != 0 && away > 400;
        m_expWindowSeen = now;
        if (m_expWindowState == state && !gap) return;
        m_expWindowState = state;
        LogExpedition(std::string("window: ") + state + (gap ? ", nothing was drawn for " + std::to_string(away) + " ms" : "") +
                      (ctx()->Game.IsForeground() ? "" : ", game not in front") +
                      ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? ", mouse button down" : ""));
    }

    void DropExpeditionRoute(const char* status) {
        m_expSolver.Cancel();
        m_expBombs.clear();
        m_expNodes.clear();
        m_expDone = 0;
        m_expPlacedAtPlan = m_expPlaced.size();
        m_expTargetSig = 0;
        m_expSettingSig = 0;
        m_expOnlyIfBetter = false;
        m_expStatus = status;
    }

    // The player is still at the explosives placed, however far these have led from the detonator.
    bool AtChain() const {
        return std::any_of(m_expPlaced.begin(), m_expPlaced.end(), [&](const ExpPoint& p) {
            return std::hypot(p.X - m_expPlayerX, p.Y - m_expPlayerY) < m_expEffPlaceDist * 3.f;
        });
    }

    // One line in config/expedition_log.txt: what the planner saw and did, to find out why a route changed.
    std::string LogExpedition(const std::string& text) const {
        const std::time_t t = std::time(nullptr);
        char clock[16]{};
        if (const std::tm* tm = std::localtime(&t)) std::strftime(clock, sizeof(clock), "%H:%M:%S", tm);
        const std::string line = std::string(clock) + "  " + text;
        const std::filesystem::path file = DirectoryPath() / "config" / "expedition_log.txt";
        std::error_code ec;
        const auto size = std::filesystem::file_size(file, ec);
        const bool full = !ec && size > 512 * 1024;
        std::ofstream out(file, full ? std::ios::trunc : std::ios::app);
        if (out) out << line << "\n";
        return line;
    }

    // The Remnants by price, whether each counts as expensive, what is suggested there and whether the
    // route takes it.
    void LogRewards() const {
        const float divine = ctx()->Prices.GetRates().divineInChaos;
        char text[64];
        std::snprintf(text, sizeof(text), "rewards: 1 Divine = %.1f Chaos, expensive from %.2f", divine, m_s.ExpMinDivPriority);
        std::string line = text;
        for (const auto& rs : m_runeshapes) {
            const auto advice = m_expAdvice.find(rs.Device.entityId);
            if (rs.Device.completed || advice == m_expAdvice.end() || advice->second.Reward < 0) continue;
            std::snprintf(text, sizeof(text), "; %.3f%s%s ", divine > 0.f ? rs.BestChaos / divine : 0.f,
                          advice->second.Priority > 0.f ? " priority" : advice->second.Expensive ? " expensive" : "", advice->second.OnRoute ? " on route" : "");
            line += text + RuneshapeLabel(rs.Rewards[advice->second.Reward]);
        }
        LogExpedition(line);
    }

    // Kept for the route window and the dump: what restarted the route, and when.
    void NoteReplan(const std::string& why) {
        m_expReplans.push_back(LogExpedition("route: " + why));
        if (m_expReplans.size() > 30) m_expReplans.erase(m_expReplans.begin());
    }

    // The Remnant that the Runic Henges give slots to: the only one there, or the one with the fewest
    // of its own. -1 without henges.
    static int HengeRemnant(const std::vector<ExpPlan::Node>& nodes) {
        int found = -1;
        bool henges = false;
        for (size_t i = 0; i < nodes.size(); ++i) {
            henges = henges || nodes[i].Type == ExpPlan::Kind::Henge;
            if (nodes[i].Type != ExpPlan::Kind::Remnant) continue;
            if (found < 0 || nodes[i].Size < nodes[found].Size) found = static_cast<int>(i);
        }
        return henges ? found : -1;
    }

    // Only what the player has ticked in the list, if anything still to go to is: the other Remnants
    // are no targets then.
    bool Picked(uint64_t remnant) const { return m_expPicks.count(remnant) > 0; }

    void TogglePick(uint64_t remnant) {
        if (!m_expPicks.erase(remnant)) m_expPicks.insert(remnant);
        PicksChanged();
    }

    struct Circle { float X = 0.f, Y = 0.f, Radius = 0.f; };

    // The blasts of each explosive placed: its own, larger beside an Oil Derrick, and
    // those of the objects it sets off.
    std::vector<std::vector<Circle>> PlacedBlasts() const {
        std::vector<ExpPlan::Node> nodes;
        for (const auto& [id, mark] : m_expMarks) {
            if (mark.Kind != ExpPlan::Kind::Explodes) continue;
            ExpPlan::Node n;
            n.X = mark.X;
            n.Y = mark.Y;
            SetOwnBlast(n, mark.Model);
            const bool twin = std::any_of(nodes.begin(), nodes.end(), [&](const ExpPlan::Node& o) {
                return std::fabs(o.X - n.X) < 1.f && std::fabs(o.Y - n.Y) < 1.f;
            });
            if (!twin) nodes.push_back(std::move(n));
        }
        std::vector<std::pair<float, float>> placed;
        for (const auto& p : m_expPlaced) placed.push_back({ p.X, p.Y });
        const auto chain = ExpPlan::FollowChain(nodes, placed, m_expEffBlastRadius);
        std::vector<std::vector<Circle>> blasts;
        for (size_t i = 0; i < chain.size(); ++i) {
            blasts.push_back({ { placed[i].first, placed[i].second, chain[i].Radius } });
            for (const size_t row : chain[i].Rows) blasts.back().push_back({ nodes[row].X, nodes[row].Y, nodes[row].Blast });
        }
        return blasts;
    }

    static bool InBlast(const std::vector<Circle>& blast, float x, float y) {
        return std::any_of(blast.begin(), blast.end(), [&](const Circle& c) { return std::hypot(x - c.X, y - c.Y) <= c.Radius; });
    }

    // Objects that explode when an explosive reaches them, by a part of their path. The radius is the
    // game's own for them (110, 80 and 60 times ten world units), in grid cells.
    static bool SetOwnBlast(ExpPlan::Node& n, const std::string& path) {
        constexpr float kToGrid = 10.f * 23.f / 250.f;
        const auto has = [&](const char* word) { return path.find(word) != std::string::npos; };
        n.Grows = has("oilwell");
        n.Blast = (n.Grows ? 110.f : has("faridunexplosive") ? 80.f : has("boombarrel") ? 60.f : 0.f) * kToGrid;
        return n.Blast > 0.f;
    }

    // Whether a pick is not caught yet by the explosives placed.
    static bool PickLeft(const ExpPlan::Input& in) {
        auto left = std::count_if(in.Nodes.begin(), in.Nodes.end(), [](const ExpPlan::Node& n) { return n.Must; });
        for (const auto& caught : ExpPlan::FollowChain(in.Nodes, in.Placed, in.BlastRadius)) {
            left -= std::count_if(caught.Rows.begin(), caught.Rows.end(), [&](size_t row) { return in.Nodes[row].Must; });
        }
        return left > 0;
    }

    void PicksChanged() {
        m_expPicksOnly = std::any_of(m_expPicks.begin(), m_expPicks.end(), [&](uint64_t id) { return m_expRemnants.count(id) > 0; });
        m_expReplanNow = true;
        m_expReplanWhy = m_expPicksOnly ? "your picks" : "no picks";
        m_lastExpPlanTime = {};
    }

    // Counts the Runic Henges on the ground and on the route, for the window and the log.
    void CountHenges() {
        std::vector<std::pair<float, float>> placed, ahead;
        for (const auto& p : m_expPlaced) placed.push_back({ p.X, p.Y });
        for (size_t i = m_expDone; i < m_expBombs.size(); ++i) ahead.push_back({ m_expBombs[i].X, m_expBombs[i].Y });
        const auto count = ExpPlan::CountHenges(m_expHengeSite, HengeRemnant(m_expHengeSite), placed, ahead, m_expEffBlastRadius);
        if (count.Known && (count.Known != m_expHenges.Known || count.Placed != m_expHenges.Placed ||
                            count.Planned != m_expHenges.Planned || count.Remnant != m_expHenges.Remnant)) {
            LogExpedition("henges: seen=" + std::to_string(count.Known) + " placed=" + std::to_string(count.Placed) + " ahead=" +
                          std::to_string(count.Planned) + " remnant=" + (count.Remnant ? "yes" : "no"));
        }
        m_expHenges = count;
    }

    void PrepareExpeditionPlan() {
        // The nearest detonator that has not gone off.
        const uint32_t before = m_expStart.Id;
        m_expStart = {};
        float nearest = 1e9f;
        for (const auto& [id, d] : m_expDetonators) {
            if (m_expDetonated.count(id)) continue;
            const float dist = std::hypot(d.X - m_expPlayerX, d.Y - m_expPlayerY);
            if (dist < nearest) { nearest = dist; m_expStart = d; }
        }
        // Keeps to the one planned for until another is clearly nearer.
        if (const auto kept = m_expDetonators.find(before);
            m_expStart.Id != before && kept != m_expDetonators.end() && !m_expDetonated.count(before) &&
            (std::hypot(kept->second.X - m_expPlayerX, kept->second.Y - m_expPlayerY) < nearest + 100.f || AtChain())) {
            m_expStart = kept->second;
        }
        if (m_expStart.Id == 0) {
            DropExpeditionRoute(m_expDetonated.empty() ? "no detonator seen yet" : "detonated");
            return;
        }
        if (m_expStart.Id != before) {
            ForgetExplosivesLeft();
            m_expSettled = false;
        }
        m_expSettled = m_expSettled || !m_expPlaced.empty() || nearest < 100.f || m_expFrameDevice != 0;
        const bool grand = m_areaId.find("Expedition") != std::string::npos;
        ComputeExpeditionLimits(grand);
        m_expLongest = (std::max)(m_expLongest, m_expEffPlaceDist);   // a modifier can be missing from one read

        ExpPlan::Input in;
        in.StartX      = m_expStart.X;
        in.StartY      = m_expStart.Y;
        in.PlaceDist   = m_expEffPlaceDist;
        in.BlastRadius = m_expEffBlastRadius;
        in.Margin      = m_expEffBlastRadius * 0.1f;
        in.Charges     = m_expEffCharges - static_cast<int>(m_expPlaced.size());
        for (const auto& p : m_expPlaced) in.Placed.push_back({ p.X, p.Y });
        for (int r = 0; r < ExpPlan::kRuneCount; ++r) in.Transfer[r] = ExpTransferWeight(r);

        auto inRange = [&](float x, float y) {
            return grand || std::hypot(x - in.StartX, y - in.StartY) <= m_s.ExpTargetRadius;
        };
        const float divine = ctx()->Prices.GetRates().divineInChaos;
        m_expRemnantsNear = 0;
        for (const auto& rs : m_runeshapes) {
            const auto pos = m_runeshapePos.find(rs.Device.entityId);
            if (rs.Device.completed) m_expRemnants.erase(rs.Device.entityId);
            if (rs.Device.completed || pos == m_runeshapePos.end() || !inRange(pos->second.GridX, pos->second.GridY)) continue;
            ++m_expRemnantsNear;
            ExpPlan::Node n = RemnantNode(rs, divine);
            n.X = pos->second.GridX;
            n.Y = pos->second.GridY;
            n.Z = pos->second.TerrainZ;
            m_expRemnants[rs.Device.entityId] = std::move(n);
        }
        const bool picksOnly = std::any_of(m_expRemnants.begin(), m_expRemnants.end(), [&](const auto& entry) {
            return Picked(entry.first) && inRange(entry.second.X, entry.second.Y);
        });
        if (picksOnly != m_expPicksOnly) {   // the last pick is finished, or belongs to another detonator
            m_expPicksOnly = picksOnly;
            m_expReplanNow = true;
            m_expReplanWhy = picksOnly ? "your picks" : "no picks left";
        }
        for (const auto& [id, n] : m_expRemnants) {
            if (!inRange(n.X, n.Y)) continue;
            in.Nodes.push_back(n);
            if (!m_expPicksOnly) continue;
            ExpPlan::Node& target = in.Nodes.back();
            target.Must = Picked(id);
            if (target.Must) continue;
            // Caught by the way it still passes its runes on, but nothing is done for it.
            target.Value = 0.f;
            target.Receives = 0.f;
            target.Options.clear();
        }
        if (OnMoorOfFallenSkies()) {
            for (const auto& [id, e] : m_expEncounters) {
                const bool listed = std::any_of(in.Nodes.begin(), in.Nodes.end(), [&](const ExpPlan::Node& n) {
                    return std::hypot(n.X - e.X, n.Y - e.Y) < 5.f;
                });
                const bool done = std::any_of(m_runeshapes.begin(), m_runeshapes.end(), [&](const RuneshapeEntry& rs) {
                    const auto pos = m_runeshapePos.find(rs.Device.entityId);
                    return rs.Device.completed && pos != m_runeshapePos.end() && std::hypot(pos->second.GridX - e.X, pos->second.GridY - e.Y) < 5.f;
                });
                if (listed || done) continue;
                ExpPlan::Node n;
                n.Type = ExpPlan::Kind::Remnant;
                n.EntityId = id;
                n.X = e.X;
                n.Y = e.Y;
                n.Z = e.Z;
                n.Value = ExpTargetValue(m_s.ExpWeightRemnant);
                n.Receives = 1.f;
                in.Nodes.push_back(std::move(n));
            }
        }
        for (const auto& [id, mark] : m_expMarks) {
            if (!inRange(mark.X, mark.Y)) continue;
            ExpPlan::Node n;
            n.X = mark.X;
            n.Y = mark.Y;
            n.Z = mark.Z;
            n.Type = mark.Kind;
            n.EntityId = id;
            switch (mark.Kind) {
                case ExpPlan::Kind::Chest:     n.Value = ExpTargetValue(m_s.ExpChestTypes[(std::max)(0, mark.Chest)].Weight); break;
                case ExpPlan::Kind::Strongbox: n.Value = ExpTargetValue(m_s.ExpWeightStrongbox); break;
                case ExpPlan::Kind::Logbook:   n.Value = ExpTargetValue(m_s.ExpWeightLogbook); break;
                case ExpPlan::Kind::Relic: {
                    n.Value = m_s.ExpWeightRelic;
                    for (const auto& mod : mark.Mods) {
                        const auto weight = m_s.ExpRelicMods.find(mod);
                        if (weight == m_s.ExpRelicMods.end()) continue;
                        n.Value += weight->second;
                        n.Never = n.Never || weight->second <= -100.f;
                    }
                    if (m_s.ExpWeightRelic <= -100.f) n.Never = true;
                    break;
                }
                case ExpPlan::Kind::Henge:     n.Value = 100.f; break;   // the planner puts them first by itself
                case ExpPlan::Kind::Explodes:  n.Value = 1.f; SetOwnBlast(n, mark.Model); break;   // worth what it does
                case ExpPlan::Kind::Other:     n.Value = ExpTargetValue(m_s.ExpWeightOther); break;
                case ExpPlan::Kind::Sentry:    n.Value = 60.f; break;   // as much as a Remnant; its rune is not known yet
                case ExpPlan::Kind::Elite:     n.Value = ExpTargetValue(m_s.ExpWeightElite); n.Receives = 0.2f; break;
                default:                       n.Value = ExpTargetValue(m_s.ExpWeightMonster); n.Receives = 0.1f; break;
            }
            if (n.Value == 0.f && !n.Never) continue;
            // The same marker can be listed awake and asleep under two ids.
            const auto twin = std::find_if(in.Nodes.begin(), in.Nodes.end(), [&](const ExpPlan::Node& o) {
                return std::fabs(o.X - n.X) < 1.f && std::fabs(o.Y - n.Y) < 1.f;
            });
            if (twin == in.Nodes.end()) in.Nodes.push_back(std::move(n));
            else if (n.Type == ExpPlan::Kind::Henge) *twin = std::move(n);
            else if (twin->Type != ExpPlan::Kind::Remnant && twin->Type != ExpPlan::Kind::Henge && !twin->Never &&
                     (n.Never || n.Value > twin->Value)) *twin = std::move(n);
        }
        std::sort(in.Nodes.begin(), in.Nodes.end(), [](const ExpPlan::Node& a, const ExpPlan::Node& b) {
            return a.X != b.X ? a.X < b.X : a.Y < b.Y;
        });
        in.HengeRemnant = HengeRemnant(in.Nodes);
        in.PicksOnly = m_expPicksOnly && in.HengeRemnant < 0;
        in.Fewest = in.HengeRemnant >= 0;
        const auto hengesIn = [](const std::vector<ExpPlan::Node>& nodes) {
            return std::count_if(nodes.begin(), nodes.end(), [](const ExpPlan::Node& n) { return n.Type == ExpPlan::Kind::Henge; });
        };
        const auto henges = hengesIn(in.Nodes);
        m_expHengeSite = henges ? in.Nodes : std::vector<ExpPlan::Node>{};

        // An explosive on the marked point moves the route on instead of starting it over.
        ExpPlan::Change change;
        const bool elsewhere = m_expStart.Id != before;
        const size_t placed = m_expPlaced.size();
        const size_t expected = m_expPlacedAtPlan + m_expDone;
        std::vector<uint32_t> chain;
        for (const ExpPoint& p : m_expPlaced) chain.push_back(p.Id);
        // Only at its end may the chain differ from that of the last look: else one in it was replaced.
        const size_t shared = (std::min)(chain.size(), m_expChain.size());
        const bool replaced = !std::equal(chain.begin(), chain.begin() + static_cast<std::ptrdiff_t>(shared), m_expChain.begin());
        m_expChain = std::move(chain);
        change.OffRoute = elsewhere || replaced || placed != expected;
        if (!elsewhere && !replaced && placed == expected + 1 && m_expDone < m_expBombs.size()) {
            const auto& next = m_expBombs[m_expDone];
            const ExpPoint& last = m_expPlaced.back();
            const auto blast = PlacedBlasts().back();
            LogSuggested(next, last);
            const bool catchesAll = std::all_of(next.Hits.begin(), next.Hits.end(), [&](size_t row) {
                return InBlast(blast, m_expNodes[row].X, m_expNodes[row].Y);
            });
            if (catchesAll && std::hypot(last.X - next.X, last.Y - next.Y) <= m_expEffBlastRadius * 0.3f) {
                ++m_expDone;
                change.OffRoute = false;
                change.JustPlaced = true;
            }
        }
        // One taken back: the route steps back with it.
        if (!elsewhere && !replaced && m_expDone > 0 && placed + 1 == expected) {
            --m_expDone;
            change.OffRoute = false;
        }
        if (change.OffRoute) {
            m_expSolver.Cancel();
            m_expBombs.clear();   // it no longer fits what is on the ground
            m_expDone = 0;
            m_expPlacedAtPlan = placed;
        }

        // Targets come into view while the player walks, and prices move. That alone does not restart
        // the route: see ExpPlan::Decide.
        auto mix = [](uint64_t& sig, uint64_t v) { sig = (sig ^ v) * 1099511628211ull; };
        auto number = [](float v) { return static_cast<uint64_t>(static_cast<int64_t>(std::lround(v))); };
        uint64_t targets = 1469598103934665603ull, settings = targets;
        for (const auto& n : in.Nodes) {
            // With picks only they count, and what no blast may touch.
            if (in.PicksOnly && !n.Must && !n.Never) continue;
            mix(targets, number(n.X));
            mix(targets, number(n.Y));
            mix(targets, number(n.Value));
            mix(targets, number(n.Receives * 64.f));
            for (const auto& o : n.Options) {
                mix(targets, number(o.Value));
                mix(targets, number(o.Receives * 64.f));
                mix(targets, o.Carries);
                mix(targets, o.Own);
            }
            mix(targets, n.Never);
            mix(targets, n.Must);
            mix(targets, n.Type == ExpPlan::Kind::Henge);
        }
        for (const float w : in.Transfer) mix(settings, number(w));
        for (const float w : m_s.ExpRuneWeights) mix(settings, number(w));
        for (const float w : { m_s.ExpWeightRemnant,
                               m_s.ExpWeightLogbook, m_s.ExpWeightStrongbox, m_s.ExpWeightElite, m_s.ExpWeightMonster,
                               m_s.ExpWeightRelic, m_s.ExpWeightOther, m_s.ExpTargetRadius, m_s.ExpMinDivPriority * 10.f,
                               m_s.ExpPlaceRange * 8.f, m_s.ExpBlastSize * 8.f, m_s.ExpMapPlaceRange * 8.f, m_s.ExpMapBlastSize * 8.f, static_cast<float>(m_s.ExpCharges),
                               static_cast<float>(m_s.ExpGrandCharges) }) {
            mix(settings, number(w));
        }
        for (const auto& chest : m_s.ExpChestTypes) mix(settings, number(chest.Weight));
        mix(settings, m_s.ExpAutoScaleMods);
        // What the game itself says of these wavers while it is being read: that counts as a target.
        for (const float w : { in.PlaceDist * 8.f, in.BlastRadius * 8.f, static_cast<float>(m_expEffCharges) }) {
            mix(targets, number(w));
        }
        // A sum, as a modifier seen for the first time adds an entry of weight 0.
        float relics = 0.f;
        for (const auto& [mod, weight] : m_s.ExpRelicMods) {
            if (weight != 0.f) relics += weight * static_cast<float>(1 + std::hash<std::string>{}(mod) % 997);
        }
        mix(settings, number(relics));
        mix(settings, m_s.ExpPrioritizeExpensive);
        mix(settings, m_s.ExpBiggestLast);
        for (const auto& [reward, priority] : m_s.ExpRewardPriorities) {
            mix(settings, std::hash<std::string>{}(reward));
            mix(settings, number(priority));
        }
        mix(settings, m_s.ExpRewardsLeadRoute);

        const auto now = std::chrono::steady_clock::now();
        // Seen twice in a row, so that a map modifier missing from one read changes nothing.
        change.Settings = settings != m_expSettingSig && (settings == m_expSettingSeen || m_expSettingSig == 0);
        m_expSettingSeen = settings;
        // A route kept over a newer search does not count its targets yet.
        change.Targets  = targets != m_expTargetSig || (change.JustPlaced && m_expKept);
        change.HasRoute = !m_expBombs.empty();
        if (in.PicksOnly) {
            m_expRerolled = false;   // other runes do not make the way shorter
            if (change.HasRoute && m_expDone >= m_expBombs.size() && PickLeft(in)) {
                m_expReplanNow = true;
                m_expReplanWhy = "the picks left";
            }
        }
        change.Searching = m_expSolver.Running();
        change.Rerolled = m_expRerolled;
        // Another henge is worth a new route even at the site.
        change.Settled  = m_expSettled && henges <= hengesIn(m_expNodes);
        change.SinceLast = std::chrono::duration<float>(now - m_lastExpSolve).count();
        const ExpPlan::Replan decision = m_expReplanNow ? ExpPlan::Replan::Yes : ExpPlan::Decide(change);
        m_expNewTargets = change.HasRoute && change.Targets && decision == ExpPlan::Replan::No;
        if (change.Settings || m_expReplanNow) m_expHeldDevice = 0;   // the player asks for other advice
        if (decision == ExpPlan::Replan::No) return;
        const auto count = [&](const char* what) {
            return std::string(what) + " (" + std::to_string(expected) + " to " + std::to_string(placed) + " explosives)";
        };
        NoteReplan(m_expReplanNow ? m_expReplanWhy : elsewhere ? "another detonator" : replaced ? count("replaced") : change.OffRoute && placed < expected ? count("taken back")
                   : change.OffRoute ? count("placed off the route") : change.Settings ? "settings" : change.Rerolled ? "reroll, only if better"
                   : change.JustPlaced ? "new targets, after an explosive" : change.HasRoute ? "new targets, only if better" : "no route yet");
        m_expReplanNow = false;
        m_expReplanWhy = "asked for";
        m_expRerolled = false;
        m_lastExpSolve = now;
        m_expTargetSig = targets;
        m_expSettingSig = settings;
        m_expOnlyIfBetter = decision == ExpPlan::Replan::IfBetter;
        m_expKept = m_expOnlyIfBetter;
        if (in.Charges <= 0) {
            DropExpeditionRoute("all explosives placed");
            m_expTargetSig = targets;
            m_expSettingSig = settings;
            return;
        }
        if (m_s.ExpBiggestLast && !henges && !in.PicksOnly) in.Last = ExpPlan::BiggestPack(in);
        if (m_walkable.Valid()) {
            in.CanPlace = [this](float x, float y) {
                // With a little room around it: the game refuses a spot right at a wall.
                return GroundAt(x, y) >= 2 && GroundAt(x - 2.f, y) >= 2 && GroundAt(x + 2.f, y) >= 2 &&
                       GroundAt(x, y - 2.f) >= 2 && GroundAt(x, y + 2.f) >= 2;
            };
            // The game measures the cable around walls, not the straight distance.
            if (m_expCableGround > 0) {
                const auto ways = std::make_shared<ExpPlan::CableWays>(CableWaysOver(m_expCableGround, in.PlaceDist * 0.98f));
                in.CanLink = [this, ways, grid = m_walkable.Data()](float ax, float ay, float bx, float by) {
                    return m_walkable.Data() == grid && ways->Length(ax, ay, bx, by) != ExpPlan::CableWays::kNone;
                };
            }
        }
        if (!m_expOnlyIfBetter) m_expStatus = "computing route...";
        m_expSolver.Begin(std::move(in));
        if (!m_expSolver.Running()) {
            DropExpeditionRoute(m_expSolver.In().PicksOnly && !PickLeft(m_expSolver.In()) ? "all your picks are placed"
                                : m_expHenges.Placed > 0 && m_expHenges.Remnant && m_expSolver.In().Fewest ? "the Remnant is caught, no more explosives needed" : "nothing in reach");
            m_expTargetSig = targets;
            m_expSettingSig = settings;
        }
    }

    // The number a route point has in the whole chain, placed explosives included.
    int ExpBombNumber(size_t i) const { return static_cast<int>(m_expPlacedAtPlan + i) + 1; }

    static ImU32 ExpBombColor(const ExpPlan::Bomb& b) {
        if (b.HitsHenge) return IM_COL32(90, 235, 120, 240);
        if (b.HitsDerrick) return IM_COL32(255, 130, 45, 240);
        if (b.NewRunes) return IM_COL32(255, 210, 60, 240);        // a golden rune starts here
        if (b.HitsRemnant) return IM_COL32(200, 130, 255, 235);
        return IM_COL32(55, 220, 255, 215);
    }

    // Where the large map shows the reward numbers and prices.
    std::vector<ExpPlan::Box> RuneshapeTagBoxes(float playerZ) const {
        std::vector<ExpPlan::Box> boxes;
        if (!m_s.ShowRuneshapeMapTags) return boxes;
        const PluginSDK::PriceRates rates = ctx()->Prices.GetRates();
        const float r = 10.f * m_s.RuneshapeHudScale + 2.f;
        const float line = ImGui::GetFontSize();
        for (const auto& [rs, pos] : RuneshapeMarkers(rates)) {
            float sx = 0.f, sy = 0.f;
            if (!ctx()->Render.GridToLargeMap(pos.GridX, pos.GridY, pos.TerrainZ - playerZ, sx, sy)) continue;
            boxes.push_back({ sx - r, sy - r, sx + r, sy + r });
            if (rs->BestChaos <= 0.f) continue;
            const float half = (ImGui::CalcTextSize(FormatRuneshapePrice(ShownChaos(*rs), rates).c_str()).x + line + 7.f) * 0.5f + 4.f;
            boxes.push_back({ sx - half, sy + r, sx + half, sy + r + line + 8.f });
        }
        return boxes;
    }

    // `size` is the edge of the picture.
    void DrawChestIcon(ImDrawList* dl, ImVec2 middle, float size, int type, float alpha) {
        ID3D11ShaderResourceView* sheet = Icon("Plugins/AntiGatekeep/resources/expedition_chests.png");
        const float half = size * 0.5f;
        const ImU32 tint = IM_COL32(255, 255, 255, static_cast<int>(255.f * std::clamp(alpha, 0.f, 1.f)));
        if (!sheet) {
            dl->AddRectFilled(ImVec2(middle.x - half * 0.5f, middle.y - half * 0.5f), ImVec2(middle.x + half * 0.5f, middle.y + half * 0.5f),
                              IM_COL32(222, 181, 102, tint >> IM_COL32_A_SHIFT), 2.f);
            return;
        }
        constexpr int kColumns = 5, kRows = 2;
        const int cell = ExpChests::kTypes[type].Cell;
        const ImVec2 from(static_cast<float>(cell % kColumns) / kColumns, static_cast<float>(cell / kColumns) / kRows);
        dl->AddImage(IconId(sheet), ImVec2(middle.x - half, middle.y - half), ImVec2(middle.x + half, middle.y + half),
                     from, ImVec2(from.x + 1.f / kColumns, from.y + 1.f / kRows), tint);
    }

    bool Highlighted(const ExpMark& mark) const {
        return mark.Chest >= 0 && !mark.Over && m_s.ExpChestTypes[mark.Chest].Highlight;
    }

    // The explosives there went off: it was blown up, or belongs to a detonator that is used up.
    bool ChestIsOver(const ExpMark& mark) const {
        if (m_expDetonated.empty()) return false;
        if (std::any_of(m_expSpent.begin(), m_expSpent.end(), [&](const ExpPoint& p) {
                return std::hypot(p.X - mark.X, p.Y - mark.Y) <= m_expEffBlastRadius;
            })) return true;
        uint32_t nearest = 0;
        float    away = 1e9f;
        for (const auto& [id, d] : m_expDetonators) {
            const float dist = std::hypot(d.X - mark.X, d.Y - mark.Y);
            if (dist < away) { away = dist; nearest = id; }
        }
        return m_expDetonated.count(nearest) > 0;
    }

    // Gold when the explosives catch the chest or there is no route yet, red when they miss it.
    ImU32 ChestRingColor(const ExpMark& mark) const {
        const bool route = m_expDone < m_expBombs.size() || !m_expPlaced.empty();
        return mark.Caught || !route ? IM_COL32(255, 210, 60, 255) : IM_COL32(255, 105, 80, 255);
    }

    // A ring around each chest of a highlighted type, `scale` text lines wide, where `place` puts it:
    // the icon inside is the map's own.
    template <typename Place>
    void DrawChestRings(ImDrawList* dl, float scale, const Place& place) const {
        const float radius = ImGui::GetFontSize() * scale * 0.5f;
        for (const auto& [id, mark] : m_expMarks) {
            float x = 0.f, y = 0.f;
            if (!Highlighted(mark) || !place(mark, x, y)) continue;
            dl->AddCircle(ImVec2(x, y), radius + 1.5f, IM_COL32(0, 0, 0, 170), 28, 4.f);
            dl->AddCircle(ImVec2(x, y), radius + 1.5f, ChestRingColor(mark), 28, 2.f);
        }
    }

    void DrawChestsOnMinimap(ImDrawList* dl) {
        const PluginSDK::MapTransform t = ctx()->Render.GetMiniMapTransform();
        if (!t.IsVisible || m_miniMapHalf.x <= 0.f || m_miniMapHalf.y <= 0.f || m_expMarks.empty()) return;
        const PluginSDK::Entity player = ctx()->Entities.GetPlayer();
        if (!player.IsValid) return;
        DrawChestRings(dl, 2.f, [&](const ExpMark& m, float& x, float& y) {
            return ctx()->Render.GridToMiniMap(m.X, m.Y, m.Z - player.TerrainHeight, x, y) &&
                   std::abs(x - t.CenterX) <= m_miniMapHalf.x && std::abs(y - t.CenterY) <= m_miniMapHalf.y;
        });
    }

    // Which chests the explosives catch, those placed and those ahead, and how many there are of each type.
    void CountChests() {
        m_expChestTotals = {};
        std::vector<std::pair<float, float>> counted;
        const auto caught = [&](const ExpMark& m) {
            for (const auto& p : m_expPlaced) {
                if (std::hypot(p.X - m.X, p.Y - m.Y) <= m_expEffBlastRadius) return true;
            }
            for (size_t i = m_expDone; i < m_expBombs.size(); ++i) {
                if (std::hypot(m_expBombs[i].X - m.X, m_expBombs[i].Y - m.Y) <= m_expBombs[i].Radius) return true;
            }
            return false;
        };
        for (auto& [id, mark] : m_expMarks) {
            if (mark.Chest < 0) continue;
            mark.Over = ChestIsOver(mark);
            if (mark.Over) continue;
            mark.Caught = caught(mark);
            // The same marker can be listed awake and asleep under two ids.
            const std::pair<float, float> at(std::round(mark.X), std::round(mark.Y));
            if (std::find(counted.begin(), counted.end(), at) != counted.end()) continue;
            counted.push_back(at);
            ++m_expChestTotals[mark.Chest].second;
            m_expChestTotals[mark.Chest].first += mark.Caught;
        }
    }

    // "2/3" beside the picture of each type with a weight or a highlight: caught by the explosives, of all seen.
    void DrawChestTotals() {
        const float size = ImGui::GetFontSize() * 1.5f;
        bool first = true;
        for (int i = 0; i < ExpChests::kCount; ++i) {
            const auto [caught, all] = m_expChestTotals[i];
            if (!all || (m_s.ExpChestTypes[i].Weight <= 0.f && !m_s.ExpChestTypes[i].Highlight)) continue;
            if (!first) ImGui::SameLine(0.f, ImGui::GetFontSize() * 0.8f);
            first = false;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            DrawChestIcon(ImGui::GetWindowDrawList(), ImVec2(at.x + size * 0.5f, at.y + size * 0.5f), size, i, 1.f);
            const std::string text = std::to_string(caught) + "/" + std::to_string(all);
            const ImU32 color = caught == all ? IM_COL32(102, 235, 115, 255) : m_s.ExpChestTypes[i].Highlight ? IM_COL32(255, 140, 90, 255) : IM_COL32(200, 205, 215, 255);
            const ImVec2 ts = ImGui::CalcTextSize(text.c_str());
            ImGui::GetWindowDrawList()->AddText(ImVec2(at.x + size + 3.f, at.y + (size - ts.y) * 0.5f), color, text.c_str());
            ImGui::Dummy(ImVec2(size + 3.f + ts.x, size));
        }
    }

    void DrawExpeditionPlanOnMap(ImDrawList* dl, float playerZ) const {
        if (!m_s.ShowExpeditionPlanner || !m_s.ShowExpRouteOnMap || m_expStart.Id == 0) return;
        if (m_expBombs.empty() && m_expPlaced.empty()) return;
        float px = 0.f, py = 0.f;
        bool hasPrev = ctx()->Render.GridToLargeMap(m_expStart.X, m_expStart.Y, m_expStart.Z - playerZ, px, py);
        auto lineTo = [&](float x, float y, float z, ImU32 color, float& sx, float& sy) {
            const bool ok = ctx()->Render.GridToLargeMap(x, y, z - playerZ, sx, sy);
            if (ok && hasPrev) dl->AddLine(ImVec2(px, py), ImVec2(sx, sy), color, 2.2f);
            hasPrev = ok;
            px = sx;
            py = sy;
            return ok;
        };
        struct Label { size_t Row; float X; float Y; };
        std::vector<Label> labels;
        float sx = 0.f, sy = 0.f;
        for (const auto& p : m_expPlaced) {
            if (lineTo(p.X, p.Y, p.Z, IM_COL32(150, 150, 150, 200), sx, sy)) {
                dl->AddCircleFilled(ImVec2(sx, sy), 4.f, IM_COL32(150, 150, 150, 230), 12);
            }
        }
        for (size_t i = m_expDone; i < m_expBombs.size(); ++i) {
            const auto& b = m_expBombs[i];
            const ImU32 color = ExpBombColor(b);
            const bool next = i == m_expDone;
            if (!lineTo(b.X, b.Y, b.Z, IM_COL32(55, 225, 255, 200), sx, sy)) continue;
            float rx = 0.f, ry = 0.f;
            if (m_s.ShowExpMapCircles && ctx()->Render.GridToLargeMap(b.X + b.Radius, b.Y, b.Z - playerZ, rx, ry)) {
                const float r = std::hypot(rx - sx, ry - sy);
                if (r > 4.f && r < 600.f) {
                    dl->AddCircleFilled(ImVec2(sx, sy), r, (color & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, next ? 60 : 28), 32);
                    dl->AddCircle(ImVec2(sx, sy), r, color, 32, next ? 2.5f : 1.3f);
                }
                // What it sets off has a blast of its own.
                for (const size_t row : b.Hits) {
                    const ExpPlan::Node& n = m_expNodes[row];
                    float nx = 0.f, ny = 0.f;
                    if (n.Blast <= 0.f || !ctx()->Render.GridToLargeMap(n.X, n.Y, n.Z - playerZ, nx, ny) ||
                        !ctx()->Render.GridToLargeMap(n.X + n.Blast, n.Y, n.Z - playerZ, rx, ry)) continue;
                    dl->AddCircle(ImVec2(nx, ny), std::hypot(rx - nx, ry - ny), IM_COL32(255, 130, 45, next ? 230 : 130), 48, next ? 2.f : 1.3f);
                }
            }
            dl->AddCircleFilled(ImVec2(sx, sy), next ? 5.f : 3.5f, color, 12);
            labels.push_back({ i, sx, sy });
        }

        // The numbers go beside their points in square tags, clear of the round reward numbers.
        std::vector<ExpPlan::Box> taken = RuneshapeTagBoxes(playerZ);
        if (m_expDone < m_expBombs.size()) PointAtNextOnMap(dl, playerZ, taken);
        for (const auto& l : labels) {
            const ImU32 color = ExpBombColor(m_expBombs[l.Row]);
            const bool next = l.Row == m_expDone;
            const std::string number = "#" + std::to_string(ExpBombNumber(l.Row));
            const ImVec2 ts = ImGui::CalcTextSize(number.c_str());
            const ExpPlan::Box box = ExpPlan::TagSpot(l.X, l.Y, ts.x + 8.f, ts.y + 4.f, taken);
            taken.push_back(box);
            dl->AddLine(ImVec2(l.X, l.Y), ImVec2((box.X0 + box.X1) * 0.5f, (box.Y0 + box.Y1) * 0.5f), color, 1.2f);
            dl->AddRectFilled(ImVec2(box.X0, box.Y0), ImVec2(box.X1, box.Y1), IM_COL32(10, 14, 24, 235), 2.f);
            dl->AddRect(ImVec2(box.X0, box.Y0), ImVec2(box.X1, box.Y1), color, 2.f, 0, next ? 2.5f : 1.3f);
            dl->AddText(ImVec2(box.X0 + 4.f, box.Y0 + 2.f), color, number.c_str());
        }
    }

    // Large map: the same pointer without its number, which has its tag there already. `taken` holds
    // the reward numbers and gets the arrow's place.
    void PointAtNextOnMap(ImDrawList* dl, float playerZ, std::vector<ExpPlan::Box>& taken) const {
        const auto& b = m_expBombs[m_expDone];
        const PluginSDK::ScreenSize screen = ctx()->Game.GetScreenSize();
        float cx = 0.f, cy = 0.f, sx = 0.f, sy = 0.f;
        const PluginSDK::Entity player = ctx()->Entities.GetPlayer();
        if (!player.IsValid || !ctx()->Render.GridToLargeMap(player.GridPositionX, player.GridPositionY, 0.f, cx, cy) ||
            !ctx()->Render.GridToLargeMap(b.X, b.Y, b.Z - playerZ, sx, sy)) return;
        // The part of the screen around the player's place that is clear of the game's own bars.
        const float w = screen.Width, h = screen.Height;
        const ImVec2 half((std::min)(cx, w - cx) - w * 0.03f, (std::min)(cy, h - cy) - h * 0.08f);
        if (half.x < 60.f || half.y < 60.f) return;
        const float unit = ImGui::GetFontSize() / 14.f;
        const auto arrowBox = [&](float side) {
            const float y0 = sy + side * 8.f * unit, y1 = sy + side * 28.f * unit;
            return ExpPlan::Box{ sx - 9.f * unit, (std::min)(y0, y1), sx + 9.f * unit, (std::max)(y0, y1) };
        };
        const auto clear = [&](const ExpPlan::Box& a) {
            return std::none_of(taken.begin(), taken.end(), [&](const ExpPlan::Box& o) { return a.Meets(o); });
        };
        const float side = !clear(arrowBox(-1.f)) && clear(arrowBox(1.f)) ? 1.f : -1.f;
        DrawNextStep(dl, ImVec2(cx, cy), half, ImVec2(sx, sy), 0, static_cast<float>(ImGui::GetTime()), side);
        taken.push_back(arrowBox(side));
    }

    // Corner minimap: where the next explosive goes, or the way there from the edge of the frame.
    void DrawExpeditionNextOnMinimap(ImDrawList* dl) const {
        if (m_expStart.Id == 0 || m_expDone >= m_expBombs.size()) return;
        const PluginSDK::MapTransform t = ctx()->Render.GetMiniMapTransform();
        if (!t.IsVisible || m_miniMapHalf.x <= 0.f || m_miniMapHalf.y <= 0.f) return;
        const PluginSDK::Entity player = ctx()->Entities.GetPlayer();
        const auto& b = m_expBombs[m_expDone];
        float sx = 0.f, sy = 0.f;
        if (!player.IsValid || !ctx()->Render.GridToMiniMap(b.X, b.Y, b.Z - player.TerrainHeight, sx, sy)) return;
        DrawNextStep(dl, ImVec2(t.CenterX, t.CenterY), m_miniMapHalf, ImVec2(sx, sy), ExpBombNumber(m_expDone),
                     static_cast<float>(ImGui::GetTime()));
    }

    // Orange, as no other marker on the minimap is.
    // `number` 0 draws none; `side` puts the arrow above (-1) or below (1) the spot, 0 where it fits.
    static void DrawNextStep(ImDrawList* dl, ImVec2 center, ImVec2 half, ImVec2 at, int number, float time, float side = 0.f) {
        const ImU32 color = IM_COL32(255, 120, 30, 255), dark = IM_COL32(12, 10, 8, 235);
        const float unit = ImGui::GetFontSize() / 14.f;
        const float beat = 0.5f + 0.5f * std::sin(time * 5.f);
        const float dx = at.x - center.x, dy = at.y - center.y;
        const float length = std::hypot(dx, dy);
        const ImVec2 way = length > 0.5f ? ImVec2(dx / length, dy / length) : ImVec2(0.f, 1.f);
        const float over = (std::max)(std::abs(dx) / (std::max)(1.f, half.x - 12.f * unit),
                                      std::abs(dy) / (std::max)(1.f, half.y - 12.f * unit));
        const bool outside = over > 1.f;
        if (outside) at = ImVec2(center.x + dx / over, center.y + dy / over);
        const float reach = outside ? length / over : length;

        // Dots from the player towards it.
        for (float d = 12.f * unit; d < reach - 14.f * unit; d += 9.f * unit) {
            const ImVec2 dot(center.x + way.x * d, center.y + way.y * d);
            dl->AddCircleFilled(dot, 2.6f * unit, dark, 10);
            dl->AddCircleFilled(dot, 1.7f * unit, color, 10);
        }
        auto arrow = [&](ImVec2 tip, ImVec2 dir, float size) {
            const ImVec2 back(tip.x - dir.x * size, tip.y - dir.y * size);
            const ImVec2 a(back.x - dir.y * size * 0.5f, back.y + dir.x * size * 0.5f);
            const ImVec2 c(back.x + dir.y * size * 0.5f, back.y - dir.x * size * 0.5f);
            const ImVec2 notch(tip.x - dir.x * size * 0.7f, tip.y - dir.y * size * 0.7f);
            dl->AddTriangleFilled(tip, a, notch, color);
            dl->AddTriangleFilled(tip, notch, c, color);
            const ImVec2 outline[] = { tip, a, notch, c };
            dl->AddPolyline(outline, 4, dark, ImDrawFlags_Closed, 1.5f * unit);
        };
        const std::string text = "#" + std::to_string(number);
        const ImVec2 ts = ImGui::CalcTextSize(text.c_str());
        ImVec2 tag;   // its middle
        if (outside) {
            arrow(ImVec2(at.x + way.x * 3.f * beat * unit, at.y + way.y * 3.f * beat * unit), way, 21.f * unit);
            const float inward = 22.f * unit + std::abs(way.x) * (ts.x * 0.5f + 4.f) + std::abs(way.y) * (ts.y * 0.5f + 2.f);
            tag = ImVec2(at.x - way.x * inward, at.y - way.y * inward);
        } else {
            dl->AddCircle(at, (8.f + 6.f * beat) * unit, (color & ~IM_COL32_A_MASK) | (static_cast<ImU32>(230.f - 150.f * beat) << IM_COL32_A_SHIFT), 24, 2.f * unit);
            dl->AddCircleFilled(at, 5.f * unit, dark, 16);
            dl->AddCircleFilled(at, 3.6f * unit, color, 16);
            // From above, or from below near the top edge.
            if (side == 0.f) side = at.y - center.y < -half.y + 52.f * unit ? 1.f : -1.f;
            const float gap = (8.f + 4.f * beat) * unit;
            arrow(ImVec2(at.x, at.y + side * gap), ImVec2(0.f, -side), 15.f * unit);
            tag = ImVec2(at.x, at.y + side * (29.f * unit + ts.y * 0.5f));
        }
        if (number <= 0) return;
        const ImVec2 lo(tag.x - ts.x * 0.5f - 4.f, tag.y - ts.y * 0.5f - 1.f), hi(tag.x + ts.x * 0.5f + 4.f, tag.y + ts.y * 0.5f + 1.f);
        dl->AddRectFilled(lo, hi, dark, 3.f);
        dl->AddRect(lo, hi, color, 3.f, 0, 1.5f);
        dl->AddText(ImVec2(tag.x - ts.x * 0.5f, tag.y - ts.y * 0.5f), IM_COL32(255, 190, 130, 255), text.c_str());
    }

    static constexpr float kGridToWorld = 250.f / 23.f;

    // A place of the Expedition in the game's view; false when it is far outside the screen.
    bool ExpeditionPlaceOnScreen(float gridX, float gridY, float z, ImVec2& world, ImVec2& at) const {
        const PluginSDK::ScreenSize screen = ctx()->Game.GetScreenSize();
        world = ImVec2(m_expStart.WorldX + (gridX - m_expStart.X) * kGridToWorld, m_expStart.WorldY + (gridY - m_expStart.Y) * kGridToWorld);
        if (!ctx()->Render.WorldToScreen(world.x, world.y, z, at.x, at.y)) return false;
        const float margin = screen.Width * 0.5f;
        return at.x >= -margin && at.y >= -margin && at.x <= screen.Width + margin && at.y <= screen.Height + margin;
    }

    // `radius` in grid cells.
    void DrawGroundRing(ImDrawList* dl, const ImVec2& world, float z, float radius, ImU32 color, float thickness) const {
        ImVec2 ring[48];
        const float r = radius * kGridToWorld;
        for (int k = 0; k < 48; ++k) {
            const float a = 6.2831853f * static_cast<float>(k) / 48.f;
            if (!ctx()->Render.WorldToScreen(world.x + std::cos(a) * r, world.y + std::sin(a) * r, z, ring[k].x, ring[k].y)) return;
        }
        dl->AddPolyline(ring, 48, color, ImDrawFlags_Closed, thickness);
    }

    // Each chest of a highlighted type: a ring on the ground, and its picture above.
    void DrawChestsOnGround(ImDrawList* dl) {
        if (m_expStart.Id == 0) return;
        const float size = ImGui::GetFontSize() * 2.f;
        for (const auto& [id, mark] : m_expMarks) {
            ImVec2 world, at;
            if (!Highlighted(mark) || !ExpeditionPlaceOnScreen(mark.X, mark.Y, mark.Z, world, at)) continue;
            DrawGroundRing(dl, world, mark.Z, 6.f, IM_COL32(0, 0, 0, 170), 5.f);
            DrawGroundRing(dl, world, mark.Z, 6.f, ChestRingColor(mark), 3.f);
            DrawChestIcon(dl, ImVec2(at.x, at.y - size * 1.6f), size, mark.Chest, 1.f);
        }
    }

    // The blast on the ground at its real size: whole for the next explosive, the number alone after it.
    void DrawExpeditionWorldRings(ImDrawList* dl) const {
        for (size_t i = m_expDone; i < m_expBombs.size(); ++i) {
            const auto& b = m_expBombs[i];
            ImVec2 world, on;
            if (!ExpeditionPlaceOnScreen(b.X, b.Y, b.Z, world, on)) continue;
            const ImU32 color = ExpBombColor(b);
            const bool next = i == m_expDone;
            if (next) {
                DrawGroundRing(dl, world, b.Z, b.Radius, color, 3.f);
                dl->AddCircleFilled(on, 5.f, color, 16);
            }
            const std::string label = "#" + std::to_string(ExpBombNumber(i));
            const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
            const ImVec2 at(on.x - ts.x * 0.5f, on.y - ts.y * 0.5f - (next ? 18.f : 0.f));
            dl->AddRectFilled(ImVec2(at.x - 4.f, at.y - 2.f), ImVec2(at.x + ts.x + 4.f, at.y + ts.y + 2.f),
                              IM_COL32(10, 14, 24, 210), 3.f);
            dl->AddText(at, color, label.c_str());
        }
    }

    bool ExpeditionRouteHits(uint64_t remnant) const {
        return std::any_of(m_expBombs.begin(), m_expBombs.end(), [&](const ExpPlan::Bomb& b) {
            return std::any_of(b.Hits.begin(), b.Hits.end(), [&](size_t row) {
                return m_expNodes[row].Type == ExpPlan::Kind::Remnant && m_expNodes[row].EntityId == remnant;
            });
        });
    }

    static std::string RuneshapeLabel(const PluginSDK::RuneshapeReward& reward) {
        return std::to_string((std::max)(1, reward.count)) + "x " + reward.name;
    }

    // The line of the game's list that holds `label`: the largest of its parents that is still one line.
    uintptr_t LineOfLabel(uintptr_t label) const {
        float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
        if (!ctx()->Ui.ComputeScreenRect(label, x, y, w, h) || h < 1.f) return label;
        const float limit = h * 3.2f;
        for (int k = 0; k < 3; ++k) {
            const uintptr_t parent = ctx()->Ui.Read(label).ParentAddress;
            if (!parent || !ctx()->Ui.ComputeScreenRect(parent, x, y, w, h) || h > limit) break;
            label = parent;
        }
        return label;
    }

    // The advice for the list that is open. It stays while the list does, whatever the route does
    // meanwhile; only another offer or other reward priorities change it.
    const ExpAdvice* HeldAdvice(uint64_t device) {
        const auto rs = std::find_if(m_runeshapes.begin(), m_runeshapes.end(),
                                     [&](const RuneshapeEntry& e) { return e.Device.entityId == device; });
        const auto fresh = m_expAdvice.find(device);
        if (rs == m_runeshapes.end()) return nullptr;
        const auto offer = m_runeshapeOffers.find(device);
        const int version = offer == m_runeshapeOffers.end() ? 0 : offer->second.Version;
        const auto listed = [&](const ExpAdvice& a) { return a.Reward >= 0 && a.Reward < static_cast<int>(rs->Rewards.size()); };
        if (m_expHeldDevice == device && m_expHeldVersion == version && m_expHeldPriorities == m_s.ExpRewardPriorities) {
            // Prices move, and the rows with them.
            for (size_t i = 0; i < rs->Rewards.size(); ++i) {
                if (RuneshapeLabel(rs->Rewards[i]) == m_expHeldLabel && rs->Rewards[i].propagatingRunes == m_expHeldRunes) {
                    m_expHeld.Reward = static_cast<int>(i);
                    return &m_expHeld;
                }
            }
        }
        if (fresh == m_expAdvice.end() || !listed(fresh->second)) return nullptr;
        m_expHeldVersion = version;
        m_expHeldPriorities = m_s.ExpRewardPriorities;
        HoldAdvice(*rs, fresh->second);
        return &m_expHeld;
    }

    void HoldAdvice(const RuneshapeEntry& rs, const ExpAdvice& advice) {
        m_expHeldDevice = rs.Device.entityId;
        m_expHeld = advice;
        m_expHeldLabel = RuneshapeLabel(rs.Rewards[advice.Reward]);
        m_expHeldRunes = rs.Rewards[advice.Reward].propagatingRunes;
    }

    // A reward's line in the game's open list.
    struct ListRow {
        uint64_t   Device = 0;
        uintptr_t  Line = 0;
        RewardPick Reward;
    };

    // Reads the game's list four times a second and notices what is chosen in it.
    void WatchGameList() {
        if (!ctx()->Ui.HasFindElements()) return;
        const auto now = std::chrono::steady_clock::now();
        if (now - m_lastExpFrameRead >= std::chrono::milliseconds(250)) {
            m_lastExpFrameRead = now;
            FindSuggestedLine();
        }
        WatchRewardPick();
    }

    // Clicking a line of the game's list chooses its reward. The program does not say which one was
    // chosen, so the click itself is watched.
    void WatchRewardPick() {
        const bool down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        const bool pressed = down && !m_pickButtonWasDown;
        m_pickButtonWasDown = down;
        LogPickedStates();
        if (!pressed || m_listRows.empty() || !ctx()->Game.IsForeground()) return;
        if (ctx()->Game.IsMenuVisible() || m_runeTitle.Over || m_strongboxTitle.Over) return;   // the click is ours
        TakePickAt(ImGui::GetIO().MousePos);
    }

    void TakePickAt(const ImVec2& mouse) {
        for (const ListRow& row : m_listRows) {
            float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
            if (!row.Line || !ctx()->Ui.IsVisible(row.Line) || !ctx()->Ui.ComputeScreenRect(row.Line, x, y, w, h)) continue;
            if (mouse.x < x || mouse.x >= x + w || mouse.y < y || mouse.y >= y + h) continue;
            if (const auto it = m_inscribed.find(row.Device); it != m_inscribed.end() && it->second.Rerolled) return;
            RewardPick& pick = m_runeshapePicks[row.Device];
            if (pick.Label != row.Reward.Label || pick.Runes != row.Reward.Runes) {
                pick = row.Reward;
                LogExpedition("picked id=" + std::to_string(row.Device) + " " + pick.Label + " (click)" + StatesOf(row.Device));
                m_pickCheck = { row.Device, std::chrono::steady_clock::now() + std::chrono::seconds(2) };
                AdviseExpedition();
            }
            return;
        }
    }

    // What a Remnant looks like to the program, to learn whether that tells which reward was chosen.
    std::string StatesOf(uint64_t device) const {
        std::string out;
        for (const auto& rs : m_runeshapes) {
            if (rs.Device.entityId != device) continue;
            out += " slots=" + std::to_string(rs.Device.holeCount) + " best=" + std::to_string(rs.Device.bestIndex) + " rewards=" +
                   std::to_string(ctx()->Runeshape.Rewards(device).size()) + " runes=";
            for (const int rune : rs.Device.bestRunes) out += std::to_string(rune) + ".";
        }
        for (const auto type : { PluginSDK::EntityType::ExpeditionMarker, PluginSDK::EntityType::ExpeditionRemnant,
                                 PluginSDK::EntityType::OtherImportant }) {
            for (const auto& e : ctx()->Game.GetSnapshot(type).Entities) {
                if (!e.IsValid || static_cast<uint64_t>(e.Id) != device) continue;
                for (const auto& [name, value] : ReadNamedStates(e)) out += " " + name + "=" + std::to_string(value);
                return out;
            }
        }
        return out;
    }

    void LogPickedStates() {
        if (!m_pickCheck.first || std::chrono::steady_clock::now() < m_pickCheck.second) return;
        LogExpedition("2 s after the pick id=" + std::to_string(m_pickCheck.first) + StatesOf(m_pickCheck.first));
        m_pickCheck = {};
    }

    // One text of the game's list, in small letters.
    struct ListText {
        uintptr_t   Node = 0;
        std::string Text;
    };

    // How a reward can be written in the list, in small letters.
    struct RewardName {
        std::string Label;    // "3x exalted orb"
        std::string Bare;     // for a single one: its name alone, or after a colon as in "Skill Level 20: Detonate Living"
        std::string Skill;
        explicit RewardName(const PluginSDK::RuneshapeReward& reward) {
            if (reward.name.empty()) return;
            Label = AsciiLower(RuneshapeLabel(reward));
            if (reward.count > 1) return;
            Bare = AsciiLower(reward.name);
            Skill = ": " + Bare;
        }
    };

    // Whether a text of the list names this reward, maybe with more around it.
    static bool NamesReward(const std::string& text, const RewardName& reward) {
        if (reward.Label.empty()) return false;
        if (!reward.Bare.empty() && (text == reward.Bare || (text.size() > reward.Skill.size() && text.ends_with(reward.Skill)))) return true;
        const size_t at = text.find(reward.Label);
        const auto letter = [&](size_t i) { return i < text.size() && std::isalnum(static_cast<unsigned char>(text[i])); };
        // Not "13x Exalted Orb" for "3x Exalted Orb", nor a longer name that starts the same.
        const size_t end = at + reward.Label.size();
        return at != std::string::npos && (at == 0 || !letter(at - 1)) && (end == text.size() || (!letter(end) && text[end] != ' '));
    }

    // Whether a text names a reward of this Remnant. Remembered while its rewards stay the same, as the
    // list is read four times a second and has hundreds of texts for hundreds of rewards.
    struct NamedTexts {
        std::vector<std::string>              Labels;
        std::vector<RewardName>               Names;
        std::unordered_map<std::string, bool> Known;
    };
    NamedTexts& NamedAt(const RuneshapeEntry& rs) {
        NamedTexts& named = m_listNamed[rs.Device.entityId];
        std::vector<std::string> labels;
        for (const auto& reward : rs.Rewards) labels.push_back(RuneshapeLabel(reward));
        if (labels != named.Labels) {
            named = {};
            for (const auto& reward : rs.Rewards) named.Names.emplace_back(reward);
            named.Labels = std::move(labels);
        }
        if (named.Known.size() > 5000) named.Known.clear();
        return named;
    }
    static bool NamesAny(NamedTexts& named, const std::string& text) {
        const auto [it, isNew] = named.Known.try_emplace(text, false);
        if (isNew) it->second = std::any_of(named.Names.begin(), named.Names.end(), [&](const RewardName& w) { return NamesReward(text, w); });
        return it->second;
    }

    // The visible texts below a control, top down, without those below `known`, which was read already.
    std::vector<ListText> TextsBelow(uintptr_t root, uintptr_t known, size_t& budget) const {
        std::vector<ListText> out;
        std::vector<uintptr_t> queue{ root };
        for (size_t at = 0; at < queue.size() && budget > 0; ++at) {
            if (queue[at] == known) continue;
            --budget;
            if (!ctx()->Ui.IsVisible(queue[at])) continue;
            std::string text = ctx()->Ui.GetStringId(queue[at]);
            if (!text.empty() && text.size() < 200) out.push_back({ queue[at], AsciiLower(ExpRecipes::PlainText(text)) });
            for (const uintptr_t child : ctx()->Ui.GetChildren(queue[at])) queue.push_back(child);
        }
        return out;
    }

    // Whether the game's "Runeshape Combinations" list is open. Its title is searched once and then
    // remembered, as a search reads only a part of a crowded interface and can miss it.
    bool FindListTitle() {
        std::string title = ctx()->Lang.GameString("AreaRewardRunicInscriptions");
        if (title.empty()) title = "Runeshape Combinations";
        if (m_expListTitle && ctx()->Ui.GetStringId(m_expListTitle) == title) {
            bool open = true;
            uintptr_t node = m_expListTitle;
            for (int k = 0; k < 24 && node && open; ++k, node = ctx()->Ui.Read(node).ParentAddress) open = ctx()->Ui.IsVisible(node);
            if (open) return true;
            // It is hidden, not gone. Should the game have made another one, a search now and then finds it.
            if (std::chrono::steady_clock::now() - m_expTitleSearch < std::chrono::seconds(2)) return false;
        }
        m_expTitleSearch = std::chrono::steady_clock::now();
        const auto titles = ctx()->Ui.FindElements(0, title, PluginSDK::UiMatchKind::StringId, 20, true, 1);
        if (titles.empty()) return false;
        m_expListTitle = titles.front();
        return true;
    }

    // Finds the suggested reward's line in the game's own list. The list does not say whose it is: it
    // is the Remnant near the player whose rewards it shows.
    void FindSuggestedLine() {
        m_expFrameRow = 0;
        m_expFrameDevice = 0;
        m_listRows.clear();
        const PluginSDK::Entity player = ctx()->Entities.GetPlayer();
        if (!player.IsValid) return;
        std::vector<std::pair<float, const RuneshapeEntry*>> close;
        for (const auto& rs : m_runeshapes) {
            const auto pos = m_runeshapePos.find(rs.Device.entityId);
            if (rs.Rewards.empty() || pos == m_runeshapePos.end()) continue;
            const float d = std::hypot(pos->second.GridX - player.GridPositionX, pos->second.GridY - player.GridPositionY);
            if (d < 150.f) close.push_back({ d, &rs });
        }
        if (close.empty()) return;
        std::sort(close.begin(), close.end());
        if (close.size() > 4) close.resize(4);
        if (!FindListTitle()) {
            m_expHeldDevice = 0;   // the list is closed
            m_expListLogged = false;
            return;
        }

        // The window: the nearest parent of the title that holds a reward of one of them. The game leaves
        // out what the player has not discovered, so a Remnant's list can be much shorter than here.
        const RuneshapeEntry* whose = nullptr;
        std::vector<ListText> texts;
        uintptr_t window = ctx()->Ui.Read(m_expListTitle).ParentAddress, below = 0;
        size_t budget = 1500;   // elements read
        for (int k = 0; k < 5 && window && !whose; ++k, window = ctx()->Ui.Read(window).ParentAddress) {
            std::vector<ListText> more = TextsBelow(window, below, budget);
            texts.insert(texts.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
            below = window;
            size_t most = 0;
            for (const auto& [d, rs] : close) {
                // By the texts explained, so that rewards two Remnants have in common decide nothing.
                NamedTexts& names = NamedAt(*rs);
                const size_t named = std::count_if(texts.begin(), texts.end(), [&](const ListText& t) { return NamesAny(names, t.Text); });
                // Lists have rewards in common: one with more strange lines than known ones is not this one's.
                const size_t other = std::count_if(texts.begin(), texts.end(), [&](const ListText& t) {
                    return t.Node != m_expListTitle && t.Text.find("undiscovered") == std::string::npos &&
                           std::any_of(t.Text.begin(), t.Text.end(), [](unsigned char c) { return std::isalpha(c) != 0; });
                }) - named;
                if (named > most && other <= named) { most = named; whose = rs; }
            }
        }
        if (!whose) {
            LogList("no Remnant near fits", close.front().second, {});   // the texts can be anything on the screen
            return;
        }
        NamedTexts& names = NamedAt(*whose);
        std::erase_if(texts, [&](const ListText& t) { return !NamesAny(names, t.Text); });
        std::vector<bool> shown;
        for (const RewardName& reward : names.Names) {
            shown.push_back(std::any_of(texts.begin(), texts.end(), [&](const ListText& t) { return NamesReward(t.Text, reward); }));
        }
        auto& listed = m_runeshapeListed[whose->Device.entityId];
        for (size_t i = 0; i < shown.size(); ++i) {
            if (!shown[i]) continue;
            const auto& reward = whose->Rewards[i];
            listed.insert(RuneshapeLabel(reward));
            // The same reward can be listed twice with other runes, in the same order as here.
            size_t twin = 0;
            for (size_t k = 0; k < i; ++k) twin += names.Labels[k] == names.Labels[i];
            ListRow row{ whose->Device.entityId, 0, { RuneshapeLabel(reward), reward.propagatingRunes } };
            for (const ListText& t : texts) {
                if (!NamesReward(t.Text, names.Names[i])) continue;
                row.Line = LineOfLabel(t.Node);
                if (twin-- == 0) break;
            }
            m_listRows.push_back(std::move(row));
        }
        if (Rerolled(*whose)) return;
        const ExpAdvice* advice = HeldAdvice(whose->Device.entityId);
        if (!advice) {
            LogList("no advice for it", whose, texts);
            return;
        }
        if (!shown[advice->Reward]) {
            ExpAdvice other = AdviseReward(*whose, advice->Carried, advice->Reach, ctx()->Prices.GetRates().divineInChaos, shown);
            other.OnRoute = advice->OnRoute;
            other.Missing = RuneshapeLabel(whose->Rewards[advice->Reward]);
            HoldAdvice(*whose, other);
            LogList("first choice not in it", whose, texts);
        }
        for (const ListRow& row : m_listRows) {
            if (row.Reward.Label == m_expHeldLabel && row.Reward.Runes == m_expHeldRunes) m_expFrameRow = row.Line;
        }
        m_expFrameDevice = whose->Device.entityId;
    }

    // Once per opened list: why nothing, or something else, is suggested in it.
    void LogList(const char* what, const RuneshapeEntry* rs, const std::vector<ListText>& texts) {
        if (m_expListLogged) return;
        m_expListLogged = true;
        std::string line = std::string("list open, ") + what + ": id=" + std::to_string(rs->Device.entityId) + " offers";
        for (const auto& reward : rs->Rewards) line += " " + RuneshapeLabel(reward) + ",";
        if (!texts.empty()) line += " game shows";
        for (size_t i = 0; i < texts.size() && i < 40; ++i) line += " " + texts[i].Text + ",";
        LogExpedition(line);
    }

    // Why the reward is suggested, in a line or two.
    std::string AdviceReason(const ExpAdvice& advice) const {
        if (advice.Priority > 0.f) return (advice.OnRoute ? "Your priority " : "Not on the route: your priority ") + std::to_string(std::lround(advice.Priority));
        if (!advice.OnRoute) return "Not on the route: best runes and price here";
        if (advice.Expensive) return "Expensive reward first";
        if (!advice.Carries || advice.Later == 0) return "No rune to carry on that is new there: best runes and price here";
        std::string runes;
        for (int r = 0; r < ExpPlan::kRuneCount; ++r) {
            if (advice.Carries >> r & 1) runes += (runes.empty() ? "" : ", ") + std::string(ExpRunes::Name(r)) + " (weight " + std::to_string(std::lround(ExpTransferWeight(r))) + ")";
        }
        const int have = advice.Reach.All - advice.Later;
        return runes + " carries on to " + std::to_string(advice.Later) + (advice.Later == 1 ? " Remnant" : " Remnants") +
               (have > 0 ? ", " + std::to_string(have) + " more already " + (have == 1 ? "has" : "have") + " it" : "");
    }

    // Marks the suggested reward in the game's own list, with a note beside the list. In green, as the
    // game puts a gold frame of its own on the line under the mouse.
    void DrawSuggestedReward(ImDrawList* dl) {
        if (!m_s.ShowExpGoldFrame) return;
        float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
        if (!m_expFrameRow || !ctx()->Ui.IsVisible(m_expFrameRow) ||
            !ctx()->Ui.ComputeScreenRect(m_expFrameRow, x, y, w, h) || w < 10.f || h < 5.f) return;
        const auto rs = std::find_if(m_runeshapes.begin(), m_runeshapes.end(),
                                     [&](const RuneshapeEntry& e) { return e.Device.entityId == m_expFrameDevice; });
        const ExpAdvice* advice = m_expFrameDevice ? HeldAdvice(m_expFrameDevice) : nullptr;
        if (rs == m_runeshapes.end() || !advice) return;
        const PluginSDK::PriceRates rates = ctx()->Prices.GetRates();
        const auto priced = [&](const PluginSDK::RuneshapeReward& reward) {
            return RewardText(reward) + "  " + FormatRuneshapePrice(reward.totalChaos, rates);
        };
        const auto& reward = rs->Rewards[advice->Reward];
        std::vector<std::string> lines{ "Suggested: " + priced(reward), AdviceReason(*advice) };
        if (reward.recipeSize > 0) {
            float best = 0.f;
            for (size_t i = 0; i < rs->Rewards.size(); ++i) best = (std::max)(best, RuneWeights(OwnRunes(*rs, static_cast<int>(i))));
            const float weight = RuneWeights(OwnRunes(*rs, advice->Reward));
            lines.push_back(std::to_string(reward.recipeSize) + " runes, total weight " + std::to_string(std::lround(weight)) +
                            (best > weight ? " (highest here " + std::to_string(std::lround(best)) + ")" : ""));
        }
        if (!advice->Missing.empty()) {
            lines.push_back("Not in this list: " + advice->Missing);
        } else if (rs->Rewards.front().totalChaos > reward.totalChaos) {
            lines.push_back("Highest price: " + priced(rs->Rewards.front()));
            if (m_s.ExpPrioritizeExpensive && !advice->Expensive && advice->Priority <= 0.f) {
                lines.push_back("goes first from " + FormatRuneshapePrice(m_s.ExpMinDivPriority * rates.divineInChaos, rates));
            }
        }
        if (const int picked = PickedReward(*rs); picked >= 0) {
            lines.push_back(picked == advice->Reward ? "You picked it" : "You picked: " + priced(rs->Rewards[picked]));
        }
        DrawSuggestion(dl, ImVec2(x, y), ImVec2(x + w, y + h), ctx()->Game.GetScreenSize().Width, lines, advice->OnRoute);
    }

    static void DrawSuggestion(ImDrawList* dl, const ImVec2& min, const ImVec2& max, float screenWidth,
                               const std::vector<std::string>& lines, bool onRoute) {
        const ImU32 color = onRoute ? IM_COL32(70, 230, 110, 255) : IM_COL32(170, 175, 185, 255);
        dl->AddRect(ImVec2(min.x - 2.f, min.y - 2.f), ImVec2(max.x + 2.f, max.y + 2.f), color, 4.f, 0, 3.f);
        const float line = ImGui::GetFontSize() * 1.2f, pad = ImGui::GetFontSize() * 0.5f;
        float width = 0.f;
        for (const auto& text : lines) width = (std::max)(width, ImGui::CalcTextSize(text.c_str()).x);
        width += pad * 2.f;
        const float height = line * static_cast<float>(lines.size()) + pad;
        // Clear of the window's own border; on the left when the right has no room.
        const float gap = (max.y - min.y) * 1.2f;
        const bool right = max.x + gap + width <= screenWidth;
        const float left = right ? max.x + gap : (std::max)(0.f, min.x - gap - width);
        const float mid = (min.y + max.y) * 0.5f, top = mid - height * 0.5f;
        dl->AddLine(ImVec2(right ? max.x + 2.f : min.x - 2.f, mid), ImVec2(right ? left : left + width, mid), color, 2.f);
        dl->AddRectFilled(ImVec2(left, top), ImVec2(left + width, top + height), IM_COL32(10, 14, 24, 240), 4.f);
        dl->AddRect(ImVec2(left, top), ImVec2(left + width, top + height), color, 4.f, 0, 1.5f);
        for (size_t i = 0; i < lines.size(); ++i) {
            dl->AddText(ImVec2(left + pad, top + pad * 0.5f + line * static_cast<float>(i)),
                        i == 0 ? color : IM_COL32(205, 210, 220, 255), lines[i].c_str());
        }
    }

    // ---- The settings page ------------------------------------------------------------------

    void DrawSettingsHeader() const {
        ImGui::TextColored(Ui::kGold, "AntiGatekeep");
        ImGui::SameLine();
        const std::string where = m_areaName.empty() ? std::string(I18n::Tr("header_no_area"))
            : m_areaName + " (Lv " + std::to_string(m_areaLevel) + ")";
        ImGui::TextDisabled("%s", where.c_str());
        if (!m_statusMsg.empty()) ImGui::TextColored(Ui::kGood, "%s", m_statusMsg.c_str());
    }

    void DrawMapTab() {
        Ui::Section(I18n::Tr("sec_map_lines"));
        if (Ui::BeginGrid("##map_switches")) {
            const auto cell = [](const char* label, bool* value) {
                ImGui::TableNextColumn();
                Ui::Switch(label, value);
            };
            cell(I18n::TrId("settings_draw_paths"),     &m_s.DrawPathLines);
            cell(I18n::TrId("settings_draw_labels"),    &m_s.DrawTargetLabels);
            cell(I18n::TrId("settings_auto_heuristic"), &m_s.UseAutoHeuristic);
            ImGui::EndTable();
        }
        Ui::Slider(I18n::TrId("settings_line_thickness"), &m_s.LineThickness, 1.0f, 8.0f, "%.1f");
        Ui::Slider(I18n::TrId("settings_line_opacity"),   &m_s.LineAlpha,     0.05f, 1.0f, "%.2f");
        Ui::Slider(I18n::TrId("settings_dot_radius"),     &m_s.DotRadius,     2.0f, 12.0f, "%.1f");

        Ui::Section(I18n::Tr("sec_map_marks"));
        MarkRow(I18n::TrId("settings_draw_transitions"), &m_s.DrawTransitions, &m_s.TransitionColor);
        MarkRow(I18n::TrId("settings_draw_waypoints"),   &m_s.DrawWaypoints,   &m_s.WaypointColor);
        MarkRow(I18n::TrId("settings_draw_checkpoints"), &m_s.DrawCheckpoints, &m_s.CheckpointColor);
        MarkRow(I18n::TrId("settings_draw_walkable"),    &m_s.DrawWalkable,    &m_s.WalkableColor);

        Ui::Section(I18n::Tr("sec_route_colors"));
        if (Ui::BeginGrid("##route_colors")) {
            const auto cell = [](const char* label, ImVec4* color) {
                ImGui::TableNextColumn();
                Ui::Swatch(label, color);
            };
            cell(I18n::TrId("color_next_zone"),     &m_s.NextZoneColor);
            cell(I18n::TrId("color_required_obj"),  &m_s.RequiredObjColor);
            cell(I18n::TrId("color_optional_side"), &m_s.OptionalSideColor);
            cell(I18n::TrId("color_completed"),     &m_s.CompletedColor);
            ImGui::EndTable();
        }
    }

    // A color square, then the switch of what it colors.
    static void MarkRow(const char* label, bool* shown, ImVec4* color) {
        Ui::Swatch(label, color, false);
        ImGui::SameLine();
        Ui::Switch(label, shown);
    }

    void DrawTempleGoal() {
        const char* goals[] = { I18n::Tr("temple_goal_lock"), I18n::Tr("temple_goal_full"), I18n::Tr("temple_goal_link"), I18n::Tr("temple_goal_atziri") };
        Ui::Row(I18n::Tr("settings_temple_goal"));
        ImGui::Combo("##temple_goal", &m_s.TempleGoal, goals, 4);
    }

    // The same as the box beside the console, for the temple last seen there.
    void DrawTemplePlanTab() {
        Ui::Section(I18n::Tr("tab_temple_plan"));
        if (!m_templeSeenTried) {
            m_templeSeenTried = true;
            std::ifstream in(TempleSeenPath());
            std::stringstream text;
            text << in.rdbuf();
            m_templeSeen = Temple::ReadSeen(text.str(), m_templeBoard, m_templeCards, m_templeHeld);
        }
        Ui::Hint(m_templeSeen ? I18n::Tr("hint_temple_plan") : I18n::Tr("hint_temple_plan_none"));
        DrawTempleGoal();
        ImGui::Spacing();
        LoadTemplePictures();
        constexpr float kZoom = 1.5f;
        std::vector<int> focus;
        if (m_templeSeen) {
            PlanTemple();
        }
        if (m_templeSeen && m_templePlanned) {
            const TempleAtlas::Points points{ m_s.TemplePoints, m_s.TemplePointsTotal, m_s.TempleCalm };
            focus = TempleView::DrawWindow(m_templePlanned->Tiles, m_templePlanned->Maker, m_templePlanned->Steps, m_templePictures, m_templeTabFocus,
                                           static_cast<float>(ImGui::GetTime()), true, m_s.ShowTempleLoose, points, kZoom);
        }

        Ui::Section(I18n::Tr("sec_temple_final"));
        const Temple::Layout layout = TempleLayout();
        if (layout.Rush) {
            Ui::Hint(I18n::Tr("hint_temple_final_none"));
        } else {
            Ui::Hint(I18n::Tr("hint_temple_final"));
            const int cell = TempleView::DrawFinished(Temple::FinishedBoard(layout), m_templePictures, ImGui::GetFontSize() * 23.f * kZoom);
            if (cell >= 0) focus = { cell };         // shows the same tile on the board above
        }
        m_templeTabFocus = focus;
    }

    void DrawTempleTab() {
        Ui::Section(I18n::Tr("sec_temple"));
        Ui::Switch(I18n::TrId("settings_show_temple"), &m_s.ShowTemplePlanner);
        Ui::Hint(I18n::Tr("hint_show_temple"));
        ImGui::BeginDisabled(!m_s.ShowTemplePlanner);
        DrawTempleGoal();
        if (m_s.TempleGoal == static_cast<int>(Temple::Goal::Own)) {
            char link[512];
            snprintf(link, sizeof(link), "%s", m_s.TempleLink.c_str());
            Ui::Row(I18n::Tr("settings_temple_link"));
            if (ImGui::InputText("##temple_link", link, sizeof(link))) m_s.TempleLink = link;
            if (ImGui::Button(I18n::TrId("btn_temple_paste"))) {
                if (const char* copied = ImGui::GetClipboardText()) m_s.TempleLink = std::string(copied).substr(0, sizeof(link) - 1);
            }
            Temple::Board own;
            Ui::Hint(Temple::ReadLink(m_s.TempleLink, own) ? I18n::Tr("hint_temple_link_ok") : I18n::Tr("hint_temple_link_none"));
        }
        Ui::Switch(I18n::TrId("settings_temple_medallions"), &m_s.TempleUseMedallions);
        Ui::Switch(I18n::TrId("settings_temple_loose"), &m_s.ShowTempleLoose);
        Ui::Hint(I18n::Tr("hint_temple_loose"));
        Ui::Switch(I18n::TrId("settings_temple_steps"), &m_s.ShowTempleSteps);
        ImGui::BeginDisabled(!m_s.ShowTempleSteps);
        Ui::Switch(I18n::TrId("settings_temple_board"), &m_s.ShowTempleMap);
        Ui::Slider(I18n::TrId("settings_temple_scale"), &m_s.TempleHudScale, 0.6f, 2.0f, "%.2f");
        ImGui::EndDisabled();
        ImGui::EndDisabled();
    }

    void DrawEndgameTab() {
        Ui::Section(I18n::Tr("sec_endgame"));
        Ui::Switch(I18n::TrId("settings_autohide_campaign_endgame"), &m_s.AutoHideCampaignInEndgame);
        Ui::Switch(I18n::TrId("settings_show_map_boss_line"),        &m_s.ShowMapBossLine);

        Ui::Section(I18n::Tr("sec_mechanics"));
        if (ImGui::BeginTable("##mechanics", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
            ImGui::TableSetupColumn("##color", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableSetupColumn(I18n::Tr("col_mechanic"), ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn(I18n::Tr("col_dot"),  ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 6.f);
            ImGui::TableSetupColumn(I18n::Tr("col_line"), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 6.f);
            ImGui::TableHeadersRow();
            const auto row = [](const char* label, ImVec4* color, bool* dot, bool* line) {
                ImGui::PushID(label);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                Ui::Swatch(label, color, false);
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(label, Ui::TextEnd(label));
                ImGui::TableNextColumn();
                Ui::Switch("##dot", dot);
                ImGui::TableNextColumn();
                Ui::Switch("##line", line);
                ImGui::PopID();
            };
            row(I18n::TrId("color_league_chest"), &m_s.MechanicColor,    &m_s.ShowMechanic,       &m_s.DrawMechanicLine);
            row(I18n::TrId("color_ritual"),       &m_s.RitualColor,      &m_s.ShowRitualDot,      &m_s.ShowRitualLine);
            row(I18n::TrId("color_abyss"),        &m_s.AbyssColor,       &m_s.ShowAbyssDot,       &m_s.ShowAbyssLine);
            row(I18n::TrId("color_breach"),       &m_s.BreachColor,      &m_s.ShowBreachDot,      &m_s.ShowBreachLine);
            row(I18n::TrId("color_expedition"),   &m_s.ExpeditionColor,  &m_s.ShowExpeditionDot,  &m_s.ShowExpeditionLine);
            row(I18n::TrId("color_vaal_temple"),  &m_s.VaalTempleColor,  &m_s.ShowVaalTempleDot,  &m_s.ShowVaalTempleLine);
            row(I18n::TrId("color_stone_circle"), &m_s.StoneCircleColor, &m_s.ShowStoneCircleDot, &m_s.ShowStoneCircleLine);
            ImGui::EndTable();
        }
    }

    void DrawRadarTab() {
        Ui::Section(I18n::Tr("sec_monster_radar"));
        MarkRow(I18n::TrId("color_rare_monster"),   &m_s.ShowRareMonsters,   &m_s.RareMonsterColor);
        MarkRow(I18n::TrId("color_unique_monster"), &m_s.ShowUniqueMonsters, &m_s.UniqueMonsterColor);
        MarkRow(I18n::TrId("color_magic_monster"),  &m_s.ShowMagicMonsters,  &m_s.MagicMonsterColor);
        ImGui::BeginDisabled(!m_s.ShowRareMonsters && !m_s.ShowUniqueMonsters && !m_s.ShowMagicMonsters);
        Ui::Slider(I18n::TrId("settings_monster_dot_radius"), &m_s.MonsterDotRadius, 2.0f, 12.0f, "%.1f px");
        ImGui::EndDisabled();

        Ui::Section(I18n::Tr("sec_wisp_radar"));
        Ui::Switch(I18n::TrId("settings_show_wisps"), &m_s.ShowWisps);
        ImGui::BeginDisabled(!m_s.ShowWisps);
        Ui::Switch(I18n::TrId("settings_show_wisp_names"),    &m_s.ShowWispNames);
        Ui::Switch(I18n::TrId("settings_show_wisps_minimap"), &m_s.ShowWispsMinimap);
        Ui::Slider(I18n::TrId("settings_wisp_icon_size"), &m_s.WispIconSize, 3.0f, 16.0f, "%.1f px");
        if (ImGui::BeginTable("##wisp_colors", 3, ImGuiTableFlags_SizingStretchSame)) {
            const auto cell = [](const char* label, ImVec4* color) {
                ImGui::TableNextColumn();
                Ui::Swatch(label, color);
            };
            cell(I18n::TrId("color_wisp_wild"),   &m_s.WispWildColor);
            cell(I18n::TrId("color_wisp_primal"), &m_s.WispPrimalColor);
            cell(I18n::TrId("color_wisp_vivid"),  &m_s.WispVividColor);
            cell(I18n::TrId("color_wisp_sacred"), &m_s.WispSacredColor);
            cell(I18n::TrId("color_wisp_blood"),  &m_s.WispBloodColor);
            cell(I18n::TrId("color_wisp_other"),  &m_s.WispOtherColor);
            ImGui::EndTable();
        }
        if (ImGui::Button(I18n::TrId("settings_wisps_forget"))) m_wispAreas.clear();
        ImGui::EndDisabled();

        Ui::Section(I18n::Tr("sec_strongbox"));
        Ui::Switch(I18n::TrId("settings_show_strongboxes"), &m_s.ShowStrongboxes);
        ImGui::BeginDisabled(!m_s.ShowStrongboxes);
        Ui::Switch(I18n::TrId("settings_show_strongbox_names"), &m_s.ShowStrongboxNames);
        ImGui::EndDisabled();
        Ui::Switch(I18n::TrId("settings_show_strongbox_hud"), &m_s.ShowStrongboxHud);
        ImGui::BeginDisabled(!m_s.ShowStrongboxHud);
        Ui::Slider(I18n::TrId("settings_strongbox_scale"), &m_s.StrongboxHudScale, 0.6f, 2.0f, "%.2f");
        Ui::Slider(I18n::TrId("settings_strongbox_alpha"), &m_s.StrongboxHudAlpha, 0.10f, 1.0f, "%.2f");
        ImGui::EndDisabled();
    }

    void ProfileChanged() {
        m_expReplanNow = true;
        m_s.Save(DirectoryPath());
    }

    // The profile that all weights and priorities below belong to. A new name, and a yes to losing one,
    // are asked for in a row of their own.
    void DrawExpeditionProfiles() {
        ExpeditionProfiles& profiles = m_s.ExpProfiles;
        const bool isDefault = profiles.Active() == 0;
        Ui::Row(I18n::Tr("settings_exp_profile"));
        if (ImGui::BeginCombo("##exp_profile", profiles.Name().c_str())) {
            for (size_t i = 0; i < profiles.All().size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable(profiles.All()[i].Name.c_str(), i == profiles.Active()) && i != profiles.Active()) {
                    profiles.Select(i, m_s);
                    m_expProfileAsk = ProfileAsk::None;
                    ProfileChanged();
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        } else {
            Ui::Hint(I18n::Tr("hint_exp_profile"));
        }
        const auto ask = [&](const char* label, ProfileAsk what, const std::string& name) {
            if (!ImGui::Button(I18n::TrId(label))) return;
            m_expProfileAsk = m_expProfileAsk == what ? ProfileAsk::None : what;
            m_expProfileName = name;
        };
        ask(I18n::Key("btn_exp_profile_new"), ProfileAsk::Add, "");
        ImGui::SameLine();
        if (isDefault) {
            ask(I18n::Key("btn_exp_profile_reset"), ProfileAsk::Reset, "");
        } else {
            ask(I18n::Key("btn_exp_profile_rename"), ProfileAsk::Rename, profiles.Name());
            ImGui::SameLine();
            ask(I18n::Key("btn_exp_profile_delete"), ProfileAsk::Remove, "");
        }
        if (m_expProfileAsk == ProfileAsk::None) return;

        const bool naming = m_expProfileAsk == ProfileAsk::Add || m_expProfileAsk == ProfileAsk::Rename;
        bool yes = false;
        if (naming) {
            char typed[ExpeditionProfiles::kNameLength + 1] = {};
            m_expProfileName.copy(typed, sizeof(typed) - 1);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.f);
            yes = ImGui::InputTextWithHint("##exp_profile_name", I18n::Tr("hint_exp_profile_name"), typed, sizeof(typed), ImGuiInputTextFlags_EnterReturnsTrue);
            m_expProfileName = typed;
        } else {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(I18n::Tr(m_expProfileAsk == ProfileAsk::Remove ? I18n::Key("ask_exp_profile_delete") : I18n::Key("ask_exp_profile_reset")));
        }
        const std::string name = ExpeditionProfiles::Clean(m_expProfileName);
        const bool usable = !naming || (!name.empty() && !profiles.Has(name));
        ImGui::SameLine();
        ImGui::BeginDisabled(!usable);
        yes |= ImGui::Button("OK##exp_profile");
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(I18n::TrId("btn_exp_profile_cancel"))) m_expProfileAsk = ProfileAsk::None;
        if (!yes || !usable) return;
        switch (m_expProfileAsk) {
            case ProfileAsk::Add:    profiles.Add(name, m_s); break;
            case ProfileAsk::Rename: profiles.Rename(name); break;
            case ProfileAsk::Remove: profiles.Remove(m_s); break;
            case ProfileAsk::Reset:  static_cast<ExpeditionWeights&>(m_s) = {}; break;
            case ProfileAsk::None:   break;
        }
        m_expProfileAsk = ProfileAsk::None;
        ProfileChanged();
    }

    void DrawExpeditionTab() {
        ImGui::Spacing();
        DrawExpeditionProfiles();
        ImGui::Spacing();
        if (!ImGui::BeginTabBar("##expedition_tabs")) return;
        if (ImGui::BeginTabItem(I18n::TrId("sec_exp_show"))) {
            DrawExpeditionDisplay();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(I18n::TrId("sec_exp_planner"))) {
            DrawExpeditionPlanner();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(I18n::TrId("settings_exp_target_weights"))) {
            DrawExpeditionTargetWeights();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(I18n::TrId("settings_exp_rewards"))) {
            DrawExpeditionRewards();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(I18n::TrId("settings_exp_rune_weights"))) {
            DrawExpeditionRuneWeights();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(I18n::TrId("settings_exp_relic_weights"))) {
            DrawExpeditionRelicWeights();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    // For the rune list, the numbers on the maps and the planner's suggestion alike.
    void DrawPriceCurrency() {
        const char* currItems[] = { "Auto (Div/Ex)", "Divine (d)", "Exalted (e)", "Chaos (c)" };
        Ui::Row(I18n::Tr("settings_runeshape_currency"));
        ImGui::Combo("##currency", &m_s.RuneshapeCurrency, currItems, 4);
    }

    // Everything the Expedition features draw, by the place where it shows.
    void DrawExpeditionDisplay() {
        struct Item { const char* Label; bool* Value; bool Usable; };
        const auto group = [](const char* title, std::initializer_list<Item> items) {
            Ui::Section(I18n::Tr(title));
            if (!Ui::BeginGrid(title)) return;
            for (const Item& item : items) {
                ImGui::TableNextColumn();
                ImGui::BeginDisabled(!item.Usable);
                Ui::Switch(I18n::TrId(item.Label), item.Value);
                ImGui::EndDisabled();
            }
            ImGui::EndTable();
        };
        const bool planner = m_s.ShowExpeditionPlanner, lists = m_s.ShowRuneshapeHud;
        group(I18n::Key("sec_exp_large_map"), {
            { I18n::Key("settings_exp_map_route"), &m_s.ShowExpRouteOnMap, planner },
            { I18n::Key("settings_exp_map_circles"), &m_s.ShowExpMapCircles, planner && m_s.ShowExpRouteOnMap },
            { I18n::Key("settings_exp_chests_map"), &m_s.ShowExpChestsOnMap, planner },
            { I18n::Key("settings_show_runeshape_map"), &m_s.ShowRuneshapeMapTags, true } });
        group(I18n::Key("sec_exp_minimap"), {
            { I18n::Key("settings_exp_minimap_next"), &m_s.ShowExpMinimapNext, planner },
            { I18n::Key("settings_exp_chests_minimap"), &m_s.ShowExpChestsMinimap, planner },
            { I18n::Key("settings_show_runeshape_minimap"), &m_s.ShowRuneshapeMinimap, true } });
        group(I18n::Key("sec_exp_ingame"), {
            { I18n::Key("settings_exp_world_ring"), &m_s.ShowExpWorldRing, planner },
            { I18n::Key("settings_exp_chests_ground"), &m_s.ShowExpChestsGround, planner },
            { I18n::Key("settings_exp_gold_frame"), &m_s.ShowExpGoldFrame, planner } });

        const bool folded = m_s.RuneshapeListsFolded, window = lists || (planner && m_s.ShowExpRuneWindow);
        group(I18n::Key("sec_rune_window"), {
            { I18n::Key("settings_exp_rune_window"), &m_s.ShowExpRuneWindow, planner },
            { I18n::Key("settings_exp_chest_totals"), &m_s.ShowExpChestTotals, planner && m_s.ShowExpRuneWindow },
            { I18n::Key("settings_show_runeshape_hud"), &m_s.ShowRuneshapeHud, true },
            { I18n::Key("settings_runeshape_minimized"), &m_s.RuneshapeHudMinimized, window },
            { I18n::Key("settings_runeshape_folded"), &m_s.RuneshapeListsFolded, lists },
            { I18n::Key("settings_runeshape_hide_done"), &m_s.RuneshapeHideCompleted, lists } });
        if (folded != m_s.RuneshapeListsFolded) m_toggledRuneshapes.clear();
        ImGui::BeginDisabled(!window);
        DrawKeySetting(I18n::Tr("settings_runeshape_minimize_key"), &m_s.RuneshapeMinimizeKey, false);
        Ui::Slider(I18n::TrId("settings_runeshape_scale"), &m_s.RuneshapeHudScale, 0.6f, 2.0f, "%.2f");
        Ui::Slider(I18n::TrId("settings_runeshape_alpha"), &m_s.RuneshapeHudAlpha, 0.10f, 1.0f, "%.2f");
        ImGui::EndDisabled();

        group(I18n::Key("sec_rune_list_shows"), {
            { I18n::Key("settings_rune_list_price"), &m_s.RuneListPrice, lists },
            { I18n::Key("settings_rune_list_total"), &m_s.RuneListTotal, lists },
            { I18n::Key("settings_rune_list_runes"), &m_s.RuneListAllRunes, lists },
            { I18n::Key("settings_rune_list_rune_names"), &m_s.RuneListRuneNames, lists },
            { I18n::Key("settings_rune_list_name"), &m_s.RuneListRewardName, lists } });

        Ui::Section(I18n::Tr("sec_prices"));
        DrawPriceCurrency();
        DrawMinPrice();
        const auto ps = ctx()->Prices.GetStatus();
        const float divEx = (ps.exaltedInChaos > 0.f) ? (ps.divineInChaos / ps.exaltedInChaos) : 0.f;
        ImGui::TextDisabled("Detected: %d | Prices: %s (%d items, 1d = %.1fc / %.0fe)",
            static_cast<int>(m_runeshapes.size()),
            ps.loaded ? "loaded" : "loading",
            ps.totalItems, ps.divineInChaos, divEx);

        DrawRingLegend();
    }

    void DrawCampaignTab() {
        Ui::Section(I18n::Tr("sec_campaign"));
        if (Ui::BeginGrid("##guide_switches")) {
            const auto cell = [](const char* label, bool* value) {
                ImGui::TableNextColumn();
                Ui::Switch(label, value);
            };
            cell(I18n::TrId("settings_show_leveling"),  &m_s.ShowLevelingHud);
            cell(I18n::TrId("settings_lock_leveling"),  &m_s.LockLevelingHud);
            cell(I18n::TrId("settings_show_optional"),  &m_s.ShowOptionalSteps);
            cell(I18n::TrId("settings_hide_completed"), &m_s.HideCompletedSteps);
            ImGui::EndTable();
        }
        Ui::Slider(I18n::TrId("settings_hud_alpha"), &m_s.LevelingHudAlpha, 0.05f, 1.0f, "%.2f");
        const auto guides = LevelingGuide::ListGuides(DirectoryPath());
        if (!guides.empty()) {
            const std::string curLabel = LevelingGuide::DisplayNameForFile(m_s.GuideFile);
            Ui::Row(I18n::Tr("settings_guide_file"));
            if (ImGui::BeginCombo("##guide_file", curLabel.c_str())) {
                for (const auto& gf : guides) {
                    const bool selected = (gf == m_s.GuideFile);
                    const std::string label = LevelingGuide::DisplayNameForFile(gf);
                    if (ImGui::Selectable(label.c_str(), selected)) {
                        if (m_guide.Loaded()) m_guide.SaveProgress(DirectoryPath());
                        m_s.GuideFile = gf;
                        m_s.Save(DirectoryPath());
                        m_guide.Load(DirectoryPath(), m_s.GuideFile);
                        m_manualZoneIdx = -1;
                        m_guideZoneIdx = m_guide.AdvanceToArea(m_areaName);
                        m_forceRescan = true;
                    }
                    if (selected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
        }
        if (ImGui::Button(I18n::TrId("btn_reset_progress"))) {
            m_guide.ResetProgress();
            m_guide.SaveProgress(DirectoryPath());
            m_manualZoneIdx = -1;
            m_guideZoneIdx = m_guide.AdvanceToArea(m_areaName);
            m_statusMsg = I18n::Tr("status_progress_reset");
        }
        if (m_guide.Loaded()) {
            const int cur = m_guide.ProgressIndex();
            const int total = static_cast<int>(m_guide.Zones().size());
            ImGui::SameLine();
            if (ImGui::Button(I18n::TrId("btn_prev_step")) && cur > 0) {
                m_guide.SetProgressIndex(cur - 1);
                m_guideZoneIdx = m_guide.ProgressIndex();
                m_manualZoneIdx = -1;
                m_guide.SaveProgress(DirectoryPath());
                m_forceRescan = true;
            }
            ImGui::SameLine();
            if (ImGui::Button(I18n::TrId("btn_next_step")) && cur + 1 < total) {
                m_guide.SetProgressIndex(cur + 1);
                m_guideZoneIdx = m_guide.ProgressIndex();
                m_manualZoneIdx = -1;
                m_guide.SaveProgress(DirectoryPath());
                m_forceRescan = true;
            }

            const auto& curZ = m_guide.Zones()[static_cast<size_t>(cur)];
            const std::string preview = "#" + std::to_string(cur) + " Act " +
                std::to_string(curZ.Act) + " - " + curZ.Name;
            Ui::Row(I18n::Tr("settings_jump_zone"));
            if (ImGui::BeginCombo("##jump_zone", preview.c_str())) {
                for (int i = 0; i < total; ++i) {
                    const auto& z = m_guide.Zones()[static_cast<size_t>(i)];
                    const std::string item = "#" + std::to_string(i) + " Act " +
                        std::to_string(z.Act) + " - " + z.Name;
                    const bool selected = (i == cur);
                    if (ImGui::Selectable(item.c_str(), selected)) {
                        m_guide.SetProgressIndex(i);
                        m_guideZoneIdx = i;
                        m_manualZoneIdx = -1;
                        m_guide.SaveProgress(DirectoryPath());
                        m_forceRescan = true;
                    }
                    if (selected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }

            // Inline guide reader inside Settings so you can read & check steps while paused.
            if (ImGui::BeginChild("##SettingsGuideReader", ImVec2(0.f, 170.f), ImGuiChildFlags_Borders)) {
                const std::string hdr = "Act " + std::to_string(curZ.Act) + " - " + curZ.Name;
                ImGui::TextColored(Ui::kGold, "%s", hdr.c_str());
                ImGui::Separator();
                for (const auto& step : curZ.Steps) {
                    if (step.Optional && !m_s.ShowOptionalSteps) continue;
                    bool done = m_guide.IsCompleted(step.Id);
                    if (done && m_s.HideCompletedSteps) continue;
                    const CampaignCategory cat = m_guide.ClassifyStep(step);
                    const ImVec4 col = ColorForCategory(cat);
                    const std::string chkId = "##s_" + step.Id;
                    if (ImGui::Checkbox(chkId.c_str(), &done)) {
                        m_guide.SetCompleted(step.Id, done);
                        m_guide.SaveProgress(DirectoryPath());
                    }
                    ImGui::SameLine();
                    ImGui::PushStyleColor(ImGuiCol_Text, col);
                    ImGui::TextWrapped("%s", step.Text.c_str());
                    ImGui::PopStyleColor();
                    if (!step.Reward.empty() && !done) {
                        ImGui::Indent(26.f);
                        ImGui::TextColored(ImVec4(0.45f, 0.95f, 0.55f, 0.95f), "+ %s", step.Reward.c_str());
                        ImGui::Unindent(26.f);
                    }
                }
            }
            ImGui::EndChild();
        }

        Ui::Section(I18n::Tr("sec_timer_alerts"));
        Ui::Switch(I18n::TrId("settings_show_timer"),        &m_s.ShowSpeedrunTimer);
        Ui::Switch(I18n::TrId("settings_pause_timer_focus"), &m_s.PauseTimerOutOfFocus);
        Ui::Switch(I18n::TrId("settings_show_exp_penalty"),  &m_s.ShowExpPenalty);
        if (ImGui::Button(I18n::TrId("btn_timer_toggle"))) {
            m_timerRunning = !m_timerRunning;
            m_timerLastTick = std::chrono::steady_clock::now();
            SaveTimerState();
        }
        ImGui::SameLine();
        if (ImGui::Button(I18n::TrId("btn_timer_reset"))) {
            ResetTimerState();
            SaveTimerState();
        }
        {
            std::string splits;
            for (int a = 0; a < 4; ++a) {
                if (m_actSplits[a] > 0.0) {
                    if (!splits.empty()) splits += " | ";
                    splits += "A" + std::to_string(a + 1) + ": " + FormatDuration(m_actSplits[a], true);
                }
            }
            if (!splits.empty()) {
                ImGui::TextDisabled("Splits: %s", splits.c_str());
            }
        }
    }

    void DrawToolsTab() {
        DrawOverlayKeySettings();
        Ui::Section(I18n::Tr("sec_league_hud"));
        Ui::Switch(I18n::TrId("settings_show_league_hud"), &m_s.ShowLeagueHud);
        ImGui::BeginDisabled(!m_s.ShowLeagueHud);
        Ui::Slider(I18n::TrId("settings_league_hud_scale"), &m_s.LeagueHudScale, 1.0f, 3.0f, "%.1fx");
        ImGui::EndDisabled();

        Ui::Section(I18n::Tr("sec_mana_window"));
        Ui::Switch(I18n::TrId("settings_show_mana_window"), &m_s.ShowManaWindow);
        Ui::Hint(I18n::Tr("hint_mana_window"));
        ImGui::BeginDisabled(!m_s.ShowManaWindow);
        Ui::Slider(I18n::TrId("settings_mana_window_seconds"), &m_s.ManaWindowSeconds, 1.0f, 15.0f, "%.1f s");
        Ui::Slider(I18n::TrId("settings_mana_window_scale"), &m_s.ManaWindowScale, 0.8f, 5.0f, "%.1fx");
        ImGui::EndDisabled();

        Ui::Section(I18n::Tr("sec_vendor"));
        Ui::Switch(I18n::TrId("settings_vendor_regex_enable"), &m_s.VendorRegexEnabled);
        ImGui::BeginDisabled(!m_s.VendorRegexEnabled);
        char regexBuf[512]{};
        const size_t copyLen = (std::min)(m_s.VendorRegex.size(), sizeof(regexBuf) - 1);
        std::memcpy(regexBuf, m_s.VendorRegex.data(), copyLen);
        Ui::Row(I18n::Tr("settings_vendor_regex_pattern"));
        if (ImGui::InputText("##vendor_regex", regexBuf, sizeof(regexBuf))) m_s.VendorRegex = regexBuf;
        ImGui::EndDisabled();

        Ui::Section(I18n::Tr("sec_diagnostics"));
        if (ImGui::Button(I18n::TrId("btn_reload_targets"))) {
            m_s.LoadRules(DirectoryPath());
            m_forceRescan = true;
            m_statusMsg = I18n::TrF("status_rules_reloaded", { { "count", std::to_string(m_s.Rules.size()) } });
        }
        ImGui::SameLine();
        if (ImGui::Button(I18n::TrId("btn_dump_zone"))) {
            DumpCurrentZone();
            RequestSleepingDump();
            DumpInterface();
        }
        const std::string summary = I18n::TrF("status_summary", {
            { "area",    m_areaId.empty() ? "-" : m_areaId },
            { "targets", std::to_string(m_targets.size()) },
            { "rules",   std::to_string(m_s.Rules.size()) }
        });
        ImGui::TextWrapped("%s", summary.c_str());
        const int activeIdx = (m_manualZoneIdx >= 0) ? m_manualZoneIdx : m_guideZoneIdx;
        const std::string matchedName =
            (activeIdx >= 0 && activeIdx < static_cast<int>(m_guide.Zones().size()))
                ? ("Act " + std::to_string(m_guide.Zones()[static_cast<size_t>(activeIdx)].Act) +
                   " - " + m_guide.Zones()[static_cast<size_t>(activeIdx)].Name)
                : "none";
        const std::string guideDiag = "Char: " + (m_charName.empty() ? "-" : m_charName) +
            " (Lv " + std::to_string(m_playerLevel) + ") | Guide: " + std::to_string(m_guide.Zones().size()) +
            " zones | Cursor: #" + std::to_string(m_guide.ProgressIndex()) +
            " | Area: \"" + m_areaName + "\" (Lv " + std::to_string(m_areaLevel) + ") | Match: " + matchedName;
        ImGui::PushStyleColor(ImGuiCol_Text, Ui::kMuted);
        ImGui::TextWrapped("%s", guideDiag.c_str());
        ImGui::PopStyleColor();
    }

    void DrawRingLegend() const {
        const auto legend = [](ImU32 color, const char* text) {
            const float h = ImGui::GetFrameHeight();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const ImU32 tint = Ui::Fade(ImGui::ColorConvertU32ToFloat4(color), 1.f);
            ImGui::GetWindowDrawList()->AddCircle(ImVec2(at.x + h * 0.5f, at.y + h * 0.5f), h * 0.32f, tint, 20, 2.f);
            ImGui::Dummy(ImVec2(h, h));
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(text);
        };
        Ui::Section(I18n::Tr("sec_exp_ring_colors"));
        ExpPlan::Bomb sample;
        legend(ExpBombColor(sample), I18n::Tr("legend_exp_other"));
        sample.HitsHenge = true;
        legend(ExpBombColor(sample), I18n::Tr("legend_exp_henge"));
        sample.HitsHenge = false;
        sample.HitsDerrick = true;
        legend(ExpBombColor(sample), I18n::Tr("legend_exp_derrick"));
        sample.HitsDerrick = false;
        sample.HitsRemnant = true;
        legend(ExpBombColor(sample), I18n::Tr("legend_exp_remnant"));
        sample.NewRunes = 1;
        legend(ExpBombColor(sample), I18n::Tr("legend_exp_golden"));
    }

    void DrawExpeditionPlanner() {
        ImGui::Spacing();
        Ui::Switch(I18n::TrId("settings_exp_planner_enable"), &m_s.ShowExpeditionPlanner);
        ImGui::BeginDisabled(!m_s.ShowExpeditionPlanner);
        Ui::Section(I18n::Tr("sec_exp_priorities"));
        Ui::Switch(I18n::TrId("settings_exp_biggest_last"), &m_s.ExpBiggestLast);
        Ui::Hint(I18n::Tr("hint_exp_biggest_last"));
        Ui::Switch(I18n::TrId("settings_exp_expensive"), &m_s.ExpPrioritizeExpensive);
        ImGui::BeginDisabled(!m_s.ExpPrioritizeExpensive);
        Ui::Slider(I18n::TrId("settings_exp_min_div"), &m_s.ExpMinDivPriority, 0.0f, 10.0f, "%.1f Div");
        if (const auto rates = ctx()->Prices.GetRates(); rates.divineInChaos > 0.f && rates.exaltedInChaos > 0.f) {
            const float chaos = m_s.ExpMinDivPriority * rates.divineInChaos;
            ImGui::TextDisabled("= %.0f Exalted = %.0f Chaos", chaos / rates.exaltedInChaos, chaos);
        }
        ImGui::EndDisabled();
        if (ImGui::Button(I18n::TrId("btn_exp_replan"))) m_expReplanNow = true;
        Ui::Hint(I18n::Tr("hint_exp_replan"));
        ImGui::SameLine();
        if (ImGui::Button(I18n::TrId("settings_exp_import"))) {
            m_expImportFailed = !m_s.ImportAsProfile(DirectoryPath());
            if (!m_expImportFailed) ProfileChanged();
        }
        if (m_expImportFailed) {
            ImGui::TextDisabled("Configs/radar/expedition.json could not be read");
        }

        Ui::Section(I18n::Tr("sec_exp_rerolls"));
        Ui::Switch(I18n::TrId("settings_exp_reroll"), &m_s.ExpRerollAdvice);
        Ui::Hint(I18n::Tr("hint_exp_reroll"));
        ImGui::BeginDisabled(!m_s.ExpRerollAdvice);
        const char* eager[] = { I18n::Tr("exp_reroll_careful"), I18n::Tr("exp_reroll_normal"), I18n::Tr("exp_reroll_eager") };
        Ui::Row(I18n::Tr("settings_exp_reroll_eager"));
        ImGui::Combo("##reroll_eager", &m_s.ExpRerollEager, eager, ExpRerolls::kEagerness);
        const char* off = I18n::Tr("exp_reroll_off");
        Ui::Slider(I18n::TrId("settings_exp_reroll_keep_div"), &m_s.ExpRerollKeepDiv, 0.f, 10.f, m_s.ExpRerollKeepDiv > 0.f ? "%.1f Div" : off);
        Ui::Slider(I18n::TrId("settings_exp_reroll_keep_runes"), &m_s.ExpRerollKeepRunes, 0, 10, m_s.ExpRerollKeepRunes > 0 ? "%d" : off);
        Ui::Slider(I18n::TrId("settings_exp_reroll_most"), &m_s.ExpRerollMost, 0, 20, m_s.ExpRerollMost > 0 ? "%d" : I18n::Tr("exp_reroll_no_limit"));
        ImGui::EndDisabled();

        Ui::Section(I18n::Tr("sec_exp_limits"));
        Ui::Switch(I18n::TrId("settings_exp_auto_mods"), &m_s.ExpAutoScaleMods);
        Ui::Hint(I18n::Tr("hint_exp_auto_mods"));
        const auto limits = [](const char* title, int* charges, int most, float* distance, float* radius) {
            Ui::Section(I18n::Tr(title));
            ImGui::PushID(title);
            Ui::Slider(I18n::TrId("settings_exp_charges"),      charges, 1, most);
            Ui::Slider(I18n::TrId("settings_exp_place_dist"),   distance, 40.f, 260.f, "%.1f");
            Ui::Slider(I18n::TrId("settings_exp_blast_radius"), radius, 10.f, 120.f, "%.1f");
            ImGui::PopID();
        };
        limits(I18n::Key("sec_exp_normal"), &m_s.ExpCharges, 30, &m_s.ExpMapPlaceRange, &m_s.ExpMapBlastSize);
        Ui::Slider(I18n::TrId("settings_exp_target_radius"), &m_s.ExpTargetRadius, 100.f, 1000.f, "%.0f");
        limits(I18n::Key("sec_exp_grand"), &m_s.ExpGrandCharges, 40, &m_s.ExpPlaceRange, &m_s.ExpBlastSize);
        ImGui::EndDisabled();
        ImGui::TextDisabled("%d targets | %d explosives (%+d%%), distance %.0f (%+d%%), radius %.0f (%+d%%)",
            static_cast<int>(m_expMarks.size()) + m_expRemnantsNear, m_expEffCharges, m_expModChargePct,
            m_expEffPlaceDist, m_expModPlacePct, m_expEffBlastRadius, m_expModRadiusPct);
        if (!m_expStatus.empty()) ImGui::TextDisabled("%s", m_expStatus.c_str());
    }

    void DrawExpeditionTargetWeights() {
        ImGui::Spacing();
        ImGui::TextDisabled("%s", I18n::Tr("hint_exp_targets"));
        const auto weight = [](const char* label, float* value) { Ui::Slider(label, value, 0.f, 100.f, "%.0f"); };
        weight(I18n::TrId("settings_exp_w_remnant"),   &m_s.ExpWeightRemnant);
        weight(I18n::TrId("settings_exp_w_logbook"),   &m_s.ExpWeightLogbook);
        weight(I18n::TrId("settings_exp_w_strongbox"), &m_s.ExpWeightStrongbox);
        weight(I18n::TrId("settings_exp_w_elite"),     &m_s.ExpWeightElite);
        weight(I18n::TrId("settings_exp_w_monster"),   &m_s.ExpWeightMonster);
        weight(I18n::TrId("settings_exp_w_other"),     &m_s.ExpWeightOther);
        DrawExpeditionChestTypes();
    }

    // One row for each chest type: its picture, whether the maps highlight it and its weight.
    void DrawExpeditionChestTypes() {
        Ui::Section(I18n::Tr("sec_exp_chests"));
        if (!ImGui::BeginTable("##exp_chests", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) return;
        ImGui::TableSetupColumn("##icon");
        ImGui::TableSetupColumn(I18n::Tr("settings_exp_col_chest"));
        ImGui::TableSetupColumn(I18n::Tr("settings_exp_col_highlight"));
        ImGui::TableSetupColumn(I18n::Tr("settings_exp_col_weight"), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        const float size = ImGui::GetFrameHeight() * 1.3f, down = (size - ImGui::GetFrameHeight()) * 0.5f;
        for (int i = 0; i < ExpChests::kCount; ++i) {
            ExpChests::Setting& chest = m_s.ExpChestTypes[i];
            const auto next = [&] {
                ImGui::TableNextColumn();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + down);
            };
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            DrawChestIcon(ImGui::GetWindowDrawList(), ImVec2(at.x + size * 0.5f, at.y + size * 0.5f), size, i, ImGui::GetStyle().Alpha);
            ImGui::Dummy(ImVec2(size, size));
            next();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(I18n::Tr(ExpChests::kTypes[i].NameKey));
            next();
            Ui::Switch("##highlight", &chest.Highlight);
            next();
            ImGui::SetNextItemWidth(-1.f);
            Ui::Bar("##weight", &chest.Weight, 0.f, 100.f, "%.0f");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    // The priority of every reward: those with one first, then all by group, or those a search finds.
    void DrawExpeditionRewards() {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, Ui::kMuted);
        ImGui::TextWrapped("%s", I18n::Tr("hint_exp_rewards"));
        ImGui::PopStyleColor();
        Ui::Switch(I18n::TrId("settings_exp_rewards_route"), &m_s.ExpRewardsLeadRoute);
        Ui::Hint(I18n::Tr("hint_exp_rewards_route"));

        ExpRewards::Priorities& set = m_s.ExpRewardPriorities;
        if (!ImGui::IsAnyItemActive()) {   // no row moves away under a slider
            m_expRewardOrder.assign(set.begin(), set.end());
            std::stable_sort(m_expRewardOrder.begin(), m_expRewardOrder.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        }
        // What a Remnant here offers and the list does not know.
        for (const auto& rs : m_runeshapes) {
            for (const auto& reward : rs.Rewards) {
                const std::string key = ExpRewards::KeyOf(reward.name, reward.recipeSize);
                if (!ExpRewards::ByKey().count(key)) m_expRewardsNew.try_emplace(key, ExpRewards::Reward{ reward.name, key });
            }
        }
        const auto counted = [](const char* name, size_t count) { return std::string(name) + " (" + std::to_string(count) + ")"; };

        m_rewardPricesLeft = 4;
        if (!m_expRewardOrder.empty()) {
            Ui::Section(counted(I18n::Tr("sec_exp_rewards_mine"), set.size()).c_str());
            std::vector<ExpRewards::Reward> mine;
            for (const auto& [key, priority] : m_expRewardOrder) {
                const auto known = ExpRewards::ByKey().find(key);
                const auto fresh = m_expRewardsNew.find(key);
                mine.push_back(known != ExpRewards::ByKey().end() ? *known->second
                               : fresh != m_expRewardsNew.end()   ? fresh->second : ExpRewards::Reward{ key, key });
            }
            DrawRewardRows("##exp_rewards_mine", mine, true);
        }

        std::vector<ExpRewards::Group> groups = ExpRewards::All();
        if (!m_expRewardsNew.empty()) {
            groups.push_back({ "exp_reward_new", {} });
            for (const auto& [key, reward] : m_expRewardsNew) groups.back().Rewards.push_back(reward);
        }
        size_t all = 0;
        for (const auto& group : groups) all += group.Rewards.size();
        Ui::Section(counted(I18n::Tr("sec_exp_rewards_all"), all).c_str());
        ImGui::SetNextItemWidth(-1.f);
        ImGui::InputTextWithHint("##exp_reward_search", I18n::Tr("hint_exp_rewards_search"), m_expRewardSearch, sizeof(m_expRewardSearch));
        const std::string wanted = AsciiLower(std::string(m_expRewardSearch));
        for (size_t i = 0; i < groups.size(); ++i) {
            auto& rewards = groups[i].Rewards;
            if (!wanted.empty()) {
                std::erase_if(rewards, [&](const ExpRewards::Reward& r) { return AsciiLower(r.Name).find(wanted) == std::string::npos; });
                if (rewards.empty()) continue;
                ImGui::SetNextItemOpen(true);
            }
            // Under another id while searching, so that the groups are as before when it is cleared.
            const std::string label = counted(I18n::Tr(groups[i].NameKey), rewards.size()) + (wanted.empty() ? "###exp_rewards_" : "###exp_rewards_found_") + std::to_string(i);
            if (ImGui::CollapsingHeader(label.c_str())) DrawRewardRows(("##rows_" + std::to_string(i)).c_str(), rewards, false);
        }
    }

    // A row for each reward: its picture, name, price and priority, and a button to clear that if `clear`.
    void DrawRewardRows(const char* id, const std::vector<ExpRewards::Reward>& rewards, bool clear) {
        if (!ImGui::BeginTable(id, clear ? 5 : 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) return;
        ImGui::TableSetupColumn("##icon");
        ImGui::TableSetupColumn("##name", ImGuiTableColumnFlags_WidthStretch, 1.1f);
        ImGui::TableSetupColumn("##price", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 4.f);
        ImGui::TableSetupColumn("##priority", ImGuiTableColumnFlags_WidthStretch, 1.f);
        if (clear) ImGui::TableSetupColumn("##clear");
        const PluginSDK::PriceRates rates = ctx()->Prices.GetRates();
        const float size = ImGui::GetFrameHeight();
        for (const ExpRewards::Reward& reward : rewards) {
            ImGui::PushID(reward.Key.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const ImVec2 at = ImGui::GetCursorScreenPos(), end(at.x + size, at.y + size);
            const RewardPrice* price = ImGui::IsRectVisible(at, end) ? PriceOf(reward) : nullptr;
            if (auto* icon = price ? Icon(price->IconPath) : nullptr) {
                ImGui::GetWindowDrawList()->AddImage(IconId(icon), at, end, ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), ImGui::GetColorU32(IM_COL32_WHITE));
            }
            ImGui::Dummy(ImVec2(size, size));
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(reward.Name.c_str());
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", price ? FormatRuneshapePrice(price->Chaos, rates).c_str() : "-");
            ImGui::TableNextColumn();
            const auto had = m_s.ExpRewardPriorities.find(reward.Key);
            float priority = had == m_s.ExpRewardPriorities.end() ? 0.f : had->second;
            ImGui::SetNextItemWidth(-1.f);
            bool changed = Ui::Bar("##priority", &priority, 0.f, 100.f, priority > 0.f ? "%.0f" : I18n::Tr("exp_reward_none"));
            if (clear) {
                ImGui::TableNextColumn();
                if (ImGui::Button("x")) { priority = 0.f; changed = true; }
                Ui::Hint(I18n::Tr("hint_exp_rewards_clear"));
            }
            priority = std::clamp(std::round(priority), 0.f, 100.f);
            if (changed && priority > 0.f) m_s.ExpRewardPriorities[reward.Key] = priority;
            else if (changed) m_s.ExpRewardPriorities.erase(reward.Key);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    struct RewardPrice {
        std::string IconPath;
        float       Chaos = 0.f;
        std::chrono::steady_clock::time_point AskAt{};
    };

    // Asked again every minute, and only a few in one frame.
    const RewardPrice* PriceOf(const ExpRewards::Reward& reward) {
        const auto now = std::chrono::steady_clock::now();
        RewardPrice& kept = m_rewardPrices[reward.Key];
        if (now >= kept.AskAt && m_rewardPricesLeft > 0) {
            --m_rewardPricesLeft;
            const auto price = ctx()->Prices.LookupPrice(reward.Name);
            kept = { price.iconPath, price.found ? price.chaos : 0.f, now + std::chrono::minutes(1) };
        }
        return &kept;
    }

    void DrawExpeditionRelicWeights() {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, Ui::kMuted);
        ImGui::TextWrapped("%s", I18n::Tr("settings_exp_relic_hint"));
        ImGui::PopStyleColor();
        Ui::Slider(I18n::TrId("settings_exp_w_relic"), &m_s.ExpWeightRelic, -100.f, 100.f, "%.0f");
        const auto sliders = [&](const auto& mods, float lowest, float highest) {
            for (const ExpRelics::Mod& mod : mods) {
                ImGui::PushID(mod.Id);
                Ui::Slider(mod.Name, &m_s.ExpRelicMods[mod.Id], lowest, highest, "%.0f");
                ImGui::PopID();
            }
        };
        Ui::Section(I18n::Tr("settings_exp_relic_up"));
        sliders(ExpRelics::kUpsides, 0.f, 100.f);
        Ui::Section(I18n::Tr("settings_exp_relic_down"));
        sliders(ExpRelics::kDownsides, -100.f, 0.f);
        for (auto& [mod, weight] : m_s.ExpRelicMods) {
            if (ExpRelics::Known(mod)) continue;
            std::string name = mod;
            if (name.rfind("ExpeditionRelic", 0) == 0) name.erase(0, 15);
            Ui::Slider((name + "##relic_" + mod).c_str(), &weight, -100.f, 100.f, "%.0f");
        }
    }

    void DrawExpeditionRuneWeights() {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, Ui::kMuted);
        ImGui::TextWrapped("%s", I18n::Tr("settings_exp_transfer_hint"));
        ImGui::PopStyleColor();
        if (ImGui::BeginTable("##exp_runes", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("##icon");
            ImGui::TableSetupColumn("##rune");
            ImGui::TableSetupColumn(I18n::Tr("settings_exp_col_weight"), ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn(I18n::Tr("settings_exp_col_transfer"), ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();
            const float size = ImGui::GetFrameHeight();
            for (int r = 0; r < ExpPlan::kRuneCount; ++r) {
                ImGui::PushID(r);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (ID3D11ShaderResourceView* icon = RuneIconByRow(r)) ImGui::Image(IconId(icon), ImVec2(size, size));
                else ImGui::Dummy(ImVec2(size, size));
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(ExpRunes::Name(r));
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth(-1.f);
                Ui::Bar("##weight", &m_s.ExpRuneWeights[r], 0.f, 100.f, "%.0f");
                ImGui::TableNextColumn();
                const bool follows = m_s.ExpTransferWeights[r] < 0.f;
                float shown = ExpTransferWeight(r);
                if (follows) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.5f);
                ImGui::SetNextItemWidth(-1.f);
                if (Ui::Bar("##transfer", &shown, 0.f, 100.f, "%.0f")) m_s.ExpTransferWeights[r] = shown;
                if (follows) ImGui::PopStyleVar();
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m_s.ExpTransferWeights[r] = -1.f;
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }

    // What the planner saw and decided, to check its guesses against the game.
    void DumpExpeditionPlan(std::ostream& out) {
        out << "\n=== EXPEDITION PLAN ===\nstatus=" << m_expStatus << " start=(" << m_expStart.X << "," << m_expStart.Y
            << ") charges=" << m_expEffCharges << " place=" << m_expEffPlaceDist << " radius=" << m_expEffBlastRadius << "\n";
        out << "counter total=" << m_expCounter.Total() << " estimate=" << m_expEstimate << " tries=" << m_expCounterTries;
        uintptr_t control = m_expCounterAt;
        if (control) out << " text='" << ctx()->Ui.GetStringId(control) << "' ";
        for (int k = 0; k < 8 && control; ++k, control = ctx()->Ui.Read(control).ParentAddress) out << "<" << ctx()->Ui.GetControlName(control);
        out << "\n";
        for (const auto& line : m_expReplans) out << "computed " << line << "\n";
        for (const auto& [id, mark] : m_expMarks) {
            if (!OnMoorOfFallenSkies()) break;
            out << "mark id=" << id << " kind=" << static_cast<int>(mark.Kind) << " grid=(" << mark.X << "," << mark.Y << ") model=" << mark.Model;
            for (const auto& mod : mark.Mods) out << " " << mod;
            out << "\n";
        }
        for (const uint32_t id : m_expUndone) out << "taken back id=" << id << "\n";
        for (const auto& p : m_expPlaced) out << "placed id=" << p.Id << " grid=(" << p.X << "," << p.Y << ")\n";
        for (size_t i = 0; i < m_expBombs.size(); ++i) {
            const auto& b = m_expBombs[i];
            out << (i < m_expDone ? "done" : "next") << " #" << ExpBombNumber(i) << " grid=(" << b.X << "," << b.Y
                << ") gain=" << b.Gain << " hits=" << b.Hits.size() << " runes=";
            for (int r = 0; r < ExpPlan::kRuneCount; ++r) {
                if (b.NewRunes >> r & 1) out << ExpPlan::kRunes[r] << " ";
            }
            out << "\n";
        }
        out << "open list: device=" << m_expFrameDevice << " line=" << (m_expFrameRow ? "found" : "none") << "\n";
        for (const auto& rs : m_runeshapes) {
            const auto advice = m_expAdvice.find(rs.Device.entityId);
            if (advice == m_expAdvice.end() || advice->second.Reward < 0 ||
                advice->second.Reward >= static_cast<int>(rs.Rewards.size())) continue;
            out << "suggested device=" << rs.Device.entityId << " holes=" << rs.Device.holeCount << " rewards=" << rs.Rewards.size()
                << " '" << RuneshapeLabel(rs.Rewards[advice->second.Reward]) << "' " << AdviceReason(advice->second) << "\n";
        }
        // Where the game keeps the explosives' number, distance and radius is not known yet: write down
        // the state of the Expedition's own objects and every number the game shows on screen.
        for (const auto type : { PluginSDK::EntityType::Renderable, PluginSDK::EntityType::OtherImportant,
                                 PluginSDK::EntityType::Unidentified, PluginSDK::EntityType::ExpeditionRemnant }) {
            for (const auto& e : ctx()->Game.GetSnapshot(type).Entities) {
                const std::string path = AsciiLower(e.Path);
                if (path.find("expeditiondetonator") == std::string::npos && path.find("expeditionexplosive") == std::string::npos &&
                    path.find("/sentinel/") == std::string::npos && path.find("expeditionplacement") == std::string::npos && path.find("expeditionrelic") == std::string::npos &&
                    path.find("henge") == std::string::npos && path.find("expedition2encounter") == std::string::npos) continue;
                out << "object " << path << " id=" << e.Id << " grid=(" << e.GridPositionX << "," << e.GridPositionY << ") states:";
                for (const auto& [name, value] : ReadNamedStates(e)) out << " " << name << "=" << value;
                if (e.Components.HasStats()) {
                    out << " stats:";
                    for (const auto& st : ctx()->Components.EnumerateStats(e.Components.Stats)) out << " " << st.Key << "=" << st.Value;
                }
                if (e.Components.OMP) {
                    out << " mods:";
                    for (const auto& mod : ctx()->Components.EnumerateMonsterMods(e.Components.OMP)) out << " " << mod.Id;
                }
                out << "\n";
            }
        }
        std::vector<std::pair<uintptr_t, int>> queue{ { ctx()->Ui.GetGameUiRoot(), 0 } };
        for (size_t at = 0; at < queue.size() && at < 6000; ++at) {
            const auto [node, depth] = queue[at];
            if (!node || !ctx()->Ui.IsVisible(node)) continue;
            const std::string text = ctx()->Ui.GetStringId(node);
            if (!text.empty() && text.size() <= 7 && text.find_first_not_of("0123456789/ ") == std::string::npos) {
                std::string names;
                uintptr_t up = node;
                for (int k = 0; k < 5 && up; ++k, up = ctx()->Ui.Read(up).ParentAddress) names += "<" + ctx()->Ui.GetControlName(up);
                float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
                ctx()->Ui.ComputeScreenRect(node, x, y, w, h);
                out << "number '" << text << "' depth=" << depth << " at=(" << x << "," << y << ") " << names << "\n";
            }
            if (depth < 14) for (const uintptr_t child : ctx()->Ui.GetChildren(node)) queue.push_back({ child, depth + 1 });
        }
        std::unordered_map<std::string, int> models;
        for (const auto& [id, m] : m_expMarks) ++models[std::to_string(static_cast<int>(m.Kind)) + " " + m.Model];
        for (const auto& [model, count] : models) out << "marker kind " << model << " x" << count << "\n";
    }

    ZonePathSettings                      m_s;
    LevelingGuide                         m_guide;
    PluginSDK::WalkableGridHandle         m_walkable;
    PluginSDK::HeightGridHandle           m_heights;
    PluginSDK::AreaRooms                  m_rooms;
    std::string                           m_areaId;
    std::string                           m_areaName;
    std::string                           m_charName;
    std::string                           m_charKey;
    int                                   m_playerLevel     = 0;
    int                                   m_areaLevel       = 0;
    int                                   m_lastVendorCheckedLevel = 0;
    int                                   m_lastFlaskTier          = 0;
    int                                   m_lastFlaskAct           = 0;
    bool                                  m_questDropCollected     = false;
    std::chrono::steady_clock::time_point m_lastQuestDropCheck{};
    std::string                           m_statusMsg;
    int                                   m_guideZoneIdx    = -1;
    int                                   m_manualZoneIdx   = -1;
    std::chrono::steady_clock::time_point m_lastAreaCheck{};
    std::vector<TargetEntry>              m_targets;
    std::vector<PluginSDK::Entity>        m_transitions;
    std::vector<PluginSDK::Entity>        m_waypoints;
    std::vector<PluginSDK::Entity>        m_checkpoints;
    std::vector<PluginSDK::Entity>        m_rituals;
    std::vector<PluginSDK::Entity>        m_abysses;
    std::vector<PluginSDK::Entity>        m_breaches;
    std::vector<PluginSDK::Entity>        m_seenDeliShards;
    static constexpr int                  kWispProbeTypes = 3;
    // Area instance -> entity id -> last known wisp.
    std::unordered_map<std::string, std::unordered_map<uint32_t, WispDot>> m_wispAreas;
    std::string                           m_wispAreaKey;
    std::unordered_map<std::string, std::unordered_map<uint32_t, BoxDot>> m_boxAreas;
    std::chrono::steady_clock::time_point m_lastBoxScan{};
    ID3D11ShaderResourceView*             m_wispIcons[static_cast<size_t>(Wisp::Type::Unknown) + 1] = {};
    bool                                  m_wispIconsTried = false;
    float                                 m_wispPlayerZ = 0.f;
    ImVec2                                m_wispPlayerGrid{ 0.f, 0.f };
    ImVec2                                m_miniMapHalf{ 0.f, 0.f };
    int                                   m_wispProbeNext = 0;
    bool                                  m_wispScanOn = false;
    bool                                  m_sleepingDumpPending = false;
    std::chrono::steady_clock::time_point m_sleepingDumpAt{};
    bool                                  m_wispProbeHit[kWispProbeTypes] = {};
    std::chrono::steady_clock::time_point m_lastWispScan{};
    std::chrono::steady_clock::time_point m_lastWispProbe{};
    std::vector<PluginSDK::Entity>        m_expeditions;
    std::vector<RuneshapeEntry>           m_runeshapes;
    std::unordered_map<uint64_t, RuneshapePos> m_runeshapePos;
    std::unordered_map<uint64_t, RuneshapeOffer> m_runeshapeOffers;
    std::unordered_map<uint64_t, RewardPick> m_runeshapePicks;
    std::unordered_map<uint64_t, Inscription> m_inscribed;
    std::unordered_map<uint64_t, std::vector<int>> m_goldSlots;   // as the game holds them
    bool                                  m_goldAgrees = false;
    std::unordered_map<uint64_t, std::unordered_set<std::string>> m_runeshapeListed;   // what the game's list named
    std::vector<ExpRecipes::Recipe>       m_expRunesOfRewards;
    mutable std::unordered_map<std::string, RuneSet> m_expRuneSets;
    bool                                  m_expRecipesAsked = false;
    std::vector<ListRow>                  m_listRows;                 // of the game's list, while it is open
    std::pair<uint64_t, std::chrono::steady_clock::time_point> m_pickCheck{};
    bool                                  m_pickButtonWasDown = false;
    std::unordered_map<std::string, IconPath> m_rewardIconPaths;
    std::unordered_map<std::string, RewardPrice> m_rewardPrices;       // for the settings page
    int                                   m_rewardPricesLeft = 0;      // to ask for in this frame
    std::vector<std::pair<std::string, float>> m_expRewardOrder;       // rewards with a priority, highest first
    std::map<std::string, ExpRewards::Reward> m_expRewardsNew;         // offered in the game, missing in the list
    char                                  m_expRewardSearch[48] = {};
    std::unordered_map<std::string, IconSlot> m_icons;
    int                                   m_iconFrame = -1;
    std::chrono::steady_clock::time_point m_lastRuneshapeScan{};
    uint64_t                              m_hoveredRuneshape = 0;
    int                                   m_hoveredRune = -1;
    bool                                  m_runeKeyWasDown = false;
    const int*                            m_keyCapture = nullptr;     // the setting that waits for a key
    std::chrono::steady_clock::time_point m_keyCaptureDrawn{};
    bool                                  m_takesMouse = false;        // the mouse is on one of our windows
    HWND                                  m_overlayWindow = nullptr;   // while kept from coming to the front
    HudTitle                              m_runeTitle;
    HudTitle                              m_strongboxTitle;
    HudTitle                              m_templeTitle;
    ManaWindow::Timer                     m_manaWindow;
    std::chrono::steady_clock::time_point m_manaWindowTime{};
    std::chrono::steady_clock::time_point m_manaBuffTime{};
    bool                                  m_manaBuffOn = false;
    TempleReader::Reader                  m_temple;
    // On the way to a map on the atlas.
    struct AtlasTrip {
        Atlas::Grid  To;
        std::chrono::steady_clock::time_point Began{}, Still{};
        Atlas::Point Last{ -1e9f, -1e9f };        // the middle of the screen, on the board
        bool         Listed = false;
        int          Pulls = 0;
        int          Stuck = 0;
        Atlas::Point Before, From;                // the middle of the screen before the last pull, and where that began
        float        Left = 0.f, Length = 0.f;    // how far it was then, and how long the pull was
        std::vector<Atlas::Point> Bad;            // where pulls did nothing
        POINT        Mouse{};                     // where the last pull left the mouse
    };
    HudTitle                              m_atlasTitle;
    Atlas::Book                           m_atlasBook;
    Atlas::Mouse                          m_atlasMouse;
    std::optional<AtlasTrip>              m_atlasTrip;
    std::map<Atlas::Grid, std::string>    m_atlasNames;
    std::map<Atlas::Grid, int>            m_atlasTries;       // at reading a name, since the atlas was opened
    std::set<Atlas::Grid>                 m_atlasReady;
    std::map<Atlas::Grid, AtlasSpot>      m_atlasSpots;       // of the bookmarked maps, on the screen
    std::vector<Atlas::Point>             m_atlasDots;        // of all maps
    std::optional<Atlas::View>            m_atlasView;
    std::chrono::steady_clock::time_point m_atlasNextView{};
    Atlas::Box                            m_atlasBox;         // our list
    std::string                           m_atlasChar;
    bool                                  m_atlasOpen = false, m_atlasLoaded = false;
    std::chrono::steady_clock::time_point m_atlasNextRead{}, m_atlasNoteUntil{}, m_atlasFlashUntil{};
    std::optional<std::chrono::steady_clock::time_point> m_atlasLogAt;
    std::optional<Atlas::Grid>            m_atlasFlash;       // the map the mouse was just brought to
    std::string                           m_atlasNote;
    int                                   m_atlasLogLines = 0;
    char                                  m_atlasTyped[96]{}, m_atlasTypedContent[96]{};
    Atlas::ContentReader                  m_atlasContentReader;
    std::map<Atlas::Grid, Atlas::Content> m_atlasContents;
    size_t                                m_atlasNextContent = 0;
    int                                   m_atlasContentRounds = 0;
    TempleAtlas::Reader m_templeAtlas;
    TempleView::Pictures                  m_templePictures;
    bool                                  m_templePicturesTried = false;
    std::shared_ptr<TemplePlanned>        m_templePlanned;   // the newest plan that is ready
    std::future<std::shared_ptr<TemplePlanned>> m_templeJob; // the one being worked out
    bool                                  m_templeStale = true;
    std::vector<int>                      m_templeFocus;     // the tiles of the step the mouse is on
    Temple::Board                         m_templeBoard{};   // what the plan was made for
    std::vector<Temple::Card>             m_templeCards;
    Temple::Medallions                    m_templeHeld;
    std::vector<int>                      m_templeLocked;    // the rooms a lock medallion was used on
    int                                   m_templeGoal = -1;
    std::string                           m_templeLink;
    bool                                  m_templeMedallions = true;
    bool                                  m_templeSeen = false, m_templeSeenTried = false;   // read from the console or its file
    std::vector<int>                      m_templeTabFocus;
    ImVec2                                m_hoveredRowMin{ 0.f, 0.f };
    ImVec2                                m_hoveredRowMax{ 0.f, 0.f };
    std::unordered_set<uint64_t>          m_toggledRuneshapes;
    std::unordered_map<uint32_t, ExpMark> m_expMarks;
    std::unordered_map<uint32_t, ExpPoint> m_expDetonators;
    std::unordered_set<uint32_t>          m_expDetonated;
    std::vector<ExpPoint>                 m_expPlaced;
    std::unordered_map<uint32_t, ExpPoint> m_expPlacedKnown;           // also those too far away to be listed
    std::vector<ExpPoint>                 m_expSpent;                  // went off in this area
    std::unordered_set<uint32_t>          m_expPlacedSeen;             // listed in the scan before
    ExpPlan::TakenBackWatch               m_expTakenBack;
    std::unordered_map<uint32_t, int>     m_expMissing;                // scans they were not listed in, though near
    float                                 m_expLongest = 0.f;          // the largest placement distance in this area
    std::unordered_map<uint32_t, uint32_t> m_expTogether;              // the highest id each was listed beside
    std::vector<uint32_t>                 m_expChain;                  // those the route was last set against
    std::unordered_set<uint32_t>          m_expUndone;                 // taken back, though maybe still listed
    ExpPlan::ChargeCounter                m_expCounter;
    uintptr_t                             m_expCounterAt = 0;          // the control that shows the number
    int                                   m_expCounterTries = 0;
    int                                   m_expEstimate = 0;           // explosives by the settings and map mods
    std::chrono::steady_clock::time_point m_expCounterSearch{};
    std::unordered_map<uint64_t, ExpPlan::Node> m_expRemnants;         // likewise
    std::vector<ExpPoint>                 m_expPlacedBefore;           // explosives and marks of the scan before
    std::unordered_map<uint32_t, ExpMark> m_expMarksBefore;
    std::set<std::string>                 m_expChestKinds;             // icon and model of the chests seen in this area
    std::array<std::pair<int, int>, ExpChests::kTypes.size()> m_expChestTotals{};   // caught by the explosives, seen
    std::unordered_map<uint64_t, ExpAdvice> m_expAdvice;               // by device, for the game's list
    uint64_t                              m_expFrameDevice = 0;        // whose list is open
    ExpAdvice                             m_expHeld;                   // shown while it is open
    uint64_t                              m_expHeldDevice = 0;
    uintptr_t                             m_expListTitle = 0;          // of the game's list
    std::chrono::steady_clock::time_point m_expTitleSearch{};
    std::unordered_map<uint64_t, NamedTexts> m_listNamed;              // by Remnant
    bool                                  m_expListLogged = false;
    int                                   m_expHeldVersion = 0;
    ExpRewards::Priorities                m_expHeldPriorities;
    std::string                           m_expHeldLabel;
    std::string                           m_expHeldRunes;
    bool                                  m_expRerolled = false;
    std::unordered_map<uint64_t, ExpRerolls::Rating> m_rerolls;        // by device
    std::vector<uint64_t>                 m_rerollBest;                // the recommended ones, best first
    std::string                           m_rerollsLogged;
    int                                   m_rerollsUsed = 0;
    std::vector<std::string>              m_rerollKeys;                // reward of each recipe
    std::vector<float>                    m_rerollUnits;               // and the price of one, in Chaos
    size_t                                m_rerollPriced = 0;          // asked for so far
    bool                                  m_rerollsPriced = false;
    std::chrono::steady_clock::time_point m_rerollPricesAt{};
    std::unordered_set<uint64_t>          m_remnantsRecorded;
    std::chrono::steady_clock::time_point m_remnantModsAt{};
    int                                   m_leastSlots = 0;      // N of "All Verisium Remnants have at least N Rune slots"
    int                                   m_promisedSlots = 0;   // N of "+1 Verisium Remnant with at least N Rune slots"
    bool                                  m_expSettled = false;        // see ExpPlan::Change
    bool                                  m_expNewTargets = false;     // not in the route shown
    std::vector<std::string>              m_expReplans;                // when and why it was computed
    int                                   m_expRemnantsNear = 0;
    ExpPoint                              m_expStart;
    float                                 m_expPlayerX = 0.f;
    float                                 m_expPlayerY = 0.f;
    ExpPlan::Solver                       m_expSolver;
    std::vector<ExpPlan::Bomb>            m_expBombs;          // the route shown, its Hits rows of m_expNodes
    std::vector<ExpPlan::Node>            m_expNodes;
    size_t                                m_expDone = 0;       // points of it already placed
    size_t                                m_expPlacedAtPlan = 0;
    uint64_t                              m_expTargetSig = 0;          // what the route was planned for
    uint64_t                              m_expSettingSig = 0;
    uint64_t                              m_expSettingSeen = 0;        // of the scan before
    std::chrono::steady_clock::time_point m_lastExpSolve{};
    bool                                  m_expOnlyIfBetter = false;   // the running search may only improve the route
    bool                                  m_expKept = false;           // the route shown is older than the last search
    float                                 m_expScore = 0.f;
    bool                                  m_expImportFailed = false;
    std::string                           m_expWindowState;
    std::chrono::steady_clock::time_point m_expWindowSeen{};
    std::vector<ImVec2>                   m_expWindowBox;              // corners of the window as last drawn
    enum class ProfileAsk { None, Add, Rename, Remove, Reset };
    ProfileAsk                            m_expProfileAsk = ProfileAsk::None;
    std::string                           m_expProfileName;            // as typed
    bool                                  m_expReplanNow = false;      // asked for in the settings, or by a pick
    std::string                           m_expReplanWhy = "asked for";
    int                                   m_expCableGround = 2;        // the least ground a cable may lie on, 0 = any: see LearnFromPlaced
    std::unordered_set<uint64_t>          m_expPicks;                  // Remnants ticked in the list
    bool                                  m_expPicksOnly = false;      // the route goes to these alone
    std::string                           m_expStatus;
    std::unordered_map<uint32_t, ExpPoint> m_expEncounters;   // Remnants by their object, on the Moor
    std::vector<ExpPlan::Node>            m_expHengeSite;     // all targets where there are henges
    ExpPlan::HengeCount                   m_expHenges;
    uintptr_t                             m_expFrameRow = 0;
    std::chrono::steady_clock::time_point m_lastExpFrameRead{};
    int                                   m_expEffCharges     = 5;
    float                                 m_expEffPlaceDist   = 107.5f;
    float                                 m_expEffBlastRadius = 35.f;
    int                                   m_expModRadiusPct   = 0;
    std::string                           m_expLimitsLogged;
    int                                   m_expModPlacePct    = 0;
    int                                   m_expModChargePct   = 0;
    std::chrono::steady_clock::time_point m_lastExpPlanTime{};
    bool                                  m_isEndgame = false;
    std::vector<WalkPoint>                m_levels[kLevels];
    std::vector<ImVec2>                   m_dots;
    float                                 m_heightFactor    = 0.f;
    int                                   m_lastPathPlayerX = -99999;
    int                                   m_lastPathPlayerY = -99999;
    std::chrono::steady_clock::time_point m_lastPathTime{};
    struct SlowPart { int Times = 0; float Worst = 0.f; std::chrono::steady_clock::time_point Logged{}; };
    std::map<std::string, SlowPart>       m_slow;
    int                                   m_slowLines = 0;
    std::map<std::pair<int, int>, MarkerWay> m_markerWays;            // by the marker's place
    size_t                                m_pathNext = 0;          // the target whose way is looked for next
    bool                                  m_pathRetry = true;      // also those out of reach the last time
    int                                   m_pathRetryX = 0;
    int                                   m_pathRetryY = 0;
    std::chrono::steady_clock::time_point m_lastVendorCheck{};
    bool                                  m_forceRescan     = false;
    bool                                  m_isTownOrHideout = false;
    bool                                  m_vendorWasOpen   = false;
    std::atomic<bool>                     m_vendorPasting{ false };
    bool                                  m_timerRunning     = false;
    bool                                  m_timerFocusPaused = false;
    double                                m_timerTotalSec    = 0.0;
    double                                m_timerActSec      = 0.0;
    double                                m_timerZoneSec     = 0.0;
    int                                   m_timerAct         = 0;
    double                                m_actSplits[4]     = { 0.0, 0.0, 0.0, 0.0 };
    std::chrono::steady_clock::time_point m_timerLastTick{};
    std::chrono::steady_clock::time_point m_timerLastSave{};
};

extern "C" PLUGIN_API PluginSDK::Plugin* CreatePlugin() {
    return new ZonePathRadarPlugin();
}

extern "C" PLUGIN_API void DestroyPlugin(PluginSDK::Plugin* p) {
    delete p;
}

POEFIXER_PLUGIN_INFO(
    "AntiGatekeep",
    "AntiGatekeep",
    "2.0.3",
    "satriop271",
    "Campaign speedrun guide, XP/vendor alerts, and endgame league radar for PoE 2.")
