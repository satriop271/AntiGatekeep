// File: Plugins/ZonePathRadar/src/ZonePathSettings.h
//
// Settings + target rule persistence for ZonePathRadar (SDK v6).
// Persists to <PluginDirectory>/config/settings.json and config/targets.json.

#pragma once

#include "ExpeditionChests.h"
#include "ExpeditionPlanner.h"
#include "ExpeditionProfile.h"

#include <array>
#include <initializer_list>
#include <iterator>
#include <map>
#include <utility>
#include <imgui.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

struct TargetRule {
    std::string Area;     // "*" or wildcard matched against Game.GetAreaId()
    std::string Kind;     // "room" (GetAreaRooms) or "tgt" (EnumerateTgtLocations)
    std::string Pattern;  // wildcard pattern, e.g. "*Exit*"
    std::string Label;    // display label on the map
    std::string Category; // optional: "next", "main", "optional"
};

struct ZonePathSettings {
    bool  DrawPathLines      = true;
    bool  DrawTargetLabels   = true;
    bool  UseAutoHeuristic   = true;
    bool  DrawTransitions    = true;
    bool  DrawWaypoints      = true;
    bool  DrawCheckpoints    = true;
    bool  DrawWalkable       = false;
    float LineThickness      = 2.5f;
    float LineAlpha          = 0.95f;
    float DotRadius          = 5.0f;
    bool  ShowMechanic       = true;
    bool  DrawMechanicLine   = false;

    bool  AutoHideCampaignInEndgame = true;
    bool  ShowRitualDot      = true;
    bool  ShowRitualLine     = false;
    bool  ShowAbyssDot       = true;
    bool  ShowAbyssLine      = false;
    bool  ShowBreachDot      = true;
    bool  ShowBreachLine     = false;
    bool  ShowExpeditionDot  = true;
    bool  ShowExpeditionLine = false;
    bool  ShowVaalTempleDot  = true;
    bool  ShowVaalTempleLine = false;
    bool  ShowStoneCircleDot  = true;
    bool  ShowStoneCircleLine = false;
    bool  ShowRareMonsters   = false;
    bool  ShowUniqueMonsters = false;
    bool  ShowMagicMonsters  = false;
    float MonsterDotRadius   = 4.5f;
    bool  ShowWisps          = true;
    bool  ShowWispNames      = true;
    bool  ShowWispsMinimap   = true;
    float WispIconSize       = 7.0f;
    bool  ShowStrongboxes      = true;
    bool  ShowStrongboxNames   = true;
    bool  ShowStrongboxHud     = true;
    float StrongboxHudScale    = 1.0f;
    float StrongboxHudAlpha    = 0.82f;
    float StrongboxHudPosX     = 20.f;
    float StrongboxHudPosY     = 420.f;
    bool  ShowTemplePlanner    = true;
    bool  ShowTempleMap        = true;
    bool  TempleUseMedallions  = true;
    bool  ShowTempleSteps      = true;    // the box with the steps
    bool  ShowTempleLoose      = true;    // tiles that can destabilize or be sacrificed
    int   TempleGoal           = 0;       // 0: the short snake that locks the temple, 1: the full one, 2: the one in TempleLink, 3: Atziri kills
    std::string TempleLink;               // a layout from the temple simulator
    int   TemplePoints         = -1;      // spent in the temple part of the atlas tree when it was last open; -1: not seen
    int   TemplePointsTotal    = 36;
    int   TempleCalm           = 0;       // of them, passives that take 1% off the rooms the temple loses
    bool  ShowAtlasBookmarks   = true;
    bool  AtlasDrag            = true;    // move the atlas when a clicked map is off the screen
    std::string AtlasWatch     = "Moor;Fallen Skies";   // parts of map names, ; between them
    std::string AtlasContents  = "Grand Mirror";        // the same for what a map holds
    float AtlasHudScale        = 1.0f;
    bool  AtlasHudMinimized    = false;
    float AtlasHudPosX         = 4.f;
    float AtlasHudPosY         = 520.f;
    float TempleHudScale       = 1.0f;
    float TempleHudPosX        = 1290.f;
    float TempleHudPosY        = 90.f;
    bool  ShowManaWindow       = true;    // time left of the Atmospheric Mana support
    float ManaWindowSeconds    = 4.0f;
    float ManaWindowScale      = 2.2f;
    float ManaWindowPosX       = 636.f;
    float ManaWindowPosY       = 527.f;
    bool  ShowMapBossLine    = true;

    bool  ShowRuneshapeHud       = true;
    bool  ShowRuneshapeMapTags   = true;
    bool  ShowRuneshapeMinimap   = true;
    bool  RuneshapeHudMinimized  = false;
    bool  RuneshapeListsFolded   = false;   // the reward lists, unless clicked open
    int   OverlayHoldKey         = 0;      // Windows key code; 0 = none
    bool  OverlayHoldShows       = false;  // held it shows the overlay, else it hides it
    int   RuneshapeMinimizeKey   = 0x77;   // Windows key code, F8; 0 = none
    bool  RuneshapeHideCompleted = false;
    // What the reward lists show.
    bool  RuneListRewardName = false;
    bool  RuneListPrice = true;
    bool  RuneListTotal = true;
    bool  RuneListAllRunes = true;
    bool  RuneListRuneNames = true;
    int   RuneshapeCurrency      = 0;      // 0=Auto (Div/Ex), 1=Div, 2=Ex, 3=Chaos
    float RuneshapeMinPrice      = 0.0f;   // rewards below it are left out, in RuneshapeMinUnit
    int   RuneshapeMinUnit       = 2;      // numbered like RuneshapeCurrency, never 0
    float RuneshapeHudScale      = 1.0f;
    float RuneshapeHudAlpha      = 0.82f;
    float RuneshapeHudPosX       = 1340.f;
    float RuneshapeHudPosY       = 60.f;

    bool  ShowExpeditionPlanner  = true;
    bool  ShowExpWorldRing       = true;
    bool  ShowExpMinimapNext     = true;
    bool  ShowExpRouteOnMap      = true;    // the whole route on the large map
    bool  ShowExpMapCircles      = true;    // its blast circles
    bool  ExpAutoScaleMods       = true;
    int   ExpCharges             = 5;
    int   ExpGrandCharges        = 15;
    // Grid cells, before the area's modifiers. Expeditions on maps are smaller in both than Grand ones;
    // these are what exCore2/ExpeditionIcons measured in the game.
    float ExpPlaceRange          = 108.f;    // Grand Expeditions
    float ExpBlastSize           = 34.f;
    float ExpMapPlaceRange       = 90.f;     // normal maps
    float ExpMapBlastSize        = 28.f;
    float ExpTargetRadius        = 350.f;    // normal maps only
    float ExpMinDivPriority      = 0.5f;
    bool  ExpPrioritizeExpensive = true;
    bool  ExpBiggestLast         = false;
    bool  ShowExpRuneWindow      = true;
    bool  ShowExpGoldFrame       = true;
    float ExpWeightRemnant       = 60.f;     // 0 ignores a target, 100 always goes for it
    std::array<ExpChests::Setting, ExpChests::kTypes.size()> ExpChestTypes = ExpChests::Defaults();
    bool  ShowExpChestsOnMap     = true;     // the large map
    bool  ShowExpChestsMinimap   = true;
    bool  ShowExpChestTotals     = true;     // in the Expedition window
    float ExpWeightLogbook       = 40.f;
    float ExpWeightStrongbox     = 60.f;
    float ExpWeightElite         = 15.f;
    float ExpWeightMonster       = 5.f;
    float ExpWeightRelic         = 20.f;     // below 0 is avoided
    float ExpWeightOther         = 30.f;
    std::array<float, ExpPlan::kRuneCount> ExpRuneWeights     = DefaultRuneWeights();
    std::array<float, ExpPlan::kRuneCount> ExpTransferWeights = DefaultTransferWeights();  // -1 = as the rune weight

    std::map<std::string, float> ExpRelicMods;   // by the game's modifier id; -100 = never blast such a relic
    bool        ExpWeightsKnown  = false;        // false until weights were saved or taken over once
    std::string ExpProfileName;                  // PoeFixer's profile they came from

