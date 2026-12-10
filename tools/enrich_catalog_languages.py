#!/usr/bin/env python3
"""Enrich TorrentShopNX catalog JSON files with exact game languages from TitleDB.

Downloads regional TitleDB JSON files from blawar/titledb (cached locally),
maps each game's base Nintendo Switch Title ID (and any release IDs in the
`titles` field) to a canonical sorted language list, and writes a plain
comma-separated string field `"languages"` (e.g. "de,en,es,fr,it,ja,zh-Hans,zh-Hant").

IMPORTANT: `"languages"` is intentionally written as a string, NOT a JSON array,
so older TorrentShopNX SAX parsers (pre-2.21) do not terminate parsing on nested
arrays. Existing `"interface_lang"` values are left untouched.
"""

from __future__ import annotations

import argparse
import json
import sys
import urllib.request
from collections import Counter
from pathlib import Path
from typing import Dict, Iterable, List, Optional, Set, Tuple

TITLEDB_BASE_URL = "https://raw.githubusercontent.com/blawar/titledb/master/"
DEFAULT_TITLEDB_FILES = (
    "US.en.json",
    "GB.en.json",
    "HK.zh.json",
    "JP.ja.json",
    "KR.ko.json",
    "CN.zh.json",
)

KNOWN_LANG_ORDER = (
    "zh-Hans",
    "zh-Hant",
    "zh",
    "en",
    "ru",
    "ja",
    "ko",
    "es",
    "fr",
    "de",
    "it",
    "pt",
    "nl",
    "pl",
    "th",
    "ar",
    "hu",
    "uk",
)
LANG_ORDER_INDEX = {code: idx for idx, code in enumerate(KNOWN_LANG_ORDER)}


def normalize_base_app_id(raw_id: str) -> Optional[str]:
    if not raw_id:
        return None
    s = raw_id.strip().upper()
    if len(s) != 16:
        return None
    try:
        val = int(s, 16)
    except ValueError:
        return None
    if val == 0:
        return None
    return f"{val & ~0x1FFF:016X}"


def extract_game_app_ids(game: dict) -> List[str]:
    ids: List[str] = []
    seen: Set[str] = set()

    def add_id(raw: str) -> None:
        norm = normalize_base_app_id(raw)
        if norm and norm not in seen:
            seen.add(norm)
            ids.append(norm)

    tid = game.get("title_id")
    if isinstance(tid, str):
        add_id(tid)

    titles = game.get("titles")
    if isinstance(titles, str) and titles:
        for entry in titles.split(";"):
            app_part = entry.split(":", 1)[0]
            add_id(app_part)

    return ids


def normalize_titledb_languages(raw_langs: Iterable[str], source_name: str) -> Set[str]:
    out: Set[str] = set()
    zh_count = 0
    explicit_zh_script = False

    for raw in raw_langs:
        if not isinstance(raw, str):
            continue
        code = raw.strip()
        low = code.lower().replace("_", "-")
        if not low:
            continue
        if low in ("zh-hans", "zh-cn", "chs"):
            out.add("zh-Hans")
            explicit_zh_script = True
        elif low in ("zh-hant", "zh-tw", "zh-hk", "zh-mo", "cht"):
            out.add("zh-Hant")
            explicit_zh_script = True
        elif low in ("zh", "chi", "zho"):
            zh_count += 1
        elif low == "jp":
            out.add("ja")
        elif low == "ua":
            out.add("uk")
        elif low in ("pt-br", "pt_br"):
            out.add("pt")
        else:
            out.add(low)

    if zh_count >= 2:
        # TitleDB flattens both Chinese scripts to "zh"; 2+ entries indicate both CHS and CHT.
        out.add("zh-Hans")
        out.add("zh-Hant")
    elif zh_count == 1 and not explicit_zh_script:
        if source_name.upper().startswith("CN."):
            out.add("zh-Hans")
        else:
            out.add("zh")

    return out


def sort_language_codes(codes: Set[str]) -> List[str]:
    cleaned = set(codes)
    if "zh-Hans" in cleaned or "zh-Hant" in cleaned:
        cleaned.discard("zh")
    return sorted(cleaned, key=lambda c: (LANG_ORDER_INDEX.get(c, 999), c))


