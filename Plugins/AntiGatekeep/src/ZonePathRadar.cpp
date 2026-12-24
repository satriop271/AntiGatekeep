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

#include "ExpeditionPlanner.h"
#include "IconTexture.h"
#include "LevelingGuide.h"
#include "Pathfinder.h"
#include "Strongbox.h"
#include "WispInfo.h"
#include "ZonePathSettings.h"

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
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
        m_radarRuneWeights = ExpPlan::LoadRadarRuneWeights(DirectoryPath());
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
        m_runeshapeRewards.clear();
        m_expandedRuneshapes.clear();
        m_expPlan = ExpPlan::Result{};
        ctx()->Log.Info("ZonePathRadar disabled");
    }

    void DrawSettings() override {
        if (ctx()->ImGuiContext) {
            ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
        }

        if (ImGui::CollapsingHeader(I18n::TrId("sec_map_lines"), ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox(I18n::TrId("settings_draw_paths"),       &m_s.DrawPathLines);
            ImGui::Checkbox(I18n::TrId("settings_draw_labels"),      &m_s.DrawTargetLabels);
            ImGui::Checkbox(I18n::TrId("settings_auto_heuristic"),   &m_s.UseAutoHeuristic);
            ImGui::Checkbox(I18n::TrId("settings_draw_transitions"), &m_s.DrawTransitions);
            ImGui::Checkbox(I18n::TrId("settings_draw_waypoints"),   &m_s.DrawWaypoints);
            ImGui::Checkbox(I18n::TrId("settings_draw_checkpoints"), &m_s.DrawCheckpoints);
            ImGui::Checkbox(I18n::TrId("settings_draw_walkable"),    &m_s.DrawWalkable);
            ImGui::SliderFloat(I18n::TrId("settings_line_thickness"), &m_s.LineThickness, 1.0f, 8.0f, "%.1f");
            ImGui::SliderFloat(I18n::TrId("settings_line_opacity"),   &m_s.LineAlpha,     0.05f, 1.0f, "%.2f");
            ImGui::SliderFloat(I18n::TrId("settings_dot_radius"),     &m_s.DotRadius,     2.0f, 12.0f, "%.1f");
        }

        if (ImGui::CollapsingHeader(I18n::TrId("sec_endgame"), ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox(I18n::TrId("settings_autohide_campaign_endgame"), &m_s.AutoHideCampaignInEndgame);
            ImGui::Checkbox(I18n::TrId("settings_show_map_boss_line"),        &m_s.ShowMapBossLine);
            ImGui::Checkbox(I18n::TrId("settings_show_league_chest_dot"),     &m_s.ShowMechanic);
            ImGui::SameLine();
            ImGui::Checkbox(I18n::TrId("settings_show_league_chest_line"),    &m_s.DrawMechanicLine);
            ImGui::Checkbox(I18n::TrId("settings_show_ritual_dot"),           &m_s.ShowRitualDot);
            ImGui::SameLine();
            ImGui::Checkbox(I18n::TrId("settings_show_ritual_line"),          &m_s.ShowRitualLine);
            ImGui::Checkbox(I18n::TrId("settings_show_abyss_dot"),            &m_s.ShowAbyssDot);
            ImGui::SameLine();
            ImGui::Checkbox(I18n::TrId("settings_show_abyss_line"),           &m_s.ShowAbyssLine);
            ImGui::Checkbox(I18n::TrId("settings_show_breach_dot"),           &m_s.ShowBreachDot);
            ImGui::SameLine();
            ImGui::Checkbox(I18n::TrId("settings_show_breach_line"),          &m_s.ShowBreachLine);
            ImGui::Checkbox(I18n::TrId("settings_show_expedition_dot"),       &m_s.ShowExpeditionDot);
            ImGui::SameLine();
            ImGui::Checkbox(I18n::TrId("settings_show_expedition_line"),      &m_s.ShowExpeditionLine);
            ImGui::Checkbox(I18n::TrId("settings_show_vaal_temple_dot"),      &m_s.ShowVaalTempleDot);
            ImGui::SameLine();
            ImGui::Checkbox(I18n::TrId("settings_show_vaal_temple_line"),     &m_s.ShowVaalTempleLine);
            ImGui::Checkbox(I18n::TrId("settings_show_stone_circle_dot"),     &m_s.ShowStoneCircleDot);
            ImGui::SameLine();
            ImGui::Checkbox(I18n::TrId("settings_show_stone_circle_line"),    &m_s.ShowStoneCircleLine);
        }

        if (ImGui::CollapsingHeader(I18n::TrId("sec_monster_radar"))) {
            ImGui::Checkbox(I18n::TrId("settings_show_rare_monsters"),   &m_s.ShowRareMonsters);
            ImGui::Checkbox(I18n::TrId("settings_show_unique_monsters"), &m_s.ShowUniqueMonsters);
            ImGui::Checkbox(I18n::TrId("settings_show_magic_monsters"),  &m_s.ShowMagicMonsters);
            ImGui::SliderFloat(I18n::TrId("settings_monster_dot_radius"), &m_s.MonsterDotRadius, 2.0f, 12.0f, "%.1f px");
        }

        if (ImGui::CollapsingHeader(I18n::TrId("sec_wisp_radar"))) {
            ImGui::Checkbox(I18n::TrId("settings_show_wisps"),      &m_s.ShowWisps);
            ImGui::Checkbox(I18n::TrId("settings_show_wisp_names"), &m_s.ShowWispNames);
            ImGui::Checkbox(I18n::TrId("settings_show_wisps_minimap"), &m_s.ShowWispsMinimap);
            if (ImGui::Button(I18n::TrId("settings_wisps_forget"))) m_wispAreas.clear();
            ImGui::SliderFloat(I18n::TrId("settings_wisp_icon_size"), &m_s.WispIconSize, 3.0f, 16.0f, "%.1f px");
            ImGui::ColorEdit4(I18n::TrId("color_wisp_wild"), &m_s.WispWildColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_wisp_primal"), &m_s.WispPrimalColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_wisp_vivid"), &m_s.WispVividColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_wisp_sacred"), &m_s.WispSacredColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_wisp_blood"), &m_s.WispBloodColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_wisp_other"), &m_s.WispOtherColor.x);
        }

        if (ImGui::CollapsingHeader(I18n::TrId("sec_strongbox"))) {
            ImGui::Checkbox(I18n::TrId("settings_show_strongboxes"),      &m_s.ShowStrongboxes);
            ImGui::Checkbox(I18n::TrId("settings_show_strongbox_names"), &m_s.ShowStrongboxNames);
            ImGui::Checkbox(I18n::TrId("settings_show_strongbox_hud"),   &m_s.ShowStrongboxHud);
            ImGui::SliderFloat(I18n::TrId("settings_strongbox_scale"), &m_s.StrongboxHudScale, 0.6f, 2.0f, "%.2f");
            ImGui::SliderFloat(I18n::TrId("settings_strongbox_alpha"), &m_s.StrongboxHudAlpha, 0.10f, 1.0f, "%.2f");
        }

        if (ImGui::CollapsingHeader(I18n::TrId("sec_runeshape"), ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox(I18n::TrId("settings_show_runeshape_hud"),  &m_s.ShowRuneshapeHud);
            ImGui::Checkbox(I18n::TrId("settings_runeshape_minimized"), &m_s.RuneshapeHudMinimized);
            DrawRuneshapeHotkeySetting();
            ImGui::Checkbox(I18n::TrId("settings_show_runeshape_map"),  &m_s.ShowRuneshapeMapTags);
            ImGui::Checkbox(I18n::TrId("settings_show_runeshape_minimap"), &m_s.ShowRuneshapeMinimap);
            ImGui::Checkbox(I18n::TrId("settings_runeshape_hide_done"), &m_s.RuneshapeHideCompleted);
            const char* currItems[] = { "Auto (Div/Ex)", "Divine (d)", "Exalted (e)", "Chaos (c)" };
            ImGui::Combo(I18n::TrId("settings_runeshape_currency"), &m_s.RuneshapeCurrency, currItems, 4);
            ImGui::SliderFloat(I18n::TrId("settings_runeshape_min_exalt"), &m_s.RuneshapeMinExalt, 0.0f, 100.0f, "%.0f Ex");
            ImGui::SliderFloat(I18n::TrId("settings_runeshape_scale"),     &m_s.RuneshapeHudScale, 0.6f, 2.0f, "%.2f");
            ImGui::SliderFloat(I18n::TrId("settings_runeshape_alpha"),     &m_s.RuneshapeHudAlpha, 0.10f, 1.0f, "%.2f");
            const auto ps = ctx()->Prices.GetStatus();
            const float divEx = (ps.exaltedInChaos > 0.f) ? (ps.divineInChaos / ps.exaltedInChaos) : 0.f;
            ImGui::TextDisabled("Detected: %d | Prices: %s (%d items, 1d = %.1fc / %.0fe)",
                static_cast<int>(m_runeshapes.size()),
                ps.loaded ? "loaded" : "loading",
                ps.totalItems, ps.divineInChaos, divEx);
        }

        if (ImGui::CollapsingHeader(I18n::TrId("sec_exp_planner"))) {
            bool expChanged = false;
            expChanged |= ImGui::Checkbox(I18n::TrId("settings_exp_planner_enable"), &m_s.ShowExpeditionPlanner);
            ImGui::Checkbox(I18n::TrId("settings_exp_world_ring"), &m_s.ShowExpWorldRing);
            expChanged |= ImGui::Checkbox(I18n::TrId("settings_exp_auto_mods"), &m_s.ExpAutoScaleMods);
            expChanged |= ImGui::SliderInt(I18n::TrId("settings_exp_charges"), &m_s.ExpCharges, 1, 15);
            expChanged |= ImGui::SliderFloat(I18n::TrId("settings_exp_place_dist"), &m_s.ExpPlaceDist, 50.f, 260.f, "%.0f");
            expChanged |= ImGui::SliderFloat(I18n::TrId("settings_exp_blast_radius"), &m_s.ExpBlastRadius, 35.f, 180.f, "%.0f");
            expChanged |= ImGui::SliderFloat(I18n::TrId("settings_exp_min_div"), &m_s.ExpMinDivPriority, 0.0f, 10.0f, "%.1f Div");
            if (expChanged) m_lastExpPlanTime = {};
            ImGui::TextDisabled("Detonator: %s | Bombs: %d | Effective: %d ch, dist %.0f (%+d%%), rad %.0f (%+d%%)",
                m_expDetSource.c_str(),
                static_cast<int>(m_expPlan.Bombs.size()),
                m_expEffCharges, m_expEffPlaceDist, m_expModPlacePct, m_expEffBlastRadius, m_expModRadiusPct);
        }

        if (ImGui::CollapsingHeader(I18n::TrId("sec_colors"))) {
            ImGui::ColorEdit4(I18n::TrId("color_next_zone"),    &m_s.NextZoneColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_required_obj"), &m_s.RequiredObjColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_optional_side"),&m_s.OptionalSideColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_completed"),    &m_s.CompletedColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_league_chest"), &m_s.MechanicColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_ritual"),       &m_s.RitualColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_abyss"),        &m_s.AbyssColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_breach"),       &m_s.BreachColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_expedition"),   &m_s.ExpeditionColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_vaal_temple"),  &m_s.VaalTempleColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_stone_circle"), &m_s.StoneCircleColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_rare_monster"),   &m_s.RareMonsterColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_unique_monster"), &m_s.UniqueMonsterColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_magic_monster"),  &m_s.MagicMonsterColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_waypoint"),     &m_s.WaypointColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_checkpoint"),   &m_s.CheckpointColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_transition"),   &m_s.TransitionColor.x);
            ImGui::ColorEdit4(I18n::TrId("color_walkable"),     &m_s.WalkableColor.x);
        }

        if (ImGui::CollapsingHeader(I18n::TrId("sec_campaign"))) {
            ImGui::Checkbox(I18n::TrId("settings_show_leveling"),   &m_s.ShowLevelingHud);
            ImGui::Checkbox(I18n::TrId("settings_lock_leveling"),   &m_s.LockLevelingHud);
            ImGui::Checkbox(I18n::TrId("settings_show_optional"),   &m_s.ShowOptionalSteps);
            ImGui::Checkbox(I18n::TrId("settings_hide_completed"),  &m_s.HideCompletedSteps);
            ImGui::SliderFloat(I18n::TrId("settings_hud_alpha"),    &m_s.LevelingHudAlpha, 0.05f, 1.0f, "%.2f");
            {
                const auto guides = LevelingGuide::ListGuides(DirectoryPath());
                if (!guides.empty()) {
                    const std::string curLabel = LevelingGuide::DisplayNameForFile(m_s.GuideFile);
                    if (ImGui::BeginCombo(I18n::TrId("settings_guide_file"), curLabel.c_str())) {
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
                if (ImGui::BeginCombo(I18n::TrId("settings_jump_zone"), preview.c_str())) {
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
                    ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "%s", hdr.c_str());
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
        }

        if (ImGui::CollapsingHeader(I18n::TrId("sec_timer_alerts"))) {
            ImGui::Checkbox(I18n::TrId("settings_show_timer"),        &m_s.ShowSpeedrunTimer);
            ImGui::Checkbox(I18n::TrId("settings_pause_timer_focus"), &m_s.PauseTimerOutOfFocus);
            ImGui::Checkbox(I18n::TrId("settings_show_exp_penalty"),  &m_s.ShowExpPenalty);
            ImGui::Checkbox(I18n::TrId("settings_show_league_hud"),   &m_s.ShowLeagueHud);
            ImGui::SliderFloat(I18n::TrId("settings_league_hud_scale"), &m_s.LeagueHudScale, 1.0f, 3.0f, "%.1fx");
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

        if (ImGui::CollapsingHeader(I18n::TrId("sec_vendor"))) {
            ImGui::Checkbox(I18n::TrId("settings_vendor_regex_enable"), &m_s.VendorRegexEnabled);
            char regexBuf[512]{};
            const size_t copyLen = (std::min)(m_s.VendorRegex.size(), sizeof(regexBuf) - 1);
            std::memcpy(regexBuf, m_s.VendorRegex.data(), copyLen);
            if (ImGui::InputText(I18n::TrId("settings_vendor_regex_pattern"), regexBuf, sizeof(regexBuf))) {
                m_s.VendorRegex = regexBuf;
            }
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
            RequestSleepingDump();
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
        const std::string guideDiag = "Char: " + (m_charName.empty() ? "-" : m_charName) +
            " (Lv " + std::to_string(m_playerLevel) + ") | Guide: " + std::to_string(m_guide.Zones().size()) +
            " zones | Cursor: #" + std::to_string(m_guide.ProgressIndex()) +
            " | Area: \"" + m_areaName + "\" (Lv " + std::to_string(m_areaLevel) + ") | Match: " + matchedName;
        ImGui::TextUnformatted(guideDiag.c_str());
        if (!m_statusMsg.empty()) {
            ImGui::TextUnformatted(m_statusMsg.c_str());
        }
    }

    void DrawUI() override {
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

        const bool gridChanged = RefreshTerrainCaches();
        const bool roomsChanged = RefreshAreaRooms();
        if (gridChanged || roomsChanged || m_forceRescan) {
            m_forceRescan = false;
            ScanAreaTargets();
        }

        // Keep Leveling HUD, Status Mini-HUD, League HUD, and Runeshape HUD updated even when large map is closed.
        RefreshAreaNameIfNeeded(gridChanged);
        RefreshRuneshapes(gridChanged);
        DrawLevelingHud();
        DrawStatusMiniHud();
        DrawLeagueRewardHud();
        DrawRuneshapeHud();
        CheckVendorWindowAndApplyRegex();

        RequestWispScan((m_s.ShowWisps || m_s.ShowStrongboxes) && !m_isTownOrHideout);

        // Hide pathing lines in town/hideout.
        if (m_isTownOrHideout) return;

        // Exclude The Fortress (ChayulaLeague_Tower) from map dots/lines.
        if (ZonePath::WildcardMatch(m_areaId, "*ChayulaLeague*") ||
            ZonePath::WildcardMatch(m_areaId, "*Fortress*")) return;

        if (m_s.ShowWisps || m_s.ShowStrongboxes) {
            LoadWispIconsOnce();
            if (m_s.ShowStrongboxes) UpdateStrongboxes();
            UpdateWisps();
            DrawStrongboxesOnMinimap();
            DrawWispsOnMinimap();
            DrawStrongboxHud();
        }

        DrawRuneshapesOnMinimap();

        if (m_s.ShowExpeditionPlanner) {
            UpdateExpeditionPlanIfNeeded();
            if (m_s.ShowExpWorldRing && !m_expPlan.Bombs.empty()) {
                if (ImDrawList* bgDl = ImGui::GetBackgroundDrawList()) {
                    DrawExpeditionWorldRings(bgDl);
                }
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
                    } else if ((m_s.ShowRitualDot || m_s.ShowRitualLine) &&
                               (p.find(L"Ritual") != std::wstring::npos || p.find(L"ritual") != std::wstring::npos)) {
                        addDedup(m_rituals, std::move(e));
                    } else if (!inAbyssDepths && (m_s.ShowAbyssDot || m_s.ShowAbyssLine) &&
                               (p.find(L"Abyss") != std::wstring::npos || p.find(L"abyss") != std::wstring::npos)) {
                        rawAbyss.push_back(std::move(e));
                    } else if ((m_s.ShowBreachDot || m_s.ShowBreachLine) &&
                               (p.find(L"Breach") != std::wstring::npos || p.find(L"breach") != std::wstring::npos ||
                                p.find(L"DeliriumMirrored") != std::wstring::npos ||
                                p.find(L"DeliriumShard") != std::wstring::npos ||
                                ((p.find(L"Delirium") != std::wstring::npos || p.find(L"Affliction") != std::wstring::npos) &&
                                 p.find(L"Initiator") != std::wstring::npos))) {
                        addDedup(m_breaches, std::move(e));
                    } else if ((m_s.ShowExpeditionDot || m_s.ShowExpeditionLine) &&
                               (et == PluginSDK::EntityType::ExpeditionMarker ||
                                (et == PluginSDK::EntityType::NPC && isExpeditionNpcPath(p)) ||
                                p.find(L"Expedition") != std::wstring::npos)) {
                        rawExpedition.push_back(std::move(e));
                    }
                }
            };
            scanType(PluginSDK::EntityType::OtherImportant);
            const bool wantLeagues = m_s.ShowRitualDot || m_s.ShowRitualLine ||
                                     (!inAbyssDepths && (m_s.ShowAbyssDot || m_s.ShowAbyssLine)) ||
                                     m_s.ShowBreachDot || m_s.ShowBreachLine ||
                                     m_s.ShowExpeditionDot || m_s.ShowExpeditionLine;
            if (wantLeagues) {
                scanType(PluginSDK::EntityType::Shrine);
                scanType(PluginSDK::EntityType::Renderable);
            }
            if (m_s.ShowExpeditionDot || m_s.ShowExpeditionLine) {
                scanType(PluginSDK::EntityType::NPC);
                scanType(PluginSDK::EntityType::ExpeditionMarker);
            }
            // Persist discovered colored Delirium shards for the whole map so they don't vanish
            // when you walk out of PoE 2's ~150-cell entity network bubble.
            if (m_s.ShowBreachDot || m_s.ShowBreachLine) {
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
            UpdatePathsIfNeeded(static_cast<int>(player.GridPositionX),
                                static_cast<int>(player.GridPositionY));
            DrawTargetPaths(dl, t, playerZ, k);
        }
        if (m_s.DrawTransitions) {
            DrawTransitions(dl, playerZ);
        }
        DrawWaypoints(dl, playerZ);
        DrawEndgameLeagueMarkers(dl, t, static_cast<int>(player.GridPositionX),
                                 static_cast<int>(player.GridPositionY), playerZ, k);
        DrawMonsterRadar(dl, playerZ);
        DrawStrongboxesOnMap(dl, playerZ);
        DrawWisps(dl, playerZ);
        DrawRuneshapesOnMap(dl, playerZ);
        DrawExpeditionPlanOnMap(dl, playerZ);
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

            // Pass B: global room rules only when no area-specific rules exist for this zone
            // (so curated zones never get extra global *entrance* junk).
            if (specificRoomRules.empty()) {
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
            if (specificRoomRules.empty() && m_s.UseAutoHeuristic) {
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

        auto staticLeagueNeedsLine = [&](StaticLeagueKind kind) {
            switch (kind) {
                case StaticLeagueKind::LeagueChest: return m_s.DrawMechanicLine;
                case StaticLeagueKind::StoneCircle: return m_s.ShowStoneCircleLine;
                case StaticLeagueKind::Expedition:  return m_s.ShowExpeditionLine;
                case StaticLeagueKind::VaalTemple:  return m_s.ShowVaalTempleLine;
                default: return false;
            }
        };
        for (auto& target : m_targets) {
            if (target.IsWaypoint ||
                (target.LeagueKind != StaticLeagueKind::None && !staticLeagueNeedsLine(target.LeagueKind))) {
                target.Path.clear();
                continue;
            }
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

    void DrawEndgameLeagueMarkers(ImDrawList* dl, const PluginSDK::MapTransform& t,
                                  int playerX, int playerY, float playerZ, float k) {
        const ImU32 bgCol = IM_COL32(0, 0, 0, 220);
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
                    const auto path = ZonePath::FindPath(
                        m_walkable.Data(), m_walkable.Width(), m_walkable.Height(), m_walkable.SizeBytes(),
                        playerX, playerY, static_cast<int>(e.GridPositionX), static_cast<int>(e.GridPositionY), 60000);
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
        if (!m_s.LockLevelingHud) ctx()->Overlay.SetWantsOverlayInput(true);

        ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                 ImGuiWindowFlags_NoSavedSettings;
        if (!interactive) flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove;
        ImGui::SetNextWindowPos(ImVec2(m_s.StrongboxHudPosX, m_s.StrongboxHudPosY), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(m_s.StrongboxHudAlpha);
        if (ImGui::Begin("##AntiGatekeepStrongboxHud", nullptr, flags)) {
            if (interactive) {
                const ImVec2 pos = ImGui::GetWindowPos();
                m_s.StrongboxHudPosX = pos.x;
                m_s.StrongboxHudPosY = pos.y;
            }
            ImGui::SetWindowFontScale(m_s.StrongboxHudScale);
            ImGui::TextColored(ImVec4(1.00f, 0.84f, 0.45f, 1.f), "Strongboxes (%d)", static_cast<int>(rows.size()));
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
            std::snprintf(buf, sizeof(buf), "%.2fd", div);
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
            m_runeshapeRewards.clear();
            m_expandedRuneshapes.clear();
        }
        const bool wanted = m_s.ShowRuneshapeHud || m_s.ShowRuneshapeMapTags || m_s.ShowRuneshapeMinimap;
        if (!wanted || m_isTownOrHideout) {
            m_runeshapes.clear();
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (!areaChanged && now - m_lastRuneshapeScan < std::chrono::milliseconds(250)) return;
        m_lastRuneshapeScan = now;

        m_runeshapes.clear();
        auto devs = ctx()->Runeshape.Runeshapes();
        if (devs.empty()) return;
        m_runeshapes.reserve(devs.size());
        for (auto& d : devs) {
            RuneshapeEntry entry;
            entry.Device = std::move(d);
            // A finished device may no longer list its rewards: keep what it offered, and so its number.
            auto& known = m_runeshapeRewards[entry.Device.entityId];
            auto rewards = ctx()->Runeshape.Rewards(entry.Device.entityId);
            if (!rewards.empty()) known = std::move(rewards);
            entry.Rewards = known;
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
        LocateRuneshapes();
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
        return m_s.RuneshapeMinExalt > 0.f && rates.exaltedInChaos > 0.f
            ? m_s.RuneshapeMinExalt * rates.exaltedInChaos : 0.f;
    }

    // Gold from 1 divine, green from 20 exalted, blue below, gray without a price.
    static ImVec4 RuneshapeColor(const RuneshapeEntry& rs, const PluginSDK::PriceRates& rates) {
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

    // Each device: its number, its rune, the picture, name and price of its best reward. The row
    // under the mouse is found by position, so the rows never take a click from the game. Only the
    // heading does, while the mouse is on it: a click there minimizes or restores the list.
    void DrawRuneshapeHud() {
        m_hoveredRuneshape = 0;
        if (!m_s.ShowRuneshapeHud) return;
        const bool interactive = !m_s.LockLevelingHud || ctx()->Game.IsMenuVisible();
        if (m_runeshapes.empty() && !interactive) return;
        ToggleRuneshapesOnHotkey();
        const ImVec2 mouse = ImGui::GetIO().MousePos;   // against the heading as last drawn
        const bool onHeading = mouse.x >= m_runeHeadingMin.x && mouse.x < m_runeHeadingMax.x &&
                               mouse.y >= m_runeHeadingMin.y && mouse.y < m_runeHeadingMax.y;
        if (!m_s.LockLevelingHud || onHeading) ctx()->Overlay.SetWantsOverlayInput(true);

        const PluginSDK::PriceRates rates = ctx()->Prices.GetRates();
        const float minChaos = RuneshapeMinChaos(rates);
        int activeCount = 0;
        float topChaos = 0.f;
        std::vector<const RuneshapeEntry*> rows;
        for (const auto& rs : m_runeshapes) {
            if (!rs.Device.completed) {
                ++activeCount;
                topChaos = (std::max)(topChaos, rs.BestChaos);
            }
            if (m_s.RuneshapeHideCompleted && rs.Device.completed) continue;
            if (rs.BestChaos < minChaos && !rs.Device.isUnique) continue;
            rows.push_back(&rs);
        }

        ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                 ImGuiWindowFlags_NoSavedSettings;
        if (!interactive) flags |= ImGuiWindowFlags_NoMove | (onHeading ? 0 : ImGuiWindowFlags_NoInputs);
        ImGui::SetNextWindowPos(ImVec2(m_s.RuneshapeHudPosX, m_s.RuneshapeHudPosY), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(m_s.RuneshapeHudAlpha);

        const bool hasDivHit = (rates.divineInChaos > 0.f && topChaos >= rates.divineInChaos);
        ImGui::PushStyleColor(ImGuiCol_Border,
                              hasDivHit ? ImVec4(1.00f, 0.82f, 0.18f, 0.95f)
                                        : ImVec4(0.35f, 0.78f, 1.00f, 0.80f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, hasDivHit ? 2.0f : 1.2f);
        if (ImGui::Begin("##AntiGatekeepRuneshapeHud", nullptr, flags)) {
            if (interactive) {
                const ImVec2 pos = ImGui::GetWindowPos();
                m_s.RuneshapeHudPosX = pos.x;
                m_s.RuneshapeHudPosY = pos.y;
            }
            ImGui::SetWindowFontScale(m_s.RuneshapeHudScale);
            DrawRuneshapeMinimizeButton(onHeading);
            if (m_runeshapes.empty()) {
                ImGui::TextDisabled("Expedition runes (0 in area)");
            } else {
                ImGui::TextColored(ImVec4(0.45f, 0.90f, 1.00f, 1.00f), "Expedition runes (%d/%d)",
                                   activeCount, static_cast<int>(m_runeshapes.size()));
                if (topChaos > 0.f) {
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(1.00f, 0.84f, 0.20f, 1.00f), "Best: %s",
                                       FormatRuneshapePrice(topChaos, rates).c_str());
                }
            }
            const ImVec2 corner = ImGui::GetWindowPos();
            m_runeHeadingMin = corner;
            m_runeHeadingMax = ImVec2(corner.x + ImGui::GetWindowWidth(), ImGui::GetItemRectMax().y + 3.f);
            if (onHeading && ImGui::IsWindowHovered() && ImGui::IsMouseReleased(0) &&
                ImGui::GetIO().MouseDragMaxDistanceSqr[0] < 16.f) {
                ToggleRuneshapesMinimized();
            }
            if (!m_runeshapes.empty() && !m_s.RuneshapeHudMinimized) {
                ImGui::Separator();
                float nameWidth = 0.f, priceWidth = 0.f;
                for (const RuneshapeEntry* rs : rows) {
                    nameWidth = (std::max)(nameWidth, ImGui::CalcTextSize(RuneshapeRowName(*rs).c_str()).x);
                    priceWidth = (std::max)(priceWidth,
                        ImGui::CalcTextSize(FormatRuneshapePrice(rs->BestChaos, rates).c_str()).x);
                }
                for (const RuneshapeEntry* rs : rows) {
                    DrawRuneshapeRow(*rs, rates, nameWidth, priceWidth, interactive);
                }
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }

    void ToggleRuneshapesMinimized() {
        m_s.RuneshapeHudMinimized = !m_s.RuneshapeHudMinimized;
        m_s.Save(DirectoryPath());
    }

    // The settings tab is waiting for a new key; closing the tab ends that.
    bool CapturingRuneshapeKey() const {
        return m_runeKeyCapture &&
               std::chrono::steady_clock::now() - m_runeKeyCaptureDrawn < std::chrono::milliseconds(500);
    }

    // One toggle per press, and only while the game is in front.
    void ToggleRuneshapesOnHotkey() {
        if (m_s.RuneshapeMinimizeKey == 0 || CapturingRuneshapeKey()) return;
        const bool down = (GetAsyncKeyState(m_s.RuneshapeMinimizeKey) & 0x8000) != 0;
        if (down && !m_runeKeyWasDown && ctx()->Game.IsForeground()) ToggleRuneshapesMinimized();
        m_runeKeyWasDown = down;
    }

    static std::string KeyName(int vk) {
        if (vk == 0) return "-";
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

    // A button naming the key; click it, then press the new one. Esc keeps the old key. Mouse
    // buttons and the bare Shift, Ctrl, Alt and Windows keys are not taken.
    void DrawRuneshapeHotkeySetting() {
        const auto now = std::chrono::steady_clock::now();
        if (!CapturingRuneshapeKey()) m_runeKeyCapture = false;
        const std::string label = (m_runeKeyCapture ? std::string(I18n::Tr("settings_press_key"))
                                                    : KeyName(m_s.RuneshapeMinimizeKey)) + "###runeshape_key";
        if (ImGui::Button(label.c_str())) m_runeKeyCapture = true;
        if (m_runeKeyCapture) {
            m_runeKeyCaptureDrawn = now;
            for (int vk = VK_BACK; vk < 0xFF; ++vk) {
                if ((vk >= VK_SHIFT && vk <= VK_MENU) || (vk >= VK_LSHIFT && vk <= VK_RMENU) ||
                    vk == VK_LWIN || vk == VK_RWIN) continue;
                if ((GetAsyncKeyState(vk) & 0x8000) == 0) continue;
                if (vk != VK_ESCAPE) {
                    m_s.RuneshapeMinimizeKey = vk;
                    m_runeKeyWasDown = true;   // this press is not a toggle yet
                    m_s.Save(DirectoryPath());
                }
                m_runeKeyCapture = false;
                break;
            }
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(m_s.RuneshapeMinimizeKey == 0 || m_runeKeyCapture);
        if (ImGui::Button(I18n::TrId("settings_clear_key"))) {
            m_s.RuneshapeMinimizeKey = 0;
            m_s.Save(DirectoryPath());
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextUnformatted(I18n::Tr("settings_runeshape_minimize_key"));
    }

    // A small box before the heading: minus while the list is open, plus while it is minimized.
    void DrawRuneshapeMinimizeButton(bool lit) const {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float h = ImGui::GetFontSize();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const ImVec2 c(at.x + h * 0.5f, at.y + h * 0.5f);
        const float arm = h * 0.25f;
        const ImU32 col = lit ? IM_COL32(255, 255, 255, 255) : IM_COL32(170, 200, 220, 255);
        dl->AddRectFilled(at, ImVec2(at.x + h, at.y + h), lit ? IM_COL32(90, 130, 160, 200) : IM_COL32(60, 75, 90, 160), 3.f);
        dl->AddLine(ImVec2(c.x - arm, c.y), ImVec2(c.x + arm, c.y), col, 2.f);
        if (m_s.RuneshapeHudMinimized) dl->AddLine(ImVec2(c.x, c.y - arm), ImVec2(c.x, c.y + arm), col, 2.f);
        ImGui::Dummy(ImVec2(h, h));
        ImGui::SameLine();
    }

    static std::string RuneshapeRowName(const RuneshapeEntry& rs) {
        std::string name = rs.Rewards.empty() ? "No reward known" : RewardText(rs.Rewards.front());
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

    void DrawRuneshapeRow(const RuneshapeEntry& rs, const PluginSDK::PriceRates& rates, float nameWidth,
                          float priceWidth, bool interactive) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float font = ImGui::GetFontSize();
        const float h = std::floor(font * 1.35f);
        const float alpha = rs.Device.completed ? 0.40f : 1.f;
        const float textY = (h - font) * 0.5f;
        const std::string runes = rs.Rewards.empty() ? std::string() : rs.Rewards.front().propagatingRunes;
        const bool rare = !rs.Rewards.empty() && rs.Rewards.front().propagatingHasRare;

        const ImVec2 at = ImGui::GetCursorScreenPos();
        float width = 3.f * (h + 5.f) + nameWidth + 12.f + priceWidth;
        if (!runes.empty()) width += 10.f + ImGui::CalcTextSize(runes.c_str()).x;
        ImGui::Dummy(ImVec2(width, h));

        const float left = ImGui::GetWindowPos().x, right = left + ImGui::GetWindowWidth();
        const float gap = ImGui::GetStyle().ItemSpacing.y * 0.5f;
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const bool hovered = mouse.x >= left && mouse.x < right && mouse.y >= at.y - gap && mouse.y < at.y + h + gap;
        if (hovered) {
            m_hoveredRuneshape = rs.Device.entityId;
            m_hoveredRowMin = ImVec2(left, at.y);
            m_hoveredRowMax = ImVec2(right, at.y + h);
            dl->AddRectFilled(ImVec2(left + 2.f, at.y - gap), ImVec2(right - 2.f, at.y + h + gap),
                              IM_COL32(255, 255, 255, 38), 3.f);
        }

        ImVec4 color = RuneshapeColor(rs, rates);
        color.w = alpha;
        const ImU32 colorU32 = ImGui::ColorConvertFloat4ToU32(color);
        float x = at.x;
        DrawRuneshapeBadge(dl, ImVec2(x + h * 0.5f, at.y + h * 0.5f), h * 0.44f, rs.Number, color);
        x += h + 5.f;
        RowIcon(dl, x, at.y, h, RuneIcon(rs.Device), alpha);
        RowIcon(dl, x, at.y, h, rs.Rewards.empty() ? nullptr : RewardIcon(rs.Rewards.front()), alpha);
        dl->AddText(ImVec2(x, at.y + textY), ImGui::ColorConvertFloat4ToU32(ImVec4(0.92f, 0.92f, 0.96f, alpha)),
                    RuneshapeRowName(rs).c_str());
        x += nameWidth + 12.f;
        const std::string price = FormatRuneshapePrice(rs.BestChaos, rates);
        dl->AddText(ImVec2(x + priceWidth - ImGui::CalcTextSize(price.c_str()).x, at.y + textY), colorU32, price.c_str());
        x += priceWidth + 10.f;
        if (!runes.empty()) {
            dl->AddText(ImVec2(x, at.y + textY),
                        ImGui::ColorConvertFloat4ToU32(rare ? ImVec4(0.82f, 0.45f, 1.00f, alpha)
                                                            : ImVec4(1.00f, 0.92f, 0.35f, alpha)), runes.c_str());
        }

        // With the menu open a click, not a drag of the window, opens the device's other rewards.
        const bool expanded = m_expandedRuneshapes.count(rs.Device.entityId) > 0;
        if (interactive && hovered && ImGui::IsWindowHovered() && ImGui::IsMouseReleased(0) &&
            ImGui::GetIO().MouseDragMaxDistanceSqr[0] < 16.f) {
            if (expanded) m_expandedRuneshapes.erase(rs.Device.entityId);
            else m_expandedRuneshapes.insert(rs.Device.entityId);
        }
        if (!expanded) return;
        for (size_t i = 1; i < rs.Rewards.size() && i < 8; ++i) {
            const auto& reward = rs.Rewards[i];
            const ImVec2 sub = ImGui::GetCursorScreenPos();
            const std::string text = RewardText(reward);
            const float textW = ImGui::CalcTextSize(text.c_str()).x;
            const std::string other = FormatRuneshapePrice(reward.totalChaos, rates);
            const float otherW = ImGui::CalcTextSize(other.c_str()).x;
            const float nameX = sub.x + 3.f * (h + 5.f);
            const float priceX = nameX + (std::max)(textW, nameWidth) + 12.f + (std::max)(0.f, priceWidth - otherW);
            ImGui::Dummy(ImVec2(priceX + otherW - sub.x, font));
            float iconX = sub.x + 2.f * (h + 5.f);
            RowIcon(dl, iconX, sub.y, font, RewardIcon(reward), alpha);
            dl->AddText(ImVec2(nameX, sub.y), ImGui::ColorConvertFloat4ToU32(ImVec4(0.75f, 0.77f, 0.83f, alpha)), text.c_str());
            dl->AddText(ImVec2(priceX, sub.y), ImGui::ColorConvertFloat4ToU32(ImVec4(0.95f, 0.85f, 0.35f, alpha)), other.c_str());
        }
    }

    // The game's picture of the device's own rune, which ships with the program.
    ID3D11ShaderResourceView* RuneIcon(const PluginSDK::Runeshape& device) {
        // Rows of the game's Expedition2Runes table.
        static constexpr const char* kRunes[] = {
            "Fire", "Cold", "Lightning", "Tempest", "Momentum", "Bloodletting", "Stone", "Adaptive", "Arcane",
            "Toxic", "Electrocuting", "Protective", "Cyclonic", "Vision", "Tidal", "Rebirth", "Prismatic", "Gasp",
            "Moon", "Celestial", "Opulent", "Rage", "Wisdom", "Sky", "Earth", "Life", "Bond", "Ward", "Soul",
            "Death", "Oath", "Time", "Power", "Bait",
        };
        if (device.anchorRuneIdx < 0 || device.anchorRuneIdx >= static_cast<int>(std::size(kRunes))) return nullptr;
        return Icon(std::string("Resources/runeshape/runes/") + kRunes[device.anchorRuneIdx] + ".png");
    }

    // The devices to mark on a map with their places, dearest last, so that the dearer cover the
    // cheaper; the one under the mouse in the list comes after them all.
    std::vector<std::pair<const RuneshapeEntry*, RuneshapePos>> RuneshapeMarkers(const PluginSDK::PriceRates& rates) const {
        std::vector<std::pair<const RuneshapeEntry*, RuneshapePos>> out;
        const float minChaos = RuneshapeMinChaos(rates);
        for (const auto& rs : m_runeshapes) {
            const bool hovered = rs.Device.entityId == m_hoveredRuneshape;
            if (!hovered && (rs.Device.completed || (rs.BestChaos < minChaos && !rs.Device.isUnique))) continue;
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

            if (!hovered && rs->BestChaos <= 0.f) continue;
            std::string text = FormatRuneshapePrice(rs->BestChaos, rates);
            if (hovered) text = RuneshapeRowName(*rs) + "  " + text;
            ID3D11ShaderResourceView* icon = rs->Rewards.empty() ? nullptr : RewardIcon(rs->Rewards.front());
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
            if (rs->BestChaos <= 0.f) continue;
            const std::string price = FormatRuneshapePrice(rs->BestChaos, rates);
            const float size = ImGui::GetFontSize() * 0.8f * scale;
            const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.f, price.c_str());
            const ImVec2 tp(sx - ts.x * 0.5f, sy + r + 2.f);
            dl->AddRectFilled(ImVec2(tp.x - 2.f, tp.y), ImVec2(tp.x + ts.x + 2.f, tp.y + ts.y),
                              IM_COL32(10, 10, 18, 200), 2.f);
            dl->AddText(ImGui::GetFont(), size, tp, col, price.c_str());
        }
    }

    // Every rune device the host knows, with its place and what each reward's price and picture are.
    void DumpRuneshapes(std::ostream& out) {
        const auto devices = ctx()->Runeshape.Runeshapes();
        out << "\n=== RUNE DEVICES (" << devices.size() << ") ===\n";
        for (const auto& d : devices) {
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

    void UpdateExpeditionPlanIfNeeded() {
        const auto now = std::chrono::steady_clock::now();
        if (m_lastExpPlanTime.time_since_epoch().count() != 0 &&
            (now - m_lastExpPlanTime) < std::chrono::milliseconds(500)) {
            return;
        }
        m_lastExpPlanTime = now;
        m_expPlan = ExpPlan::Result{};
        m_expDetSource = "none";

        // Locate Detonator (prio 3) -> Expedition NPC (prio 2) -> ExpeditionMarker (prio 1).
        int detPrio = 0;
        PluginSDK::Entity detEnt;
        std::vector<ExpPlan::Node> nodes;
        std::unordered_set<uint64_t> seenIds;

        // Index active Runeshapes by entityId so they get full reward + rune-weight scoring.
        const PluginSDK::PriceRates rates = ctx()->Prices.GetRates();
        std::unordered_map<uint64_t, const RuneshapeEntry*> rsById;
        for (const auto& rs : m_runeshapes) {
            if (!rs.Device.completed) rsById[rs.Device.entityId] = &rs;
        }

        auto addEntity = [&](const PluginSDK::Entity& e) {
            if (!e.IsValid) return;
            const uint64_t eid = static_cast<uint64_t>(e.Id);
            const auto& p = e.Path;

            if (p.find(L"Detonator") != std::wstring::npos ||
                p.find(L"detonator") != std::wstring::npos ||
                (p.find(L"Expedition") != std::wstring::npos && p.find(L"Explosive") != std::wstring::npos)) {
                if (detPrio < 3) {
                    detEnt = e;
                    detPrio = 3;
                    m_expDetSource = "detonator";
                }
                return;
            }
            if (e.EntityType == PluginSDK::EntityType::NPC &&
                (p.find(L"Expedition") != std::wstring::npos ||
                 p.find(L"Dannig") != std::wstring::npos ||
                 p.find(L"Tujen") != std::wstring::npos ||
                 p.find(L"Gwennen") != std::wstring::npos ||
                 p.find(L"Rog") != std::wstring::npos)) {
                if (detPrio < 2) {
                    detEnt = e;
                    detPrio = 2;
                    m_expDetSource = "npc";
                }
                return;
            }
            if (detPrio < 1 && p.find(L"ExpeditionMarker") != std::wstring::npos &&
                p.find(L"Chest") == std::wstring::npos && p.find(L"Crack") == std::wstring::npos) {
                detEnt = e;
                detPrio = 1;
                m_expDetSource = "marker";
            }

            if (seenIds.count(eid)) return;

            const auto rsIt = rsById.find(eid);
            if (rsIt != rsById.end()) {
                seenIds.insert(eid);
                const auto& rs = *rsIt->second;
                const float bestDiv = (rates.divineInChaos > 0.f) ? (rs.BestChaos / rates.divineInChaos) : 0.f;
                float runeW = static_cast<float>(rs.Device.comboWeight);
                if (runeW <= 0.f && !rs.Device.anchorName.empty()) {
                    const auto wIt = m_radarRuneWeights.find(rs.Device.anchorName);
                    if (wIt != m_radarRuneWeights.end()) runeW = wIt->second;
                }
                float score = 40.f + runeW + bestDiv * 250.f + static_cast<float>(rs.Device.holeCount) * 8.f;
                if (m_s.ExpMinDivPriority > 0.f && bestDiv >= m_s.ExpMinDivPriority) {
                    score += 500.f;
                }
                ExpPlan::Node n;
                n.GridX       = e.GridPositionX;
                n.GridY       = e.GridPositionY;
                n.TerrainZ    = e.TerrainHeight;
                n.Score       = score;
                n.IsRuneshape = true;
                n.EntityId    = eid;
                n.Label       = rs.Rewards.empty() ? rs.Device.anchorName : rs.Rewards.front().name;
                nodes.push_back(std::move(n));
                return;
            }

            if (e.EntityType == PluginSDK::EntityType::Chest &&
                !e.IsChestOpened &&
                (e.EntitySubtype == PluginSDK::EntitySubtype::ExpeditionChest ||
                 p.find(L"Expedition") != std::wstring::npos)) {
                seenIds.insert(eid);
                ExpPlan::Node n;
                n.GridX    = e.GridPositionX;
                n.GridY    = e.GridPositionY;
                n.TerrainZ = e.TerrainHeight;
                n.Score    = 25.f;
                n.IsChest  = true;
                n.EntityId = eid;
                n.Label    = "Chest";
                nodes.push_back(std::move(n));
                return;
            }

            if (e.EntityType == PluginSDK::EntityType::ExpeditionRemnant ||
                e.EntityType == PluginSDK::EntityType::ExpeditionMarker) {
                seenIds.insert(eid);
                ExpPlan::Node n;
                n.GridX    = e.GridPositionX;
                n.GridY    = e.GridPositionY;
                n.TerrainZ = e.TerrainHeight;
                n.Score    = (e.EntityType == PluginSDK::EntityType::ExpeditionRemnant) ? 18.f : 8.f;
                n.EntityId = eid;
                n.Label    = (e.EntityType == PluginSDK::EntityType::ExpeditionRemnant) ? "Remnant" : "Marker";
                nodes.push_back(std::move(n));
            }
        };

        auto scanForExp = [&](PluginSDK::EntityType et) {
            const PluginSDK::Snapshot s = ActiveSnapshot(et);
            for (const auto& e : s.Entities) addEntity(e);
        };
        scanForExp(PluginSDK::EntityType::OtherImportant);
        scanForExp(PluginSDK::EntityType::NPC);
        scanForExp(PluginSDK::EntityType::Renderable);
        scanForExp(PluginSDK::EntityType::Unidentified);
        scanForExp(PluginSDK::EntityType::ExpeditionRemnant);
        scanForExp(PluginSDK::EntityType::ExpeditionMarker);
        scanForExp(PluginSDK::EntityType::Chest);

        if (nodes.empty()) return;

        float detGX = detEnt.GridPositionX, detGY = detEnt.GridPositionY, detTZ = detEnt.TerrainHeight;
        float detWX = detEnt.WorldX, detWY = detEnt.WorldY, detWZ = detEnt.WorldZ;
        if (detPrio == 0) {
            // Fallback anchor: nearest Expedition node to player so chain still renders.
            const PluginSDK::Entity pl = ctx()->Entities.GetPlayer();
            size_t nearI = 0;
            float bestD2 = 1e30f;
            for (size_t i = 0; i < nodes.size(); ++i) {
                const float dx = nodes[i].GridX - (pl.IsValid ? pl.GridPositionX : 0.f);
                const float dy = nodes[i].GridY - (pl.IsValid ? pl.GridPositionY : 0.f);
                const float d2 = dx * dx + dy * dy;
                if (d2 < bestD2) { bestD2 = d2; nearI = i; }
            }
            detGX = nodes[nearI].GridX;
            detGY = nodes[nearI].GridY;
            detTZ = nodes[nearI].TerrainZ;
            const float scale = (pl.IsValid && pl.GridPositionX > 1.f && pl.WorldX > 1.f)
                ? (pl.WorldX / pl.GridPositionX) : (250.f / 23.f);
            detWX = detGX * scale;
            detWY = detGY * scale;
            detWZ = detTZ;
            m_expDetSource = "fallback";
        }

        // Auto-scale base sliders using live map modifiers from ctx()->Game.GetAreaMods().
        m_expModRadiusPct   = 0;
        m_expModPlacePct    = 0;
        int flatCharges     = 0;
        int pctCharges      = 0;
        bool singleHugeBomb = false;
        if (m_s.ExpAutoScaleMods) {
            auto toLower = [](std::string s) {
                for (char& c : s) {
                    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
                }
                return s;
            };
            const auto mods = ctx()->Game.GetAreaMods();
            for (const auto& m : mods) {
                const std::string id  = toLower(m.statId);
                const std::string txt = toLower(m.text);
                const bool isExpMod = (id.find("expedition") != std::string::npos ||
                                       id.find("explosive") != std::string::npos ||
                                       txt.find("explosive") != std::string::npos);
                if (!isExpMod) continue;

                if (id.find("one_explosive") != std::string::npos ||
                    id.find("single_explosive") != std::string::npos ||
                    txt.find("one huge explosive") != std::string::npos ||
                    txt.find("single huge explosive") != std::string::npos) {
                    singleHugeBomb = true;
                }
                if (id.find("radius") != std::string::npos ||
                    txt.find("explosive radius") != std::string::npos ||
                    txt.find("blast radius") != std::string::npos) {
                    m_expModRadiusPct += m.value;
                } else if (id.find("placement") != std::string::npos ||
                           (id.find("explosive") != std::string::npos && id.find("range") != std::string::npos) ||
                           txt.find("placement range") != std::string::npos ||
                           txt.find("placement distance") != std::string::npos) {
                    m_expModPlacePct += m.value;
                } else if (id.find("number_of_explosive") != std::string::npos ||
                           id.find("explosive_count") != std::string::npos ||
                           id.find("additional_explosive") != std::string::npos ||
                           txt.find("number of explosive") != std::string::npos ||
                           txt.find("additional explosive") != std::string::npos) {
                    if (id.find("+%") != std::string::npos || txt.find('%') != std::string::npos) {
                        pctCharges += m.value;
                    } else {
                        flatCharges += m.value;
                    }
                }
            }
        }

        m_expEffBlastRadius = (std::max)(25.f, m_s.ExpBlastRadius * (1.f + static_cast<float>(m_expModRadiusPct) / 100.f));
        m_expEffPlaceDist   = (std::max)(35.f, m_s.ExpPlaceDist   * (1.f + static_cast<float>(m_expModPlacePct)  / 100.f));
        if (singleHugeBomb) {
            m_expEffCharges = 1;
        } else {
            const float scaled = static_cast<float>(m_s.ExpCharges + flatCharges) * (1.f + static_cast<float>(pctCharges) / 100.f);
            m_expEffCharges = std::clamp(static_cast<int>(std::lround(scaled)), 1, 20);
        }

        ExpPlan::Config cfg;
        cfg.Charges     = m_expEffCharges;
        cfg.PlaceDist   = m_expEffPlaceDist;
        cfg.BlastRadius = m_expEffBlastRadius;
        m_expPlan = ExpPlan::SolveChain(detGX, detGY, detTZ, detWX, detWY, detWZ, nodes, cfg);
    }

    void DrawExpeditionPlanOnMap(ImDrawList* dl, float playerZ) const {
        if (!m_s.ShowExpeditionPlanner || !m_expPlan.HasDetonator || m_expPlan.Bombs.empty()) return;

        float prevSx = 0.f, prevSy = 0.f;
        bool hasPrev = ctx()->Render.GridToLargeMap(m_expPlan.DetGridX, m_expPlan.DetGridY,
                                                    m_expPlan.DetTerrainZ - playerZ, prevSx, prevSy);
        const ImU32 chainCol = IM_COL32(55, 225, 255, 220);
        const ImU32 bgCol    = IM_COL32(10, 14, 24, 230);

        for (size_t i = 0; i < m_expPlan.Bombs.size(); ++i) {
            const auto& b = m_expPlan.Bombs[i];
            float sx = 0.f, sy = 0.f;
            if (!ctx()->Render.GridToLargeMap(b.GridX, b.GridY, b.TerrainZ - playerZ, sx, sy)) {
                hasPrev = false;
                continue;
            }
            if (hasPrev) {
                dl->AddLine(ImVec2(prevSx, prevSy), ImVec2(sx, sy), chainCol, 2.2f);
            }
            // Compute screen-space blast radius at current map zoom using effective radius.
            float rx = 0.f, ry = 0.f;
            float screenRad = 18.f;
            if (ctx()->Render.GridToLargeMap(b.GridX + m_expEffBlastRadius, b.GridY, b.TerrainZ - playerZ, rx, ry)) {
                const float d = std::hypot(rx - sx, ry - sy);
                if (d > 4.f && d < 400.f) screenRad = d;
            }

            const ImU32 fillCol = b.HitsRuneshape ? IM_COL32(255, 210, 45, 42) : IM_COL32(55, 210, 255, 32);
            const ImU32 ringCol = b.HitsRuneshape ? IM_COL32(255, 215, 50, 220) : IM_COL32(55, 220, 255, 185);
            dl->AddCircleFilled(ImVec2(sx, sy), screenRad, fillCol, 32);
            dl->AddCircle(ImVec2(sx, sy), screenRad, ringCol, 32, b.HitsRuneshape ? 2.0f : 1.3f);

            const std::string num = std::to_string(i + 1);
            const ImVec2 ts = ImGui::CalcTextSize(num.c_str());
            dl->AddCircleFilled(ImVec2(sx, sy), 9.5f, bgCol, 16);
            dl->AddCircle(ImVec2(sx, sy), 9.5f, ringCol, 16, 1.5f);
            dl->AddText(ImVec2(sx - ts.x * 0.5f, sy - ts.y * 0.5f), ringCol, num.c_str());

            prevSx = sx;
            prevSy = sy;
            hasPrev = true;
        }
    }

    void DrawExpeditionWorldRings(ImDrawList* dl) const {
        if (!m_expPlan.HasDetonator || m_expPlan.Bombs.empty()) return;
        const ImU32 bgCol = IM_COL32(10, 14, 24, 210);
        for (size_t i = 0; i < m_expPlan.Bombs.size(); ++i) {
            const auto& b = m_expPlan.Bombs[i];
            const float wx = m_expPlan.DetWorldX + (b.GridX - m_expPlan.DetGridX) * m_expPlan.GridToWorld;
            const float wy = m_expPlan.DetWorldY + (b.GridY - m_expPlan.DetGridY) * m_expPlan.GridToWorld;
            const float wz = b.TerrainZ;
            float sx = 0.f, sy = 0.f;
            if (!ctx()->Render.WorldToScreen(wx, wy, wz, sx, sy)) continue;
            if (sx < -40.f || sy < -40.f || sx > 4000.f || sy > 2500.f) continue;

            const ImU32 col = b.HitsRuneshape ? IM_COL32(255, 215, 50, 235) : IM_COL32(55, 225, 255, 225);
            dl->AddCircle(ImVec2(sx, sy), 18.f, col, 24, 2.2f);
            const std::string lbl = "#" + std::to_string(i + 1);
            const ImVec2 ts = ImGui::CalcTextSize(lbl.c_str());
            dl->AddRectFilled(ImVec2(sx - ts.x * 0.5f - 4.f, sy - ts.y * 0.5f - 2.f),
                              ImVec2(sx + ts.x * 0.5f + 4.f, sy + ts.y * 0.5f + 2.f), bgCol, 3.f);
            dl->AddText(ImVec2(sx - ts.x * 0.5f, sy - ts.y * 0.5f), col, lbl.c_str());
        }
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
    std::unordered_map<uint64_t, std::vector<PluginSDK::RuneshapeReward>> m_runeshapeRewards;
    std::unordered_map<std::string, IconPath> m_rewardIconPaths;
    std::unordered_map<std::string, IconSlot> m_icons;
    int                                   m_iconFrame = -1;
    std::chrono::steady_clock::time_point m_lastRuneshapeScan{};
    uint64_t                              m_hoveredRuneshape = 0;
    bool                                  m_runeKeyWasDown = false;
    bool                                  m_runeKeyCapture = false;
    std::chrono::steady_clock::time_point m_runeKeyCaptureDrawn{};
    ImVec2                                m_runeHeadingMin{ 0.f, 0.f };
    ImVec2                                m_runeHeadingMax{ 0.f, 0.f };
    ImVec2                                m_hoveredRowMin{ 0.f, 0.f };
    ImVec2                                m_hoveredRowMax{ 0.f, 0.f };
    std::unordered_set<uint64_t>          m_expandedRuneshapes;
    std::unordered_map<std::string, float> m_radarRuneWeights;
    ExpPlan::Result                       m_expPlan;
    std::string                           m_expDetSource      = "none";
    int                                   m_expEffCharges     = 5;
    float                                 m_expEffPlaceDist   = 115.f;
    float                                 m_expEffBlastRadius = 85.f;
    int                                   m_expModRadiusPct   = 0;
    int                                   m_expModPlacePct    = 0;
    std::chrono::steady_clock::time_point m_lastExpPlanTime{};
    bool                                  m_isEndgame = false;
    std::vector<WalkPoint>                m_levels[kLevels];
    std::vector<ImVec2>                   m_dots;
    float                                 m_heightFactor    = 0.f;
    int                                   m_lastPathPlayerX = -99999;
    int                                   m_lastPathPlayerY = -99999;
    std::chrono::steady_clock::time_point m_lastPathTime{};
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
    "1.0.1",
    "satriop271",
    "Campaign speedrun guide, XP/vendor alerts, and endgame league radar for PoE 2.")