    // Takes over the profile in use in PoeFixer's own Expedition planner.
    bool ImportExpeditionProfile(const std::filesystem::path& directory) {
        std::ifstream in(directory.parent_path().parent_path() / "Configs" / "radar" / "expedition.json");
        if (!in.is_open()) return false;
        const std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto profile = ExpProfile::Parse(json);
        if (!profile) return false;
        for (const auto& [name, weight] : profile->RuneWeights) {
            if (const int r = ExpPlan::RuneIndex(name); r >= 0) ExpRuneWeights[r] = std::clamp(weight, 0.f, 100.f);
        }
        ExpTransferWeights.fill(-1.f);
        for (const auto& [name, weight] : profile->TransferWeights) {
            if (const int r = ExpPlan::RuneIndex(name); r >= 0) ExpTransferWeights[r] = std::clamp(weight, 0.f, 100.f);
        }
        const std::pair<const char*, float*> types[] = {
            { "Logbook", &ExpWeightLogbook }, { "Strongbox", &ExpWeightStrongbox } };
        for (const auto& [name, target] : types) {
            const auto it = profile->TypeWeights.find(name);
            if (it != profile->TypeWeights.end()) *target = std::clamp(it->second, 0.f, 100.f);
        }
        for (int i = 0; i < ExpChests::kCount; ++i) {
            const auto it = profile->TypeWeights.find(std::string("RewardChest") + ExpChests::kTypes[i].Id);
            if (it != profile->TypeWeights.end()) ExpChestTypes[i].Weight = std::clamp(it->second, 0.f, 100.f);
        }
        ExpRelicMods.clear();
        for (const auto& [mod, weight] : profile->RelicMods) ExpRelicMods[mod] = std::clamp(weight, -100.f, 100.f);
        if (profile->PriceBoost) ExpPrioritizeExpensive = *profile->PriceBoost;
        if (profile->PriceBoostMinDiv) ExpMinDivPriority = std::clamp(*profile->PriceBoostMinDiv, 0.f, 50.f);
        if (profile->FinaleBias) ExpBiggestLast = *profile->FinaleBias > 0.f;
        if (profile->NormalTargetRadius) ExpTargetRadius = std::clamp(*profile->NormalTargetRadius, 100.f, 1000.f);
        ExpProfileName = profile->Name;
        ExpWeightsKnown = true;
        return true;
    }

    static std::array<float, ExpPlan::kRuneCount> DefaultRuneWeights() {
        std::array<float, ExpPlan::kRuneCount> w{};
        w.fill(30.f);
        return w;
    }
    // A golden rune is worth more than anything else it could catch, the rare ones the most.
    static std::array<float, ExpPlan::kRuneCount> DefaultTransferWeights() {
        std::array<float, ExpPlan::kRuneCount> w{};
        w.fill(40.f);
        for (int r = ExpPlan::kFirstRareRune; r <= ExpPlan::kLastRareRune; ++r) w[r] = 70.f;
        w[ExpPlan::kOpulentRune] = 100.f;
        return w;
    }

    bool  ShowLevelingHud      = true;
    bool  LockLevelingHud      = true;
    bool  ShowOptionalSteps    = true;
    bool  HideCompletedSteps   = false;
    float LevelingHudAlpha     = 0.78f;  // Guide HUD opacity
    float GuideHudScale        = 1.0f;
    bool  ShowStatusHud        = true;
    float StatusHudAlpha       = 0.78f;
    float StatusHudScale       = 1.0f;
    float LeagueHudAlpha       = 0.78f;
    float GuideHudPosX         = 24.f;
    float GuideHudPosY         = 120.f;
    float StatusHudPosX        = 360.f;
    float StatusHudPosY        = 24.f;
    bool  ShowLeagueHud        = true;
    float LeagueHudScale       = 1.5f;
    float LeagueHudPosX        = 360.f;
    float LeagueHudPosY        = 110.f;
    float LeagueHudW           = 260.f;
    float LeagueHudH           = 72.f;
    bool  ShowSpeedrunTimer    = true;
    bool  PauseTimerOutOfFocus = true;
    bool  ShowExpPenalty       = true;

    bool        VendorRegexEnabled = true;
    std::string VendorRegex        = "mov|life|res|spirit";
    std::string GuideFile          = "leveling_guide_angormus.tsv";

    ImVec4 NextZoneColor     { 0.00f, 0.90f, 1.00f, 0.95f };  // Cyan: required next-zone exit
    ImVec4 RequiredObjColor  { 1.00f, 0.84f, 0.04f, 0.95f };  // Yellow: main quest / required / boss
    ImVec4 OptionalSideColor { 0.28f, 0.62f, 1.00f, 0.95f };  // Blue: optional side objective
    ImVec4 CompletedColor    { 0.50f, 0.50f, 0.50f, 0.30f };  // Dim Gray: checked off in HUD
    ImVec4 RitualColor       { 1.00f, 0.22f, 0.45f, 0.95f };  // Crimson Pink: Ritual Altar
    ImVec4 AbyssColor        { 0.20f, 1.00f, 0.40f, 0.95f };  // Neon Green: Abyss
    ImVec4 BreachColor       { 0.72f, 0.25f, 1.00f, 0.95f };  // Violet: Breach / Delirium
    ImVec4 ExpeditionColor   { 0.20f, 0.80f, 1.00f, 0.95f };  // Sky Blue: Expedition
    ImVec4 VaalTempleColor   { 1.00f, 0.35f, 0.15f, 0.95f };  // Vaal Crimson-Orange: Vaal Temple / Beacon
    ImVec4 StoneCircleColor  { 0.85f, 0.45f, 1.00f, 0.95f };  // Lavender: Stone Circle
    ImVec4 RareMonsterColor  { 1.00f, 0.85f, 0.10f, 1.00f };  // Bright Yellow: Rare Monster
    ImVec4 UniqueMonsterColor{ 1.00f, 0.30f, 0.08f, 1.00f };  // Orange-Red: Unique / Boss Monster
    ImVec4 MagicMonsterColor { 0.35f, 0.65f, 1.00f, 0.95f };  // Blue: Magic Monster
    ImVec4 WispWildColor     { 0.72f, 0.35f, 1.00f, 1.00f };  // Purple: Wild wisp
    ImVec4 WispPrimalColor   { 0.30f, 0.65f, 1.00f, 1.00f };  // Blue: Primal wisp
    ImVec4 WispVividColor    { 1.00f, 0.88f, 0.15f, 1.00f };  // Yellow: Vivid wisp
    ImVec4 WispSacredColor   { 1.00f, 0.55f, 0.10f, 1.00f };  // Orange: Sacred wisp
    ImVec4 WispBloodColor    { 1.00f, 0.20f, 0.20f, 1.00f };  // Red: Blood wisp
    ImVec4 WispOtherColor    { 0.90f, 0.90f, 0.90f, 1.00f };  // White: unrecognized wisp
    ImVec4 WaypointColor     { 0.16f, 1.00f, 0.43f, 1.00f };  // Lime Green: Waypoint
    ImVec4 CheckpointColor   { 1.00f, 0.55f, 0.10f, 1.00f };  // Bright Orange: Checkpoint
    ImVec4 TransitionColor   { 0.80f, 0.40f, 1.00f, 1.00f };
    ImVec4 WalkableColor     { 1.00f, 1.00f, 1.00f, 0.55f };
    ImVec4 MechanicColor     { 0.72f, 0.30f, 1.00f, 1.00f };  // Purple: league mechanic

    std::vector<TargetRule> Rules;

    void Save(const std::filesystem::path& directory) const;
    void Load(const std::filesystem::path& directory);
    void LoadRules(const std::filesystem::path& directory);
    void WriteDefaultRules(const std::filesystem::path& path) const;
};