def fetch_titledb_file(filename: str, cache_dir: Path, refresh: bool = False) -> Path:
    cache_dir.mkdir(parents=True, exist_ok=True)
    target = cache_dir / filename
    if target.exists() and target.stat().st_size > 0 and not refresh:
        return target

    url = TITLEDB_BASE_URL + filename
    print(f"[titledb] downloading {url} -> {target}", file=sys.stderr)
    req = urllib.request.Request(url, headers={"User-Agent": "TorrentShopNX-TitleDB-Enricher/1.0"})
    tmp = target.with_suffix(".tmp")
    with urllib.request.urlopen(req, timeout=60) as resp:
        data = resp.read()
    tmp.write_bytes(data)
    tmp.replace(target)
    return target


def load_titledb_map(filenames: Iterable[str], cache_dir: Path, refresh: bool = False) -> Dict[str, Set[str]]:
    lang_map: Dict[str, Set[str]] = {}
    for fname in filenames:
        path = fetch_titledb_file(fname, cache_dir, refresh=refresh)
        with path.open("r", encoding="utf-8") as f:
            data = json.load(f)
        items = data.values() if isinstance(data, dict) else data
        for entry in items:
            if not isinstance(entry, dict):
                continue
            raw_id = entry.get("id")
            raw_langs = entry.get("languages")
            if not isinstance(raw_id, str) or not isinstance(raw_langs, list) or not raw_langs:
                continue
            app_id = normalize_base_app_id(raw_id)
            if not app_id:
                continue
            parsed = normalize_titledb_languages(raw_langs, fname)
            if not parsed:
                continue
            slot = lang_map.setdefault(app_id, set())
            slot.update(parsed)
    return lang_map


def unwrap_games_container(root) -> Tuple[List[dict], str]:
    if isinstance(root, list):
        return root, "array"
    if isinstance(root, dict):
        if isinstance(root.get("games"), list):
            return root["games"], "games"
        if isinstance(root.get("entries"), list):
            return root["entries"], "entries"
    raise ValueError("Unsupported catalog JSON structure: expected list or object with 'games'/'entries'")


def count_lang_markers(games: List[dict], field_keys: Tuple[str, ...]) -> Counter:
    counts: Counter = Counter()
    for g in games:
        blob = " ".join(str(g.get(k, "") or "") for k in field_keys).lower()
        if any(tok in blob for tok in ("zh-hans", "zh-hant", "zh", "chi", "chs", "cht", "zho", "кит", "中文", "简中", "繁中")):
            counts["chinese_any"] += 1
        if any(tok in blob for tok in ("zh-hans", "chs", "简体", "简中")):
            counts["zh_hans"] += 1
        if any(tok in blob for tok in ("zh-hant", "cht", "繁体", "繁體", "繁中")):
            counts["zh_hant"] += 1
        if any(tok in blob for tok in ("rus", "рус", "俄语", "russian")) or ",ru" in blob or blob.startswith("ru,") or blob == "ru":
            counts["russian"] += 1
        if any(tok in blob for tok in ("eng", "англ", "english")) or ",en" in blob or blob.startswith("en,") or blob == "en":
            counts["english"] += 1
        if any(tok in blob for tok in ("jpn", "jap", "яп", "japanese", "日语")) or ",ja" in blob or blob.startswith("ja,") or blob == "ja":
            counts["japanese"] += 1
        if any(tok in blob for tok in ("por", "португ", "portuguese")) or ",pt" in blob or blob.startswith("pt,") or blob == "pt":
            counts["portuguese"] += 1
        if any(tok in blob for tok in ("spa", "исп", "spanish")) or ",es" in blob or blob.startswith("es,") or blob == "es":
            counts["spanish"] += 1
        if any(tok in blob for tok in ("fra", "фран", "french")) or ",fr" in blob or blob.startswith("fr,") or blob == "fr":
            counts["french"] += 1
        if any(tok in blob for tok in ("ger", "deu", "нем", "german")) or ",de" in blob or blob.startswith("de,") or blob == "de":
            counts["german"] += 1
        if any(tok in blob for tok in ("ita", "итал", "italian")) or ",it" in blob or blob.startswith("it,") or blob == "it":
            counts["italian"] += 1
        if any(tok in blob for tok in ("kor", "корей", "korean")) or ",ko" in blob or blob.startswith("ko,") or blob == "ko":
            counts["korean"] += 1
    return counts


