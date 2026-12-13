// File: Plugins/AntiGatekeep/src/ExpeditionPlanner.h
//
// Lightweight Expedition explosive-chain route solver for AntiGatekeep (SDK v6).
// Uses only official SDK entities + Runeshape rewards + optional Radar rune weights.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace ExpPlan {

struct Node {
    float       GridX       = 0.f;
    float       GridY       = 0.f;
    float       TerrainZ    = 0.f;
    float       Score       = 0.f;
    bool        IsRuneshape = false;
    bool        IsChest     = false;
    uint64_t    EntityId    = 0;
    std::string Label;
};

struct Bomb {
    float       GridX         = 0.f;
    float       GridY         = 0.f;
    float       TerrainZ      = 0.f;
    float       Gain          = 0.f;
    int         HitCount      = 0;
    bool        HitsRuneshape = false;
    std::string TopLabel;
};

struct Config {
    int   Charges     = 5;
    float PlaceDist   = 115.f;
    float BlastRadius = 85.f;
};

struct Result {
    bool              HasDetonator = false;
    float             DetGridX     = 0.f;
    float             DetGridY     = 0.f;
    float             DetTerrainZ  = 0.f;
    float             DetWorldX    = 0.f;
    float             DetWorldY    = 0.f;
    float             DetWorldZ    = 0.f;
    float             GridToWorld  = 250.f / 23.f;
    float             TotalScore   = 0.f;
    std::vector<Bomb> Bombs;
};