inline void ZonePathSettings::Save(const std::filesystem::path& directory) const {
    const std::filesystem::path p = directory / "config" / "settings.json";
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(p);
    if (!out.is_open()) return;
    out << "{\n";
    out << "  \"DrawPathLines\": "    << (DrawPathLines    ? "true" : "false") << ",\n";
    out << "  \"DrawTargetLabels\": " << (DrawTargetLabels ? "true" : "false") << ",\n";
    out << "  \"UseAutoHeuristic\": " << (UseAutoHeuristic ? "true" : "false") << ",\n";
    out << "  \"DrawTransitions\": "  << (DrawTransitions  ? "true" : "false") << ",\n";
    out << "  \"DrawWaypoints\": "    << (DrawWaypoints    ? "true" : "false") << ",\n";
    out << "  \"DrawCheckpoints\": "  << (DrawCheckpoints  ? "true" : "false") << ",\n";
    out << "  \"DrawWalkable\": "     << (DrawWalkable     ? "true" : "false") << ",\n";
    out << "  \"LineThickness\": "    << LineThickness << ",\n";
    out << "  \"LineAlpha\": "        << LineAlpha << ",\n";
    out << "  \"DotRadius\": "        << DotRadius << ",\n";
    out << "  \"AutoHideCampaignInEndgame\": " << (AutoHideCampaignInEndgame ? "true" : "false") << ",\n";
    out << "  \"ShowRitualDot\": "    << (ShowRitualDot    ? "true" : "false") << ",\n";
    out << "  \"ShowRitualLine\": "   << (ShowRitualLine   ? "true" : "false") << ",\n";
    out << "  \"ShowAbyssDot\": "     << (ShowAbyssDot     ? "true" : "false") << ",\n";
    out << "  \"ShowAbyssLine\": "    << (ShowAbyssLine    ? "true" : "false") << ",\n";
    out << "  \"ShowBreachDot\": "    << (ShowBreachDot    ? "true" : "false") << ",\n";
    out << "  \"ShowBreachLine\": "   << (ShowBreachLine   ? "true" : "false") << ",\n";
    out << "  \"ShowExpeditionDot\": " << (ShowExpeditionDot ? "true" : "false") << ",\n";
    out << "  \"ShowExpeditionLine\": " << (ShowExpeditionLine ? "true" : "false") << ",\n";
    out << "  \"ShowVaalTempleDot\": " << (ShowVaalTempleDot ? "true" : "false") << ",\n";
    out << "  \"ShowVaalTempleLine\": " << (ShowVaalTempleLine ? "true" : "false") << ",\n";
    out << "  \"ShowStoneCircleDot\": " << (ShowStoneCircleDot ? "true" : "false") << ",\n";
    out << "  \"ShowStoneCircleLine\": " << (ShowStoneCircleLine ? "true" : "false") << ",\n";
    out << "  \"ShowRareMonsters\": "   << (ShowRareMonsters   ? "true" : "false") << ",\n";
    out << "  \"ShowUniqueMonsters\": " << (ShowUniqueMonsters ? "true" : "false") << ",\n";
    out << "  \"ShowMagicMonsters\": "  << (ShowMagicMonsters  ? "true" : "false") << ",\n";
    out << "  \"MonsterDotRadius\": "   << MonsterDotRadius << ",\n";
    out << "  \"ShowWisps\": "          << (ShowWisps          ? "true" : "false") << ",\n";
    out << "  \"ShowWispNames\": "      << (ShowWispNames      ? "true" : "false") << ",\n";
    out << "  \"ShowWispsMinimap\": "   << (ShowWispsMinimap   ? "true" : "false") << ",\n";
    out << "  \"WispIconSize\": "       << WispIconSize << ",\n";
    out << "  \"ShowStrongboxes\": "    << (ShowStrongboxes    ? "true" : "false") << ",\n";
    out << "  \"ShowStrongboxNames\": " << (ShowStrongboxNames ? "true" : "false") << ",\n";
    out << "  \"ShowStrongboxHud\": "   << (ShowStrongboxHud   ? "true" : "false") << ",\n";
    out << "  \"StrongboxHudScale\": "  << StrongboxHudScale << ",\n";
    out << "  \"StrongboxHudAlpha\": "  << StrongboxHudAlpha << ",\n";
    out << "  \"StrongboxHudPosX\": "   << StrongboxHudPosX << ",\n";
    out << "  \"StrongboxHudPosY\": "   << StrongboxHudPosY << ",\n";
    out << "  \"ShowTemplePlanner\": "  << (ShowTemplePlanner ? "true" : "false") << ",\n";
    out << "  \"ShowTempleMap\": " << (ShowTempleMap ? "true" : "false") << ",\n";
    out << "  \"TempleUseMedallions\": " << (TempleUseMedallions ? "true" : "false") << ",\n";
    out << "  \"ShowTempleSteps\": " << (ShowTempleSteps ? "true" : "false") << ",\n";
    out << "  \"ShowTempleLoose\": " << (ShowTempleLoose ? "true" : "false") << ",\n";
    out << "  \"TempleGoal\": "         << TempleGoal << ",\n";
    out << "  \"TemplePoints\": "       << TemplePoints << ",\n";
    out << "  \"TemplePointsTotal\": "  << TemplePointsTotal << ",\n";
    out << "  \"TempleCalm\": "         << TempleCalm << ",\n";
    out << "  \"ShowAtlasBookmarks\": " << (ShowAtlasBookmarks ? "true" : "false") << ",\n";
    out << "  \"AtlasDrag\": "          << (AtlasDrag ? "true" : "false") << ",\n";
    out << "  \"AtlasHudMinimized\": "  << (AtlasHudMinimized ? "true" : "false") << ",\n";
    out << "  \"AtlasHudScale\": "      << AtlasHudScale << ",\n";
    out << "  \"AtlasHudPosX\": "       << AtlasHudPosX << ",\n";
    out << "  \"AtlasHudPosY\": "       << AtlasHudPosY << ",\n";
    out << "  \"TempleHudScale\": "     << TempleHudScale << ",\n";
    out << "  \"TempleHudPosX\": "      << TempleHudPosX << ",\n";
    out << "  \"TempleHudPosY\": "      << TempleHudPosY << ",\n";
    out << "  \"ShowManaWindow\": "     << (ShowManaWindow ? "true" : "false") << ",\n";
    out << "  \"ManaWindowSeconds\": "  << ManaWindowSeconds << ",\n";
    out << "  \"ManaWindowScale\": "    << ManaWindowScale << ",\n";
    out << "  \"ManaWindowPosX\": "     << ManaWindowPosX << ",\n";
    out << "  \"ManaWindowPosY\": "     << ManaWindowPosY << ",\n";
    out << "  \"ShowMapBossLine\": "  << (ShowMapBossLine  ? "true" : "false") << ",\n";
    out << "  \"ShowRuneshapeHud\": "       << (ShowRuneshapeHud       ? "true" : "false") << ",\n";
    out << "  \"ShowRuneshapeMapTags\": "   << (ShowRuneshapeMapTags   ? "true" : "false") << ",\n";
    out << "  \"ShowRuneshapeMinimap\": "   << (ShowRuneshapeMinimap   ? "true" : "false") << ",\n";
    out << "  \"RuneshapeHudMinimized\": "  << (RuneshapeHudMinimized  ? "true" : "false") << ",\n";
    out << "  \"RuneshapeListsFolded\": "   << (RuneshapeListsFolded   ? "true" : "false") << ",\n";
    out << "  \"OverlayHoldKey\": "         << OverlayHoldKey << ",\n";
    out << "  \"OverlayHoldShows\": "       << (OverlayHoldShows ? "true" : "false") << ",\n";
    out << "  \"RuneshapeMinimizeKey\": "   << RuneshapeMinimizeKey << ",\n";
    out << "  \"RuneshapeHideCompleted\": " << (RuneshapeHideCompleted ? "true" : "false") << ",\n";
    out << "  \"RuneListRewardName\": " << (RuneListRewardName ? "true" : "false") << ",\n";
    out << "  \"RuneListPrice\": " << (RuneListPrice ? "true" : "false") << ",\n";
    out << "  \"RuneListTotal\": " << (RuneListTotal ? "true" : "false") << ",\n";
    out << "  \"RuneListAllRunes\": " << (RuneListAllRunes ? "true" : "false") << ",\n";
    out << "  \"RuneListRuneNames\": " << (RuneListRuneNames ? "true" : "false") << ",\n";
    out << "  \"RuneshapeCurrency\": "      << RuneshapeCurrency << ",\n";
    out << "  \"RuneshapeMinPrice\": "      << RuneshapeMinPrice << ",\n";
    out << "  \"RuneshapeMinUnit\": "       << RuneshapeMinUnit << ",\n";
    out << "  \"RuneshapeHudScale\": "      << RuneshapeHudScale << ",\n";
    out << "  \"RuneshapeHudAlpha\": "      << RuneshapeHudAlpha << ",\n";
    out << "  \"RuneshapeHudPosX\": "       << RuneshapeHudPosX << ",\n";
    out << "  \"RuneshapeHudPosY\": "       << RuneshapeHudPosY << ",\n";
    out << "  \"ShowExpeditionPlanner\": "  << (ShowExpeditionPlanner ? "true" : "false") << ",\n";
    out << "  \"ShowExpWorldRing\": "       << (ShowExpWorldRing      ? "true" : "false") << ",\n";
    out << "  \"ShowExpMinimapNext\": "     << (ShowExpMinimapNext    ? "true" : "false") << ",\n";
    out << "  \"ExpAutoScaleMods\": "       << (ExpAutoScaleMods      ? "true" : "false") << ",\n";
    out << "  \"ExpCharges\": "             << ExpCharges << ",\n";
    out << "  \"ExpGrandCharges\": "        << ExpGrandCharges << ",\n";
    for (const auto& [key, value] : std::initializer_list<std::pair<const char*, float>>{
             { "ExpPlaceRange", ExpPlaceRange }, { "ExpBlastSize", ExpBlastSize },
             { "ExpMapPlaceRange", ExpMapPlaceRange }, { "ExpMapBlastSize", ExpMapBlastSize }, { "ExpTargetRadius", ExpTargetRadius },
             { "ExpWeightRemnant", ExpWeightRemnant },
             { "ExpWeightLogbook", ExpWeightLogbook }, { "ExpWeightStrongbox", ExpWeightStrongbox }, { "ExpWeightElite", ExpWeightElite },
             { "ExpWeightMonster", ExpWeightMonster }, { "ExpWeightRelic", ExpWeightRelic },
             { "ExpWeightOther", ExpWeightOther } }) {
        out << "  \"" << key << "\": " << value << ",\n";
    }
    for (const auto& [key, value] : std::initializer_list<std::pair<const char*, bool>>{
             { "ExpPrioritizeExpensive", ExpPrioritizeExpensive }, { "ExpBiggestLast", ExpBiggestLast },
             { "ShowExpRouteOnMap", ShowExpRouteOnMap }, { "ShowExpMapCircles", ShowExpMapCircles },
             { "ShowExpRuneWindow", ShowExpRuneWindow }, { "ShowExpGoldFrame", ShowExpGoldFrame },
             { "ShowExpChestsOnMap", ShowExpChestsOnMap }, { "ShowExpChestsMinimap", ShowExpChestsMinimap },
             { "ShowExpChestTotals", ShowExpChestTotals } }) {
        out << "  \"" << key << "\": " << (value ? "true" : "false") << ",\n";
    }
    for (int i = 0; i < ExpChests::kCount; ++i) {
        const std::string key = std::string("  \"ExpChest") + ExpChests::kTypes[i].Id;
        out << key << "Weight\": " << ExpChestTypes[i].Weight << ",\n";
        out << key << "Show\": " << (ExpChestTypes[i].Show ? "true" : "false") << ",\n";
        out << key << "Highlight\": " << (ExpChestTypes[i].Highlight ? "true" : "false") << ",\n";
    }
    out << "  \"ExpRelicMods\": {";
    for (auto it = ExpRelicMods.begin(); it != ExpRelicMods.end(); ++it) {
        out << (it == ExpRelicMods.begin() ? "" : ", ") << "\"" << it->first << "\": " << it->second;
    }
    out << "},\n";
    for (const auto& [key, list] : { std::pair{ "ExpRuneWeights", &ExpRuneWeights },
                                     std::pair{ "ExpTransferWeights", &ExpTransferWeights } }) {
        out << "  \"" << key << "\": [";
        for (size_t i = 0; i < list->size(); ++i) out << (i ? ", " : "") << (*list)[i];
        out << "],\n";
    }
    out << "  \"ExpMinDivPriority\": "      << ExpMinDivPriority << ",\n";
    out << "  \"ShowMechanic\": "       << (ShowMechanic     ? "true" : "false") << ",\n";
    out << "  \"DrawMechanicLine\": "   << (DrawMechanicLine ? "true" : "false") << ",\n";
    out << "  \"MechanicR\": " << MechanicColor.x << ",\n";
    out << "  \"MechanicG\": " << MechanicColor.y << ",\n";
    out << "  \"MechanicB\": " << MechanicColor.z << ",\n";
    out << "  \"MechanicA\": " << MechanicColor.w << ",\n";
    out << "  \"GuideHudScale\": "       << GuideHudScale << ",\n";
    out << "  \"ShowStatusHud\": "       << (ShowStatusHud ? "true" : "false") << ",\n";
    out << "  \"StatusHudAlpha\": "      << StatusHudAlpha << ",\n";
    out << "  \"StatusHudScale\": "      << StatusHudScale << ",\n";
    out << "  \"LeagueHudAlpha\": "      << LeagueHudAlpha << ",\n";
    out << "  \"ShowLevelingHud\": "    << (ShowLevelingHud    ? "true" : "false") << ",\n";
    out << "  \"LockLevelingHud\": "    << (LockLevelingHud    ? "true" : "false") << ",\n";
    out << "  \"ShowOptionalSteps\": "  << (ShowOptionalSteps  ? "true" : "false") << ",\n";
    auto escapeJson = [](const std::string& s) {
        std::string out;
        out.reserve(s.size() + 8);
        for (char c : s) {
            if (c == '\\' || c == '"') out.push_back('\\');
            out.push_back(c);
        }
        return out;
    };
    out << "  \"HideCompletedSteps\": "   << (HideCompletedSteps   ? "true" : "false") << ",\n";
    out << "  \"LevelingHudAlpha\": "     << LevelingHudAlpha << ",\n";
    out << "  \"GuideHudPosX\": "         << GuideHudPosX << ",\n";
    out << "  \"GuideHudPosY\": "         << GuideHudPosY << ",\n";
    out << "  \"StatusHudPosX\": "        << StatusHudPosX << ",\n";
    out << "  \"StatusHudPosY\": "        << StatusHudPosY << ",\n";
    out << "  \"ShowLeagueHud\": "        << (ShowLeagueHud        ? "true" : "false") << ",\n";
    out << "  \"LeagueHudScale\": "       << LeagueHudScale << ",\n";
    out << "  \"LeagueHudPosX\": "        << LeagueHudPosX << ",\n";
    out << "  \"LeagueHudPosY\": "        << LeagueHudPosY << ",\n";
    out << "  \"LeagueHudW\": "           << LeagueHudW << ",\n";
    out << "  \"LeagueHudH\": "           << LeagueHudH << ",\n";
    out << "  \"ShowSpeedrunTimer\": "    << (ShowSpeedrunTimer    ? "true" : "false") << ",\n";
    out << "  \"PauseTimerOutOfFocus\": " << (PauseTimerOutOfFocus ? "true" : "false") << ",\n";
    out << "  \"ShowExpPenalty\": "       << (ShowExpPenalty       ? "true" : "false") << ",\n";
    out << "  \"VendorRegexEnabled\": "   << (VendorRegexEnabled   ? "true" : "false") << ",\n";
    auto writeColor = [&](const char* key, const ImVec4& c, bool comma) {
        out << "  \"" << key << "\": [" << c.x << ", " << c.y << ", " << c.z << ", " << c.w << "]"
            << (comma ? ",\n" : "\n");
    };
    out << "  \"AtlasWatch\": \"" << escapeJson(AtlasWatch) << "\",\n";
    out << "  \"AtlasContents\": \"" << escapeJson(AtlasContents) << "\",\n";
    out << "  \"TempleLink\": \"" << escapeJson(TempleLink) << "\",\n";
    out << "  \"VendorRegex\": \""      << escapeJson(VendorRegex) << "\",\n";
    out << "  \"GuideFile\": \""        << escapeJson(GuideFile) << "\",\n";
    writeColor("NextZoneColor",     NextZoneColor,     true);
    writeColor("RequiredObjColor",  RequiredObjColor,  true);
    writeColor("OptionalSideColor", OptionalSideColor, true);
    writeColor("CompletedColor",    CompletedColor,    true);
    writeColor("RitualColor",       RitualColor,       true);
    writeColor("AbyssColor",        AbyssColor,        true);
    writeColor("BreachColor",       BreachColor,       true);
    writeColor("ExpeditionColor",   ExpeditionColor,   true);
    writeColor("VaalTempleColor",   VaalTempleColor,   true);
    writeColor("StoneCircleColor",  StoneCircleColor,  true);
    writeColor("RareMonsterColor",  RareMonsterColor,  true);
    writeColor("UniqueMonsterColor",UniqueMonsterColor,true);
    writeColor("MagicMonsterColor", MagicMonsterColor, true);
    writeColor("WispWildColor", WispWildColor, true);
    writeColor("WispPrimalColor", WispPrimalColor, true);
    writeColor("WispVividColor", WispVividColor, true);
    writeColor("WispSacredColor", WispSacredColor, true);
    writeColor("WispBloodColor", WispBloodColor, true);
    writeColor("WispOtherColor", WispOtherColor, true);
    writeColor("WaypointColor",     WaypointColor,     true);
    writeColor("CheckpointColor",   CheckpointColor,   true);
    writeColor("TransitionColor",   TransitionColor,   true);
    writeColor("WalkableColor",     WalkableColor,     false);
    out << "}\n";
}