def enrich_catalog(catalog_path: Path, lang_map: Dict[str, Set[str]]) -> Tuple[object, dict]:
    with catalog_path.open("r", encoding="utf-8") as f:
        root = json.load(f)

    games, kind = unwrap_games_container(root)
    before = count_lang_markers(games, ("interface_lang", "voice_lang", "languages"))

    matched_games = 0
    updated_games = 0
    with_title_id = 0
    for g in games:
        if not isinstance(g, dict):
            continue
        app_ids = extract_game_app_ids(g)
        if app_ids:
            with_title_id += 1
        merged: Set[str] = set()
        for aid in app_ids:
            if aid in lang_map:
                merged.update(lang_map[aid])
        if merged:
            matched_games += 1
            new_val = ",".join(sort_language_codes(merged))
            if g.get("languages") != new_val:
                updated_games += 1
            # Keep "languages" at the end of the dict to preserve strict key ordering.
            g.pop("languages", None)
            g["languages"] = new_val

    after = count_lang_markers(games, ("interface_lang", "voice_lang", "languages"))
    stats = {
        "file": str(catalog_path),
        "kind": kind,
        "total_games": len(games),
        "with_title_id": with_title_id,
        "matched_titledb": matched_games,
        "updated_games": updated_games,
        "before": dict(before),
        "after": dict(after),
    }
    return root, stats


def main() -> int:
    parser = argparse.ArgumentParser(description="Enrich catalog JSON files with Switch TitleDB language metadata.")
    parser.add_argument("inputs", nargs="+", type=Path, help="Catalog JSON file(s) to process")
    parser.add_argument("-o", "--output", type=Path, default=None, help="Output file path (single input only)")
    parser.add_argument("--in-place", action="store_true", help="Overwrite input file(s) in place")
    parser.add_argument("--dry-run", action="store_true", help="Do not write any output files")
    parser.add_argument("--stats", action="store_true", help="Print before/after language coverage statistics")
    parser.add_argument("--refresh", action="store_true", help="Force re-download of cached TitleDB JSON files")
    parser.add_argument(
        "--cache-dir",
        type=Path,
        default=Path(".titledb_cache"),
        help="Directory for cached TitleDB JSON files (default: .titledb_cache)",
    )
    parser.add_argument(
        "--sources",
        nargs="+",
        default=list(DEFAULT_TITLEDB_FILES),
        help="TitleDB JSON filenames from blawar/titledb",
    )
    parser.add_argument(
        "--indent",
        type=int,
        default=4,
        help="JSON indentation spaces (default: 4; <= 0 for compact single-line output)",
    )
    args = parser.parse_args()

    if args.output and len(args.inputs) != 1:
        parser.error("--output can only be used with a single input file")
    if not args.dry_run and not args.output and not args.in_place:
        parser.error("Specify --in-place, --output <path>, or --dry-run")

    lang_map = load_titledb_map(args.sources, args.cache_dir, refresh=args.refresh)
    print(f"[titledb] indexed {len(lang_map)} unique base app IDs", file=sys.stderr)

    for idx, inp in enumerate(args.inputs):
        root, stats = enrich_catalog(inp, lang_map)
        if args.stats or args.dry_run:
            print(
                f"=== {stats['file']} ({stats['total_games']} games, "
                f"{stats['with_title_id']} with title_id, "
                f"{stats['matched_titledb']} matched TitleDB, "
                f"{stats['updated_games']} updated) ==="
            )
            keys = sorted(set(stats["before"].keys()) | set(stats["after"].keys()))
            for k in keys:
                print(f"  {k:12s}: {stats['before'].get(k, 0):5d} -> {stats['after'].get(k, 0):5d}")

        if not args.dry_run:
            out_path = args.output if (args.output and idx == 0) else inp
            tmp_path = out_path.with_suffix(out_path.suffix + ".tmp")
            with tmp_path.open("w", encoding="utf-8") as f:
                if args.indent > 0:
                    json.dump(root, f, ensure_ascii=False, indent=args.indent)
                else:
                    json.dump(root, f, ensure_ascii=False, separators=(",", ":"))
            tmp_path.replace(out_path)
            print(f"[written] {out_path}", file=sys.stderr)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
