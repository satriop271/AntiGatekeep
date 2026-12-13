"""Fetch and convert Lailloken/Exile-UI's PoE2 Acts 1-4 speedrun guide into
Plugins/ZonePathRadar/resources/leveling_guide.tsv.

TSV columns (7 columns, matching LevelingGuide.h):
    act\tarea_ids\tzone\tstep_id\toptional\treward\ttext
"""
from __future__ import annotations

import json
import pathlib
import re
import urllib.request

EXILEUI_GUIDE = "https://raw.githubusercontent.com/Lailloken/Exile-UI/HEAD/data/english/%5Bleveltracker%5D%20default%20guide%202.json"
EXILEUI_AREAS = "https://raw.githubusercontent.com/Lailloken/Exile-UI/HEAD/data/english/%5Bleveltracker%5D%20areas%202.json"
REPOE_WORLD_AREAS = "https://repoe-fork.github.io/poe2/world_areas.min.json"

IMG_LABELS = {
    "waypoint": "[WP]",
    "checkpoint": "[CP]",
    "portal": "[TP]",
    "quest_2": "[Quest]",
    "quest": "[Quest]",
    "skill": "Skill Gem",
    "skill2": "Skill Gem",
    "support": "Support Gem",
    "support2": "Support Gem",
    "spirit": "Spirit Gem",
    "exa": "Exalted",
    "rune": "Rune",
    "jeweller": "Jeweller's Orb",
    "artificer": "Artificer's Orb",
    "ring": "Ring",
    "amulet": "Amulet",
    "in-out2": "Enter/WP",
    "in-out": "Enter/WP",
}

AREA_RE = re.compile(r"areaid([a-z0-9_]+)", re.IGNORECASE)


def fetch_json(url: str):
    req = urllib.request.Request(url, headers={"User-Agent": "ZonePathRadar-Sync"})
    with urllib.request.urlopen(req, timeout=30) as resp:
        return json.loads(resp.read().decode("utf-8", errors="replace"))


def title_case_zone(name: str) -> str:
    return " ".join(w.capitalize() for w in name.split())


def format_line(raw: str, area_names: dict[str, str]) -> tuple[bool, str, str]:
    """Returns (is_optional, reward, clean_text)."""
    s = raw.strip()
    if not s:
        return False, "", ""

    # Skip pure meta info lines from Act 1 town intro.
    lower = s.lower()
    if lower.startswith("(color:red)info:") or lower.startswith("how to:") or "1.0_may_have_different" in lower or "setting turns them on/off" in lower:
        return False, "", ""

    optional = ("optional:" in lower) or ("leaguestart:" in lower)

    # Extract reward hints from (img:...) tags before cleaning.
    rewards: list[str] = []
    for tag in re.findall(r"\(img:([^)]+)\)", s):
        if tag in ("skill", "skill2", "support", "support2", "spirit", "exa", "rune", "jeweller", "artificer"):
            lbl = IMG_LABELS.get(tag, tag)
            if lbl not in rewards:
                rewards.append(lbl)

    # Drop trailing ";; zone display name" suffix (Exile-UI annotation for areaid).
    if ";;" in s:
        s = s.split(";;", 1)[0].strip()

    # Replace areaidXXXX with readable zone name.
    def repl_area(m: re.Match) -> str:
        aid = m.group(1).lower()
        return title_case_zone(area_names.get(aid, aid.upper()))

    s = AREA_RE.sub(repl_area, s)

    # Replace (img:...) with short readable labels.
    def repl_img(m: re.Match) -> str:
        key = m.group(1).strip().lower()
        return IMG_LABELS.get(key, f"[{key}]")

    s = re.sub(r"\(img:([^)]+)\)", repl_img, s)

    # Strip (color:...), (hint), (quest:...) wrappers while keeping inner text.
    s = re.sub(r"\(color:[^)]+\)", "", s)
    s = re.sub(r"\(hint\)_*", "  -> ", s)
    s = re.sub(r"\(quest:([^)]+)\)", r"\1", s)
    s = re.sub(r"\boptional:\s*", "", s, flags=re.IGNORECASE)
    s = re.sub(r"\bleaguestart:\s*", "[LS] ", s, flags=re.IGNORECASE)
    s = re.sub(r"\barena:([a-z0-9_]+)", r"Boss: \1", s, flags=re.IGNORECASE)
    s = s.replace("_", " ").replace("||", "|").replace("\t", " ").replace("\r", " ").replace("\n", " ")
    s = re.sub(r"\s+", " ", s).strip()
    if s.startswith("-> "):
        s = "Tip: " + s[3:]

    return optional, ", ".join(rewards), s


def main() -> None:
    guide = fetch_json(EXILEUI_GUIDE)
    areas_raw = fetch_json(EXILEUI_AREAS)
    repoe = fetch_json(REPOE_WORLD_AREAS)

    # Exact PoE2 casing map from RePoE2: lowercase id -> exact id (e.g. g1_2 -> G1_2, g1_town -> G1_town)
    exact_id: dict[str, str] = {}
    for k in repoe.keys():
        exact_id[k.lower()] = k

    area_names: dict[str, str] = {}
    act_first_area: dict[int, str] = {}
    for act_idx, act_list in enumerate(areas_raw[:4], start=1):
        for entry in act_list:
            aid = entry.get("id", "").lower()
            name = entry.get("name", "")
            if aid:
                area_names[aid] = name
                if act_idx not in act_first_area:
                    act_first_area[act_idx] = aid

    out_rows: list[tuple[int, str, str, str, int, str, str]] = []
    step_counter = 0

    # Only Acts 1-4 (indices 0..3; skip Interludes).
    for act_num, act_pages in enumerate(guide[:4], start=1):
        cur_aid = act_first_area.get(act_num, f"g{act_num}_1")
        page_count = 0
        for page in act_pages:
            # Determine next page's areaId from the last line containing areaid...
            next_aid = cur_aid
            for raw_line in reversed(page):
                found = AREA_RE.findall(raw_line)
                if found:
                    next_aid = found[-1].lower()
                    break

            poe_id = exact_id.get(cur_aid, cur_aid[0].upper() + cur_aid[1:])
            # Include Cruel variant C_<id> if present in RePoE2.
            ids = [poe_id]
            cruel_key = f"c_{cur_aid}"
            if cruel_key in exact_id:
                ids.append(exact_id[cruel_key])

            zone_name = title_case_zone(area_names.get(cur_aid, poe_id))
            page_steps = []
            for raw_line in page:
                opt, reward, text = format_line(raw_line, area_names)
                if not text:
                    continue
                step_counter += 1
                page_steps.append((act_num, "|".join(ids), zone_name, f"E{act_num}_{step_counter}", 1 if opt else 0, reward, text))

            if page_steps:
                out_rows.extend(page_steps)
                page_count += 1
            cur_aid = next_aid
        print(f"Act {act_num}: {page_count} zone visits parsed")

    out_path = pathlib.Path(__file__).resolve().parent.parent / "Plugins" / "ZonePathRadar" / "resources" / "leveling_guide.tsv"
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with out_path.open("w", encoding="utf-8", newline="\n") as f:
        for act, area_ids, zone, step_id, opt, reward, text in out_rows:
            f.write(f"{act}\t{area_ids}\t{zone}\t{step_id}\t{opt}\t{reward}\t{text}\n")
    print(f"Wrote {len(out_rows)} steps to {out_path}")


if __name__ == "__main__":
    main()