inline void ZonePathSettings::Load(const std::filesystem::path& directory) {
    const std::filesystem::path p = directory / "config" / "settings.json";
    if (std::filesystem::exists(p)) {
        std::ifstream in(p);
        if (in.is_open()) {
            const std::string content((std::istreambuf_iterator<char>(in)),
                                      std::istreambuf_iterator<char>());
            auto readBool = [&](const char* key, bool fallback) -> bool {
                const std::string k = std::string("\"") + key + "\"";
                const size_t pos = content.find(k);
                if (pos == std::string::npos) return fallback;
                const size_t colon = content.find(':', pos + k.size());
                if (colon == std::string::npos) return fallback;
                const size_t t = content.find("true", colon);
                const size_t f = content.find("false", colon);
                if (t != std::string::npos && (f == std::string::npos || t < f)) return true;
                if (f != std::string::npos) return false;
                return fallback;
            };
            DrawPathLines    = readBool("DrawPathLines", DrawPathLines);
            DrawTargetLabels = readBool("DrawTargetLabels", DrawTargetLabels);
            UseAutoHeuristic = readBool("UseAutoHeuristic", UseAutoHeuristic);
            DrawTransitions    = readBool("DrawTransitions", DrawTransitions);
            DrawWaypoints      = readBool("DrawWaypoints", DrawWaypoints);
            DrawCheckpoints    = readBool("DrawCheckpoints", DrawCheckpoints);
            DrawWalkable       = readBool("DrawWalkable", DrawWalkable);
            AutoHideCampaignInEndgame = readBool("AutoHideCampaignInEndgame", AutoHideCampaignInEndgame);
            ShowRitualDot      = readBool("ShowRitualDot", ShowRitualDot);
            ShowRitualLine     = readBool("ShowRitualLine", ShowRitualLine);
            ShowAbyssDot       = readBool("ShowAbyssDot", ShowAbyssDot);
            ShowAbyssLine      = readBool("ShowAbyssLine", ShowAbyssLine);
            ShowBreachDot      = readBool("ShowBreachDot", ShowBreachDot);
            ShowBreachLine     = readBool("ShowBreachLine", ShowBreachLine);
            ShowExpeditionDot  = readBool("ShowExpeditionDot", ShowExpeditionDot);
            ShowExpeditionLine = readBool("ShowExpeditionLine", ShowExpeditionLine);
            ShowVaalTempleDot  = readBool("ShowVaalTempleDot", ShowVaalTempleDot);
            ShowVaalTempleLine = readBool("ShowVaalTempleLine", ShowVaalTempleLine);
            ShowStoneCircleDot  = readBool("ShowStoneCircleDot", ShowStoneCircleDot);
            ShowStoneCircleLine = readBool("ShowStoneCircleLine", ShowStoneCircleLine);
            ShowRareMonsters   = readBool("ShowRareMonsters", ShowRareMonsters);
            ShowUniqueMonsters = readBool("ShowUniqueMonsters", ShowUniqueMonsters);
            ShowMagicMonsters  = readBool("ShowMagicMonsters", ShowMagicMonsters);
            ShowWisps          = readBool("ShowWisps", ShowWisps);
            ShowWispNames      = readBool("ShowWispNames", ShowWispNames);
            ShowWispsMinimap   = readBool("ShowWispsMinimap", ShowWispsMinimap);
            ShowStrongboxes    = readBool("ShowStrongboxes", ShowStrongboxes);
            ShowStrongboxNames = readBool("ShowStrongboxNames", ShowStrongboxNames);
            ShowStrongboxHud   = readBool("ShowStrongboxHud", ShowStrongboxHud);
            ShowAtlasBookmarks = readBool("ShowAtlasBookmarks", ShowAtlasBookmarks);
            AtlasDrag          = readBool("AtlasDrag", AtlasDrag);
            AtlasHudMinimized  = readBool("AtlasHudMinimized", AtlasHudMinimized);
            ShowTemplePlanner   = readBool("ShowTemplePlanner", ShowTemplePlanner);
            ShowTempleMap = readBool("ShowTempleMap", ShowTempleMap);
            TempleUseMedallions = readBool("TempleUseMedallions", TempleUseMedallions);
            ShowTempleSteps = readBool("ShowTempleSteps", ShowTempleSteps);
            ShowTempleLoose = readBool("ShowTempleLoose", ShowTempleLoose);
            ShowManaWindow     = readBool("ShowManaWindow", ShowManaWindow);
            ShowMapBossLine    = readBool("ShowMapBossLine", ShowMapBossLine);
            ShowRuneshapeHud       = readBool("ShowRuneshapeHud", ShowRuneshapeHud);
            ShowRuneshapeMapTags   = readBool("ShowRuneshapeMapTags", ShowRuneshapeMapTags);
            ShowRuneshapeMinimap   = readBool("ShowRuneshapeMinimap", ShowRuneshapeMinimap);
            RuneshapeHudMinimized  = readBool("RuneshapeHudMinimized", RuneshapeHudMinimized);
            RuneshapeListsFolded   = readBool("RuneshapeListsFolded", RuneshapeListsFolded);
            RuneshapeHideCompleted = readBool("RuneshapeHideCompleted", RuneshapeHideCompleted);
            RuneListRewardName = readBool("RuneListRewardName", RuneListRewardName);
            RuneListPrice = readBool("RuneListPrice", RuneListPrice);
            RuneListTotal = readBool("RuneListTotal", RuneListTotal);
            RuneListAllRunes = readBool("RuneListAllRunes", RuneListAllRunes);
            RuneListRuneNames = readBool("RuneListRuneNames", RuneListRuneNames);
            ShowExpeditionPlanner  = readBool("ShowExpeditionPlanner", ShowExpeditionPlanner);
            ShowExpWorldRing       = readBool("ShowExpWorldRing", ShowExpWorldRing);
            ShowExpMinimapNext     = readBool("ShowExpMinimapNext", ShowExpMinimapNext);
            ExpAutoScaleMods       = readBool("ExpAutoScaleMods", ExpAutoScaleMods);
            ExpPrioritizeExpensive = readBool("ExpPrioritizeExpensive", ExpPrioritizeExpensive);
            ExpBiggestLast         = readBool("ExpBiggestLast", ExpBiggestLast);
            ShowExpRouteOnMap      = readBool("ShowExpRouteOnMap", ShowExpRouteOnMap);
            ShowExpMapCircles      = readBool("ShowExpMapCircles", ShowExpMapCircles);
            ShowExpRuneWindow      = readBool("ShowExpRuneWindow", ShowExpRuneWindow);
            ShowExpGoldFrame       = readBool("ShowExpGoldFrame", ShowExpGoldFrame);
            ShowExpChestsOnMap     = readBool("ShowExpChestsOnMap", ShowExpChestsOnMap);
            ShowExpChestsMinimap   = readBool("ShowExpChestsMinimap", ShowExpChestsMinimap);
            ShowExpChestTotals     = readBool("ShowExpChestTotals", ShowExpChestTotals);
            ShowLevelingHud    = readBool("ShowLevelingHud", ShowLevelingHud);
            ShowMechanic       = readBool("ShowMechanic", ShowMechanic);
            DrawMechanicLine   = readBool("DrawMechanicLine", DrawMechanicLine);
            ShowStatusHud      = readBool("ShowStatusHud", ShowStatusHud);
            LockLevelingHud    = readBool("LockLevelingHud", LockLevelingHud);
            ShowOptionalSteps  = readBool("ShowOptionalSteps", ShowOptionalSteps);
            HideCompletedSteps   = readBool("HideCompletedSteps", HideCompletedSteps);
            ShowSpeedrunTimer    = readBool("ShowSpeedrunTimer", ShowSpeedrunTimer);
            ShowLeagueHud        = readBool("ShowLeagueHud", ShowLeagueHud);
            PauseTimerOutOfFocus = readBool("PauseTimerOutOfFocus", PauseTimerOutOfFocus);
            ShowExpPenalty       = readBool("ShowExpPenalty", ShowExpPenalty);
            VendorRegexEnabled   = readBool("VendorRegexEnabled", VendorRegexEnabled);

            auto readString = [&](const char* key, std::string& dst) {
                const std::string k = std::string("\"") + key + "\"";
                const size_t rpos = content.find(k);
                if (rpos == std::string::npos) return;
                const size_t colon = content.find(':', rpos + k.size());
                const size_t q1 = (colon != std::string::npos) ? content.find('"', colon + 1) : std::string::npos;
                if (q1 == std::string::npos) return;
                std::string val;
                for (size_t i = q1 + 1; i < content.size() && content[i] != '"'; ++i) {
                    if (content[i] == '\\' && i + 1 < content.size()) ++i;
                    val.push_back(content[i]);
                }
                dst = std::move(val);
            };
            readString("VendorRegex", VendorRegex);
            readString("TempleLink", TempleLink);
            readString("AtlasWatch", AtlasWatch);
            readString("AtlasContents", AtlasContents);
            readString("GuideFile", GuideFile);

            auto readFloat = [&](const char* key, float lo, float hi, float& dst) {
                const size_t fpos = content.find(std::string("\"") + key + "\"");
                if (fpos == std::string::npos) return;
                const size_t colon = content.find(':', fpos);
                if (colon == std::string::npos) return;
                const float v = std::strtof(content.c_str() + colon + 1, nullptr);
                if (v >= lo && v <= hi) dst = v;
            };
            readFloat("LineThickness", 1.0f, 10.0f, LineThickness);
            readFloat("LineAlpha", 0.05f, 1.0f, LineAlpha);
            readFloat("DotRadius", 2.0f, 12.0f, DotRadius);
            readFloat("MechanicR", 0.0f, 1.0f, MechanicColor.x);
            readFloat("MechanicG", 0.0f, 1.0f, MechanicColor.y);
            readFloat("MechanicB", 0.0f, 1.0f, MechanicColor.z);
            readFloat("MechanicA", 0.0f, 1.0f, MechanicColor.w);
            readFloat("GuideHudScale", 0.6f, 2.5f, GuideHudScale);
            readFloat("StatusHudAlpha", 0.05f, 1.0f, StatusHudAlpha);
            readFloat("StatusHudScale", 0.6f, 3.0f, StatusHudScale);
            readFloat("LeagueHudAlpha", 0.05f, 1.0f, LeagueHudAlpha);
            readFloat("LevelingHudAlpha", 0.05f, 1.0f, LevelingHudAlpha);
            readFloat("GuideHudPosX", 0.0f, 7680.0f, GuideHudPosX);
            readFloat("GuideHudPosY", 0.0f, 4320.0f, GuideHudPosY);
            readFloat("StatusHudPosX", 0.0f, 7680.0f, StatusHudPosX);
            readFloat("StatusHudPosY", 0.0f, 4320.0f, StatusHudPosY);
            readFloat("LeagueHudScale", 0.8f, 3.5f, LeagueHudScale);
            readFloat("LeagueHudPosX", 0.0f, 7680.0f, LeagueHudPosX);
            readFloat("LeagueHudPosY", 0.0f, 4320.0f, LeagueHudPosY);
            readFloat("LeagueHudW", 120.0f, 1600.0f, LeagueHudW);
            readFloat("LeagueHudH", 40.0f, 800.0f, LeagueHudH);
            {
                float curF = static_cast<float>(RuneshapeCurrency);
                readFloat("RuneshapeCurrency", 0.0f, 3.0f, curF);
                RuneshapeCurrency = static_cast<int>(curF);
            }
            {
                float keyF = static_cast<float>(RuneshapeMinimizeKey);
                readFloat("RuneshapeMinimizeKey", 0.0f, 254.0f, keyF);
                RuneshapeMinimizeKey = static_cast<int>(keyF);
                float holdF = static_cast<float>(OverlayHoldKey);
                readFloat("OverlayHoldKey", 0.0f, 254.0f, holdF);
                OverlayHoldKey = static_cast<int>(holdF);
                OverlayHoldShows = readBool("OverlayHoldShows", OverlayHoldShows);
            }
            readFloat("RuneshapeMinExalt", 0.0f, 10000.0f, RuneshapeMinPrice);   // up to 1.5.0, always Exalted
            readFloat("RuneshapeMinPrice", 0.0f, 1000000.0f, RuneshapeMinPrice);
            {
                float unit = static_cast<float>(RuneshapeMinUnit);
                readFloat("RuneshapeMinUnit", 1.0f, 3.0f, unit);
                RuneshapeMinUnit = static_cast<int>(unit);
            }
            readFloat("RuneshapeHudScale", 0.6f, 2.5f, RuneshapeHudScale);
            readFloat("RuneshapeHudAlpha", 0.05f, 1.0f, RuneshapeHudAlpha);
            readFloat("RuneshapeHudPosX", 0.0f, 7680.0f, RuneshapeHudPosX);
            readFloat("RuneshapeHudPosY", 0.0f, 4320.0f, RuneshapeHudPosY);
            {
                float chF = static_cast<float>(ExpCharges);
                readFloat("ExpCharges", 1.0f, 30.0f, chF);
                ExpCharges = static_cast<int>(chF);
                float grandF = static_cast<float>(ExpGrandCharges);
                readFloat("ExpGrandCharges", 1.0f, 40.0f, grandF);
                ExpGrandCharges = static_cast<int>(grandF);
            }
            readFloat("ExpPlaceRange", 40.0f, 260.0f, ExpPlaceRange);
            readFloat("ExpBlastSize", 10.0f, 120.0f, ExpBlastSize);
            readFloat("ExpMapPlaceRange", 40.0f, 260.0f, ExpMapPlaceRange);
            readFloat("ExpMapBlastSize", 10.0f, 120.0f, ExpMapBlastSize);
            readFloat("ExpTargetRadius", 100.0f, 1000.0f, ExpTargetRadius);
            readFloat("ExpWeightRemnant", 0.0f, 100.0f, ExpWeightRemnant);
            readFloat("ExpWeightStrongbox", 0.0f, 100.0f, ExpWeightStrongbox);
            // Up to 1.9.5 there was one weight for all but currency chests, and the one for rare currency had no effect.
            readFloat("ExpWeightChestCurrency", 0.0f, 100.0f, ExpChestTypes[ExpChests::kCurrency].Weight);
            for (int i = 0; i < ExpChests::kCount; ++i) {
                const std::string key = std::string("ExpChest") + ExpChests::kTypes[i].Id;
                ExpChests::Setting& chest = ExpChestTypes[i];
                readFloat((key + "Weight").c_str(), 0.0f, 100.0f, chest.Weight);
                chest.Show = readBool((key + "Show").c_str(), chest.Show);
                chest.Highlight = readBool((key + "Highlight").c_str(), chest.Highlight);
            }
            readFloat("ExpWeightLogbook", 0.0f, 100.0f, ExpWeightLogbook);
            if (const auto mods = ExpProfile::Value(content, "ExpRelicMods"); !mods.empty()) ExpRelicMods = ExpProfile::Numbers(mods);
            ExpWeightsKnown = content.find("\"ExpRuneWeights\"") != std::string::npos;
            readFloat("ExpWeightElite", 0.0f, 100.0f, ExpWeightElite);
            readFloat("ExpWeightMonster", 0.0f, 100.0f, ExpWeightMonster);
            readFloat("ExpWeightRelic", -100.0f, 100.0f, ExpWeightRelic);
            readFloat("ExpWeightOther", 0.0f, 100.0f, ExpWeightOther);
            auto readRunes = [&](const char* key, std::array<float, ExpPlan::kRuneCount>& dst) {
                const size_t pos = content.find(std::string("\"") + key + "\"");
                const size_t br = pos == std::string::npos ? pos : content.find('[', pos);
                if (br == std::string::npos) return;
                const char* p = content.c_str() + br + 1;
                for (float& weight : dst) {
                    char* end = nullptr;
                    const float v = std::strtof(p, &end);
                    if (end == p) return;
                    weight = std::clamp(v, -1.f, 100.f);
                    p = end;
                    while (*p == ' ' || *p == ',') ++p;
                }
            };
            readRunes("ExpRuneWeights", ExpRuneWeights);
            readRunes("ExpTransferWeights", ExpTransferWeights);
            readFloat("ExpMinDivPriority", 0.0f, 50.0f, ExpMinDivPriority);
            readFloat("MonsterDotRadius", 2.0f, 14.0f, MonsterDotRadius);
            readFloat("WispIconSize", 3.0f, 16.0f, WispIconSize);
            readFloat("StrongboxHudScale", 0.6f, 2.5f, StrongboxHudScale);
            readFloat("StrongboxHudAlpha", 0.05f, 1.0f, StrongboxHudAlpha);
            readFloat("StrongboxHudPosX", 0.0f, 7680.0f, StrongboxHudPosX);
            readFloat("StrongboxHudPosY", 0.0f, 4320.0f, StrongboxHudPosY);
            {
                float goal = static_cast<float>(TempleGoal);
                readFloat("TempleGoal", 0.0f, 3.0f, goal);
                TempleGoal = static_cast<int>(goal);
            }
            const auto readCount = [&](const char* name, float lowest, float highest, int& count) {
                float value = static_cast<float>(count);
                readFloat(name, lowest, highest, value);
                count = static_cast<int>(value);
            };
            readCount("TemplePoints", -1.0f, 200.0f, TemplePoints);
            readCount("TemplePointsTotal", 1.0f, 200.0f, TemplePointsTotal);
            readCount("TempleCalm", 0.0f, 100.0f, TempleCalm);
            readFloat("AtlasHudScale", 0.6f, 2.5f, AtlasHudScale);
            readFloat("AtlasHudPosX", 0.0f, 7680.0f, AtlasHudPosX);
            readFloat("AtlasHudPosY", 0.0f, 4320.0f, AtlasHudPosY);
            readFloat("TempleHudScale", 0.6f, 2.5f, TempleHudScale);
            readFloat("ManaWindowSeconds", 1.0f, 15.0f, ManaWindowSeconds);
            readFloat("ManaWindowScale", 0.8f, 5.0f, ManaWindowScale);
            readFloat("ManaWindowPosX", 0.f, 10000.f, ManaWindowPosX);
            readFloat("ManaWindowPosY", 0.f, 10000.f, ManaWindowPosY);
            readFloat("TempleHudPosX", 0.0f, 7680.0f, TempleHudPosX);
            readFloat("TempleHudPosY", 0.0f, 4320.0f, TempleHudPosY);

            auto readColor = [&](const char* key, ImVec4& dst) {
                const size_t pos = content.find(std::string("\"") + key + "\"");
                if (pos == std::string::npos) return;
                const size_t br = content.find('[', pos);
                if (br == std::string::npos) return;
                const char* p = content.c_str() + br + 1;
                char* end = nullptr;
                float v[4]{};
                for (int i = 0; i < 4; ++i) {
                    v[i] = std::strtof(p, &end);
                    if (end == p) return;
                    p = end;
                    while (*p == ' ' || *p == ',') ++p;
                }
                dst = ImVec4(std::clamp(v[0], 0.f, 1.f), std::clamp(v[1], 0.f, 1.f),
                             std::clamp(v[2], 0.f, 1.f), std::clamp(v[3], 0.f, 1.f));
            };
            readColor("NextZoneColor",     NextZoneColor);
            readColor("RequiredObjColor",  RequiredObjColor);
            readColor("OptionalSideColor", OptionalSideColor);
            readColor("CompletedColor",    CompletedColor);
            readColor("RitualColor",       RitualColor);
            readColor("AbyssColor",        AbyssColor);
            readColor("BreachColor",       BreachColor);
            readColor("ExpeditionColor",   ExpeditionColor);
            readColor("VaalTempleColor",   VaalTempleColor);
            readColor("StoneCircleColor",  StoneCircleColor);
            readColor("RareMonsterColor",  RareMonsterColor);
            readColor("UniqueMonsterColor",UniqueMonsterColor);
            readColor("MagicMonsterColor", MagicMonsterColor);
            readColor("WispWildColor", WispWildColor);
            readColor("WispPrimalColor", WispPrimalColor);
            readColor("WispVividColor", WispVividColor);
            readColor("WispSacredColor", WispSacredColor);
            readColor("WispBloodColor", WispBloodColor);
            readColor("WispOtherColor", WispOtherColor);
            readColor("WaypointColor",     WaypointColor);
            readColor("CheckpointColor",   CheckpointColor);
            readColor("TransitionColor",   TransitionColor);
            readColor("WalkableColor",     WalkableColor);
        }
    }
    LoadRules(directory);
}

