"""Fetch and parse Acts 1-4 from domistae/poe2-leveling + RePoE2 WorldAreas IDs
into Plugins/ZonePathRadar/resources/leveling_guide.tsv.

TSV columns (7 columns, no tabs/newlines inside fields):
    act\tarea_ids\tzone\tstep_id\toptional\treward\ttext
"""
from __future__ import annotations

import html
import json
import pathlib
import re
import urllib.request

BASE = "https://raw.githubusercontent.com/domistae/poe2-leveling/HEAD/"
REPOE_WORLD_AREAS = "https://repoe-fork.github.io/poe2/world_areas.min.json"
ACTS = [
    (1, "poe2_act1_guide.html"),
    (2, "poe2_act2_guide.html"),
    (3, "poe2_act3_guide.html"),
    (4, "poe2_act4_guide.html"),
]

TAG_RE = re.compile(r"<[^>]+>")
WS_RE = re.compile(r"\s+")


def clean_text(raw: str) -> str:
    txt = TAG_RE.sub("", raw)
    txt = html.unescape(txt)
    txt = txt.replace("\u2192", "->").replace("\u2013", "-").replace("\u2014", "-").replace("\u2019", "'")
    txt = txt.replace("\t", " ").replace("\r", " ").replace("\n", " ")
    return WS_RE.sub(" ", txt).strip()


def norm_name(raw: str) -> str:
    s = "".join(c.lower() if c.isalnum() or c == " " else " " for c in raw)
    s = WS_RE.sub(" ", s).strip()
    if s.startswith("the "):
        s = s[4:]
    return s


def load_world_area_map() -> tuple[dict[tuple[int, str], list[str]], dict[str, list[str]]]:
    req = urllib.request.Request(REPOE_WORLD_AREAS, headers={"User-Agent": "ZonePathRadar-Sync"})
    with urllib.request.urlopen(req, timeout=30) as resp:
        data = json.loads(resp.read().decode("utf-8", errors="replace"))

    by_act_name: dict[tuple[int, str], list[str]] = {}
    by_name: dict[str, list[str]] = {}
    for area_id, info in data.items():
        if not isinstance(info, dict):
            continue
        name = info.get("name", "")
        if not name:
            continue
        # Campaign Acts 1-4 IDs start with G1_..G4_ or C_G1_..C_G4_
        m = re.match(r"^(?:C_)?G([1-4])_", area_id)
        if not m:
            continue
        act = int(m.group(1))
        nn = norm_name(name)
        by_act_name.setdefault((act, nn), []).append(area_id)
        by_name.setdefault(nn, []).append(area_id)
    return by_act_name, by_name


def parse_act(act_num: int, doc: str) -> list[tuple[int, str, str, int, str, str]]:
    rows: list[tuple[int, str, str, int, str, str]] = []
    token_re = re.compile(
        r'<div\s+class="zone-header"[^>]*>(.*?)</div>'
        r'|<div\s+class="step"[^>]*data-step="([^"]+)"[^>]*>.*?<div\s+class="step-content"[^>]*>(.*?)</div>\s*</div>',
        re.DOTALL,
    )
    current_zone = ""
    for m in token_re.finditer(doc):
        if m.group(1) is not None:
            z_raw = re.sub(r'<span\s+class="(?:lvl|wp)[^"]*"[^>]*>.*?</span>', "", m.group(1), flags=re.DOTALL)
            current_zone = clean_text(z_raw)
        else:
            step_num = m.group(2).strip()
            content = m.group(3)
            if not current_zone:
                continue
            optional = 1 if 'class="skip"' in content else 0
            rewards = [clean_text(r) for r in re.findall(r'<span\s+class="reward-tag[^"]*"[^>]*>(.*?)</span>', content, re.DOTALL)]
            reward_str = ", ".join(r for r in rewards if r)
            body = re.sub(r'<span\s+class="reward-tag[^"]*"[^>]*>.*?</span>', "", content, flags=re.DOTALL)
            body = re.sub(r'<span\s+class="skip"[^>]*>.*?</span>', "", body, flags=re.DOTALL)
            text = clean_text(body)
            if not text:
                continue
            step_id = f"A{act_num}_{step_num}"
            rows.append((act_num, current_zone, step_id, optional, reward_str, text))
    return rows


def resolve_ids(act_num: int, zone: str, by_act_name: dict[tuple[int, str], list[str]], by_name: dict[str, list[str]]) -> list[str]:
    nn = norm_name(zone)
    ids = by_act_name.get((act_num, nn)) or by_name.get(nn)
    if ids:
        return sorted(set(ids))
    # Try stripping parenthetical suffixes like "Clearfell Encampment (Return)"
    stripped = norm_name(re.sub(r"\([^)]*\)", "", zone))
    ids = by_act_name.get((act_num, stripped)) or by_name.get(stripped)
    if ids:
        return sorted(set(ids))
    # Substring fallback within the same act
    matches: list[str] = []
    for (a, k), v in by_act_name.items():
        if a == act_num and len(k) >= 4 and (k in stripped or stripped in k):
            matches.extend(v)
    return sorted(set(matches))


def main() -> None:
    by_act_name, by_name = load_world_area_map()
    out_path = pathlib.Path(__file__).resolve().parent.parent / "Plugins" / "ZonePathRadar" / "resources" / "leveling_guide.tsv"
    out_path.parent.mkdir(parents=True, exist_ok=True)
    all_rows: list[tuple[int, str, str, str, int, str, str]] = []
    unmatched: set[tuple[int, str]] = set()

    for act_num, filename in ACTS:
        req = urllib.request.Request(BASE + filename, headers={"User-Agent": "ZonePathRadar-Sync"})
        with urllib.request.urlopen(req, timeout=20) as resp:
            doc = resp.read().decode("utf-8", errors="replace")
        rows = parse_act(act_num, doc)
        for act, zone, step_id, opt, reward, text in rows:
            ids = resolve_ids(act, zone, by_act_name, by_name)
            if not ids:
                unmatched.add((act, zone))
            all_rows.append((act, "|".join(ids), zone, step_id, opt, reward, text))
        print(f"Act {act_num}: {len(rows)} steps across {len({r[1] for r in rows})} zones")

    with out_path.open("w", encoding="utf-8", newline="\n") as f:
        for act, area_ids, zone, step_id, opt, reward, text in all_rows:
            f.write(f"{act}\t{area_ids}\t{zone}\t{step_id}\t{opt}\t{reward}\t{text}\n")
    print(f"Wrote {len(all_rows)} steps to {out_path}")
    if unmatched:
        print(f"Unmatched zones ({len(unmatched)}):")
        for act, z in sorted(unmatched):
            print(f"  Act {act}: {z}")
    else:
        print("100% of zones matched to WorldArea IDs!")


if __name__ == "__main__":
    main()