// Reads optional RuneshapeRuneWeights from <HostRoot>/Configs/radar/config.json.
// Returns empty map if missing or unreadable.
inline std::unordered_map<std::string, float> LoadRadarRuneWeights(const std::filesystem::path& pluginDir) {
    std::unordered_map<std::string, float> weights;
    const std::filesystem::path cfgPath = pluginDir.parent_path().parent_path() / "Configs" / "radar" / "config.json";
    std::error_code ec;
    if (!std::filesystem::exists(cfgPath, ec)) return weights;
    std::ifstream in(cfgPath);
    if (!in.is_open()) return weights;
    const std::string content((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
    const size_t keyPos = content.find("\"RuneshapeRuneWeights\"");
    if (keyPos == std::string::npos) return weights;
    const size_t openBr = content.find('{', keyPos);
    if (openBr == std::string::npos) return weights;
    const size_t closeBr = content.find('}', openBr);
    if (closeBr == std::string::npos) return weights;

    size_t i = openBr + 1;
    while (i < closeBr) {
        const size_t q1 = content.find('"', i);
        if (q1 == std::string::npos || q1 >= closeBr) break;
        const size_t q2 = content.find('"', q1 + 1);
        if (q2 == std::string::npos || q2 >= closeBr) break;
        const std::string rune = content.substr(q1 + 1, q2 - q1 - 1);
        const size_t colon = content.find(':', q2 + 1);
        if (colon == std::string::npos || colon >= closeBr) break;
        char* endPtr = nullptr;
        const float val = std::strtof(content.c_str() + colon + 1, &endPtr);
        if (endPtr && endPtr != content.c_str() + colon + 1) {
            weights[rune] = val;
            i = static_cast<size_t>(endPtr - content.c_str());
        } else {
            i = colon + 1;
        }
    }
    return weights;
}

inline Result SolveChain(float detX, float detY, float detZ,
                         float detWX, float detWY, float detWZ,
                         const std::vector<Node>& nodes,
                         const Config& cfg) {
    Result res;
    res.HasDetonator = true;
    res.DetGridX     = detX;
    res.DetGridY     = detY;
    res.DetTerrainZ  = detZ;
    res.DetWorldX    = detWX;
    res.DetWorldY    = detWY;
    res.DetWorldZ    = detWZ;
    if (detX > 1.f && detWX > 1.f) {
        res.GridToWorld = detWX / detX;
    }

    const int charges = std::clamp(cfg.Charges, 1, 20);
    const float placeDist   = (std::max)(20.f, cfg.PlaceDist);
    const float blastRadius = (std::max)(15.f, cfg.BlastRadius);
    const float placeSq     = placeDist * placeDist;
    const float blastSq     = blastRadius * blastRadius;
    const float lookSq      = (placeDist + blastRadius) * (placeDist + blastRadius);

    if (nodes.empty()) return res;

    std::vector<bool> hit(nodes.size(), false);
    float curX = detX;
    float curY = detY;
    float curZ = detZ;

    struct Cand {
        float x = 0.f;
        float y = 0.f;
        float z = 0.f;
    };

    std::vector<Cand> cands;
    cands.reserve(128);

    for (int step = 0; step < charges; ++step) {
        cands.clear();

        // Collect all unhit nodes reachable within placeDist + blastRadius.
        std::vector<size_t> nearIdx;
        size_t bestFarIdx = SIZE_MAX;
        float  bestFarScore = -1.f;

        for (size_t i = 0; i < nodes.size(); ++i) {
            if (hit[i] || nodes[i].Score <= 0.f) continue;
            const float dx = nodes[i].GridX - curX;
            const float dy = nodes[i].GridY - curY;
            const float d2 = dx * dx + dy * dy;
            if (d2 <= placeSq) {
                nearIdx.push_back(i);
                cands.push_back({ nodes[i].GridX, nodes[i].GridY, nodes[i].TerrainZ });
            } else if (d2 <= lookSq) {
                // Clamp onto the placement circle edge toward this node so blastRadius can catch it.
                const float d = std::sqrt(d2);
                const float scale = (placeDist * 0.96f) / d;
                cands.push_back({ curX + dx * scale, curY + dy * scale, nodes[i].TerrainZ });
            }
            if (nodes[i].Score > bestFarScore) {
                bestFarScore = nodes[i].Score;
                bestFarIdx   = i;
            }
        }

        // Pairwise midpoints of nearby nodes so 1 bomb can catch clustered Runeshapes/chests.
        const size_t maxPairs = (std::min)(nearIdx.size(), static_cast<size_t>(18));
        for (size_t a = 0; a < maxPairs; ++a) {
            const auto& na = nodes[nearIdx[a]];
            for (size_t b = a + 1; b < maxPairs; ++b) {
                const auto& nb = nodes[nearIdx[b]];
                const float dx = na.GridX - nb.GridX;
                const float dy = na.GridY - nb.GridY;
                if (dx * dx + dy * dy <= 4.f * blastSq) {
                    const float mx = 0.5f * (na.GridX + nb.GridX);
                    const float my = 0.5f * (na.GridY + nb.GridY);
                    const float cdx = mx - curX;
                    const float cdy = my - curY;
                    if (cdx * cdx + cdy * cdy <= placeSq) {
                        cands.push_back({ mx, my, 0.5f * (na.TerrainZ + nb.TerrainZ) });
                    }
                }
            }
        }

        // Always add a bridge step toward the highest-value remaining node so the chain can reach distant Runeshapes.
        if (bestFarIdx != SIZE_MAX) {
            const auto& farN = nodes[bestFarIdx];
            const float dx = farN.GridX - curX;
            const float dy = farN.GridY - curY;
            const float d  = std::sqrt(dx * dx + dy * dy);
            if (d > placeDist) {
                const float scale = (placeDist * 0.96f) / d;
                cands.push_back({ curX + dx * scale, curY + dy * scale, farN.TerrainZ });
            }
        }

        if (cands.empty()) break;

        float bestEval = -1.f;
        size_t bestCandIdx = 0;
        float bestImmediateGain = 0.f;
        int   bestHitCount = 0;
        bool  bestHitsRs = false;
        std::string bestTopLabel;

        for (size_t c = 0; c < cands.size(); ++c) {
            const auto& cand = cands[c];
            float gain = 0.f;
            int hits = 0;
            bool hitsRs = false;
            float topNodeScore = -1.f;
            std::string topLbl;
            float nextBest = 0.f;

            for (size_t i = 0; i < nodes.size(); ++i) {
                if (hit[i] || nodes[i].Score <= 0.f) continue;
                const float dx = nodes[i].GridX - cand.x;
                const float dy = nodes[i].GridY - cand.y;
                const float d2 = dx * dx + dy * dy;
                if (d2 <= blastSq) {
                    gain += nodes[i].Score;
                    ++hits;
                    if (nodes[i].IsRuneshape) hitsRs = true;
                    if (nodes[i].Score > topNodeScore) {
                        topNodeScore = nodes[i].Score;
                        topLbl = nodes[i].Label;
                    }
                } else if (step + 1 < charges && d2 <= lookSq) {
                    if (nodes[i].Score > nextBest) nextBest = nodes[i].Score;
                }
            }

            // Lookahead pulls chain toward high-value Runeshapes 1 hop ahead.
            const float eval = gain + 0.30f * nextBest;
            if (eval > bestEval) {
                bestEval          = eval;
                bestCandIdx       = c;
                bestImmediateGain = gain;
                bestHitCount      = hits;
                bestHitsRs        = hitsRs;
                bestTopLabel      = std::move(topLbl);
            }
        }

        if (bestEval <= 0.f) break;

        const auto& chosen = cands[bestCandIdx];
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (hit[i]) continue;
            const float dx = nodes[i].GridX - chosen.x;
            const float dy = nodes[i].GridY - chosen.y;
            if (dx * dx + dy * dy <= blastSq) {
                hit[i] = true;
            }
        }

        Bomb b;
        b.GridX         = chosen.x;
        b.GridY         = chosen.y;
        b.TerrainZ      = chosen.z;
        b.Gain          = bestImmediateGain;
        b.HitCount      = bestHitCount;
        b.HitsRuneshape = bestHitsRs;
        b.TopLabel      = std::move(bestTopLabel);
        res.TotalScore += bestImmediateGain;
        res.Bombs.push_back(std::move(b));

        curX = chosen.x;
        curY = chosen.y;
        curZ = chosen.z;
    }

    return res;
}

} // namespace ExpPlan