inline void ZonePathSettings::WriteDefaultRules(const std::filesystem::path& path) const {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path);
    if (!out.is_open()) return;
    out << "[\n";
    out << "  { \"area\": \"G1_1\", \"kind\": \"room\", \"pattern\": \"*arena_*\", \"label\": \"Bloated Miller / Town\", \"category\": \"main\" },\n";
    out << "  { \"area\": \"G1_2\", \"kind\": \"room\", \"pattern\": \"*exit_woods*\", \"label\": \"Grelwood (Next)\", \"category\": \"next\" },\n";
    out << "  { \"area\": \"G1_2\", \"kind\": \"room\", \"pattern\": \"*mud_entrance*\", \"label\": \"Mud Burrow\", \"category\": \"optional\" },\n";
    out << "  { \"area\": \"G1_2\", \"kind\": \"room\", \"pattern\": \"*boss_hagwitch*\", \"label\": \"Beira (Boss)\", \"category\": \"main\" },\n";
    out << "  { \"area\": \"G1_2\", \"kind\": \"room\", \"pattern\": \"*campsite*\", \"label\": \"Mysterious Campsite\", \"category\": \"optional\" },\n";
    out << "  { \"area\": \"G1_4\", \"kind\": \"room\", \"pattern\": \"*tree_of_souls*\", \"label\": \"Una / Waypoint\", \"category\": \"main\" },\n";
    out << "  { \"area\": \"G1_4\", \"kind\": \"room\", \"pattern\": \"*grimtangle*\", \"label\": \"Grim Tangle (WP)\", \"category\": \"next\" },\n";
    out << "  { \"area\": \"G1_4\", \"kind\": \"room\", \"pattern\": \"*redvale*\", \"label\": \"Red Vale (Next)\", \"category\": \"next\" },\n";
    out << "  { \"area\": \"G1_4\", \"kind\": \"room\", \"pattern\": \"*bossman*\", \"label\": \"Brambleghast (Opt)\", \"category\": \"optional\" },\n";
    out << "  { \"area\": \"G1_4\", \"kind\": \"room\", \"pattern\": \"*witchhut*\", \"label\": \"Witch Hut (Opt)\", \"category\": \"optional\" },\n";
    out << "  { \"area\": \"G1_5\", \"kind\": \"room\", \"pattern\": \"*/Encounters/Encounter_*\", \"label\": \"Obelisk of Rust\", \"category\": \"main\" },\n";
    out << "  { \"area\": \"G1_11\", \"kind\": \"room\", \"pattern\": \"*Entrance_VillageRoad*\", \"label\": \"Ogham Farmlands (Next)\", \"category\": \"next\" },\n";
    out << "  { \"area\": \"G1_11\", \"kind\": \"room\", \"pattern\": \"*Entrance_Canopy*\", \"label\": \"Freythorn (WP)\", \"category\": \"next\" },\n";
    out << "  { \"area\": \"G1_11\", \"kind\": \"room\", \"pattern\": \"*Crowbell*\", \"label\": \"Crowbell (+2 Pts)\", \"category\": \"main\" },\n";
    out << "  { \"area\": \"G1_11\", \"kind\": \"room\", \"pattern\": \"*Ritual_*\", \"label\": \"Ritual (Skill Gem)\", \"category\": \"optional\" },\n";
    out << "  { \"area\": \"G1_13_2\", \"kind\": \"room\", \"pattern\": \"*blacksmith*\", \"label\": \"Renly's Smithy (Tools)\", \"category\": \"main\" },\n";
    out << "  { \"area\": \"G1_13_2\", \"kind\": \"room\", \"pattern\": \"*exit_manor*\", \"label\": \"Executioner / Manor Ramparts\", \"category\": \"next\" },\n";
    out << "  { \"area\": \"G1_14\", \"kind\": \"room\", \"pattern\": \"*/Unique/exit_*\", \"label\": \"Ogham Manor (Next)\", \"category\": \"next\" },\n";
    out << "  { \"area\": \"G1_14\", \"kind\": \"room\", \"pattern\": \"*/Unique/gallows_*\", \"label\": \"Gallows (Support Gem)\", \"category\": \"optional\" },\n";
    out << "  { \"area\": \"G1_15\", \"kind\": \"room\", \"pattern\": \"*stairs_down_1*\", \"label\": \"Floor 2 Stairs (Next)\", \"category\": \"next\" },\n";
    out << "  { \"area\": \"G1_15\", \"kind\": \"room\", \"pattern\": \"*chapel_*\", \"label\": \"Candlemass (+20 Life)\", \"category\": \"main\" },\n";
    out << "  { \"area\": \"G1_15\", \"kind\": \"room\", \"pattern\": \"*stairs_down_2*\", \"label\": \"Floor 3 Stairs (Next)\", \"category\": \"next\" },\n";
    out << "  { \"area\": \"G1_15\", \"kind\": \"room\", \"pattern\": \"*boss_entry*\", \"label\": \"Count Geonor (Boss)\", \"category\": \"main\" },\n";
    out << "  { \"area\": \"G2_1\", \"kind\": \"room\", \"pattern\": \"*landmark*\", \"label\": \"Raided Camp (T2 Support)\", \"category\": \"optional\" },\n";
    out << "  { \"area\": \"G2_1\", \"kind\": \"room\", \"pattern\": \"*Arena_*\", \"label\": \"Rathbreaker (Boss)\", \"category\": \"main\" },\n";
    out << "  { \"area\": \"G2_2\", \"kind\": \"room\", \"pattern\": \"*exit_outro*\", \"label\": \"Halani Gates (Next)\", \"category\": \"next\" },\n";
    out << "  { \"area\": \"G2_2\", \"kind\": \"room\", \"pattern\": \"*bossentrance*\", \"label\": \"Balbala (Optional)\", \"category\": \"optional\" },\n";
    out << "  { \"area\": \"G2_2\", \"kind\": \"room\", \"pattern\": \"*SpiderZone*\", \"label\": \"Bell Chest (Lv6 Skill)\", \"category\": \"optional\" },\n";
    out << "  { \"area\": \"G2_5_1\", \"kind\": \"room\", \"pattern\": \"*/Unique/exit.arm\", \"label\": \"The Bone Pits (Next)\", \"category\": \"next\" },\n";
    out << "  { \"area\": \"G2_5_1\", \"kind\": \"room\", \"pattern\": \"*Abyss_Entrance*\", \"label\": \"Lightless Passage (WP)\", \"category\": \"next\" },\n";
    out << "  { \"area\": \"G2_5_1\", \"kind\": \"room\", \"pattern\": \"*bonesouter_landmark*\", \"label\": \"Fossilized Memorial (T2 Support)\", \"category\": \"optional\" },\n";
    out << "  { \"area\": \"G2_5_2\", \"kind\": \"room\", \"pattern\": \"*/Unique/boss_*\", \"label\": \"Ekbab (Boss)\", \"category\": \"main\" },\n";
    out << "  { \"area\": \"G2_4_1\", \"kind\": \"room\", \"pattern\": \"*/Unique/exit_*\", \"label\": \"The Lost City (Next)\", \"category\": \"next\" },\n";
    out << "  { \"area\": \"G2_4_1\", \"kind\": \"room\", \"pattern\": \"*/Unique/miniboss*\", \"label\": \"Kabala (+2 Pts)\", \"category\": \"main\" },\n";
    out << "  { \"area\": \"G2_4_1\", \"kind\": \"room\", \"pattern\": \"*/Unique/subarea2_entrance*\", \"label\": \"Secret Amulet Stairs\", \"category\": \"optional\" },\n";
    out << "  { \"area\": \"*\", \"kind\": \"room\", \"pattern\": \"*exit*\", \"label\": \"Exit\" },\n";
    out << "  { \"area\": \"*\", \"kind\": \"room\", \"pattern\": \"*entrance*\", \"label\": \"Entrance\" },\n";
    out << "  { \"area\": \"*\", \"kind\": \"room\", \"pattern\": \"*boss*\", \"label\": \"Boss\" },\n";
    out << "  { \"area\": \"*\", \"kind\": \"room\", \"pattern\": \"*arena*\", \"label\": \"Arena\" },\n";
    out << "  { \"area\": \"*\", \"kind\": \"room\", \"pattern\": \"*waypoint*\", \"label\": \"Waypoint\" }\n";
    out << "]\n";
}

