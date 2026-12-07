"""Fetch and parse Acts 1-4 from domistae/poe2-leveling into resources/leveling_guide.tsv.

TSV columns (no tabs/newlines inside fields):
    act\tzone\tstep_id\toptional\treward\ttext
"""
from __future__ import annotations

import html
import pathlib
import re
import urllib.request

BASE = "https://raw.githubusercontent.com/domistae/poe2-leveling/HEAD/"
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


def parse_act(act_num: int, doc: str) -> list[tuple[int, str, str, int, str, str]]:
    rows: list[tuple[int, str, str, int, str, str]] = []
    # Match either a zone-header div or a step div in document order.
    token_re = re.compile(
        r'<div\s+class="zone-header"[^>]*>(.*?)</div>'
        r'|<div\s+class="step"[^>]*data-step="([^"]+)"[^>]*>.*?<div\s+class="step-content"[^>]*>(.*?)</div>\s*</div>',
        re.DOTALL,
    )
    current_zone = ""
    for m in token_re.finditer(doc):
        if m.group(1) is not None:
            # Strip trailing <span class="lvl">...</span> and <span class="wp...">...</span>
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
            # Remove reward-tag and skip spans from main text to avoid duplication.
            body = re.sub(r'<span\s+class="reward-tag[^"]*"[^>]*>.*?</span>', "", content, flags=re.DOTALL)
            body = re.sub(r'<span\s+class="skip"[^>]*>.*?</span>', "", body, flags=re.DOTALL)
            text = clean_text(body)
            if not text:
                continue
            step_id = f"A{act_num}_{step_num}"
            rows.append((act_num, current_zone, step_id, optional, reward_str, text))
    return rows


def main() -> None:
    out_path = pathlib.Path(__file__).resolve().parent.parent / "Plugins" / "ZonePathRadar" / "resources" / "leveling_guide.tsv"
    out_path.parent.mkdir(parents=True, exist_ok=True)
    all_rows: list[tuple[int, str, str, int, str, str]] = []
    for act_num, filename in ACTS:
        req = urllib.request.Request(BASE + filename, headers={"User-Agent": "ZonePathRadar-Sync"})
        with urllib.request.urlopen(req, timeout=20) as resp:
            doc = resp.read().decode("utf-8", errors="replace")
        rows = parse_act(act_num, doc)
        print(f"Act {act_num}: {len(rows)} steps across {len({r[1] for r in rows})} zones")
        all_rows.extend(rows)

    with out_path.open("w", encoding="utf-8", newline="\n") as f:
        for act_num, zone, step_id, opt, reward, text in all_rows:
            f.write(f"{act_num}\t{zone}\t{step_id}\t{opt}\t{reward}\t{text}\n")
    print(f"Wrote {len(all_rows)} total steps to {out_path}")


if __name__ == "__main__":
    main()