// Minimal JSON array-of-objects reader for config/targets.json.
// shortcut: flat string fields only; upgrade to nlohmann/json if nested schemas are added.
inline void ZonePathSettings::LoadRules(const std::filesystem::path& directory) {
    Rules.clear();
    const std::filesystem::path p = directory / "config" / "targets.json";
    if (!std::filesystem::exists(p)) {
        WriteDefaultRules(p);
    }
    std::ifstream in(p);
    if (!in.is_open()) return;
    const std::string text((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());

    auto extractField = [](const std::string& obj, const char* key) -> std::string {
        const std::string needle = std::string("\"") + key + "\"";
        size_t pos = obj.find(needle);
        if (pos == std::string::npos) return {};
        pos = obj.find(':', pos + needle.size());
        if (pos == std::string::npos) return {};
        pos = obj.find('"', pos + 1);
        if (pos == std::string::npos) return {};
        ++pos;
        std::string out;
        while (pos < obj.size() && obj[pos] != '"') {
            if (obj[pos] == '\\' && pos + 1 < obj.size()) {
                ++pos;
            }
            out.push_back(obj[pos++]);
        }
        return out;
    };

    size_t cur = 0;
    while (cur < text.size()) {
        const size_t open = text.find('{', cur);
        if (open == std::string::npos) break;
        const size_t close = text.find('}', open + 1);
        if (close == std::string::npos) break;
        const std::string obj = text.substr(open + 1, close - open - 1);
        TargetRule r;
        r.Area     = extractField(obj, "area");
        r.Kind     = extractField(obj, "kind");
        r.Pattern  = extractField(obj, "pattern");
        r.Label    = extractField(obj, "label");
        r.Category = extractField(obj, "category");
        if (r.Area.empty()) r.Area = "*";
        if (!r.Kind.empty() && !r.Pattern.empty()) {
            if (r.Label.empty()) r.Label = r.Pattern;
            Rules.push_back(std::move(r));
        }
        cur = close + 1;
    }
}
