#!/usr/bin/env python3
"""Fetch file trees for live Rutracker romset topics via `viewtorrent.php`.

Designed to run inside `/root/console-games-bot` (uses `core.network.fetch_url`
with the authenticated Rutracker cookies/session from `.env`). Safely caches
each `<out_dir>/<console>/<topic_id>.json` so re-runs only fetch new romsets.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
import time
from pathlib import Path
from typing import Any, Dict, List, Optional

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from noise_filter import is_compilation_release, is_noise_release

DEFAULT_CONSOLES = ("nes", "snes", "n64", "gbc", "gba", "sega_ms", "sega_gg", "sega_md", "sega_32x")

_SKIP_ROMSET_KEYWORDS = (
    "саундтрек",
    "soundtrack",
    "ost ",
    "музыка",
    "журнал",
    "видео",
    "обложк",
    "мануал",
    "manual",
    "artwork",
    "boxart",
    "cheats",
    "чит",
    "коды ",
    "game genie",
    "энциклопед",
    "антология",
    "anthology",
    "эмулятор",
    "emulators pack",
    "bios",
    "nongood",
)

_FOREIGN_CONSOLE_EXCLUDE: Dict[str, tuple[str, ...]] = {
    "nes": ("super nintendo", "goodsnes", "nongoodsnes", "super famicom", "mega drive", "game boy", "nintendo 64"),
    "snes": ("goodnes", "nongoodnes", "goodgen", "famicom / dendy", "dendy"),
    "n64": ("goodnes", "goodsnes", "goodgen"),
    "gbc": ("game boy advance", "goodgba", "super nintendo"),
    "gba": ("game boy color", "super nintendo"),
    "sega_ms": ("mega drive", "genesis", "game gear"),
    "sega_gg": ("mega drive", "genesis", "master system"),
    "sega_md": ("master system", "game gear"),
    "sega_32x": (),
}


def parse_viewtorrent_html(html: str) -> List[Dict[str, Any]]:
    """Parse Rutracker `viewtorrent.php` `<ul class="ftree">` into flat `{path, size}` items."""
    from bs4 import BeautifulSoup

    soup = BeautifulSoup(html, "html.parser")
    root_ul = soup.select_one("ul.ftree")
    if not root_ul:
        return []

    files: List[Dict[str, Any]] = []

    def walk(ul_tag: Any, prefix: List[str]) -> None:
        for li in ul_tag.find_all("li", recursive=False):
            classes = li.get("class") or []
            div = li.find("div", recursive=False)
            name = ""
            size_val = 0
            if div:
                b_tag = div.find("b")
                i_tag = div.find("i")
                if b_tag:
                    name = b_tag.get_text(strip=True)
                if i_tag:
                    size_txt = re.sub(r"[^\d]", "", i_tag.get_text(strip=True))
                    if size_txt:
                        size_val = int(size_txt)

            clean_name = name[2:] if (prefix == [] and name.startswith("./")) else name
            if "dir" in classes:
                next_prefix = prefix + ([clean_name] if clean_name and clean_name != "." else [])
                child_ul = li.find("ul", recursive=False)
                if child_ul:
                    walk(child_ul, next_prefix)
            else:
                if clean_name:
                    rel_path = "/".join(prefix + [clean_name]) if prefix else clean_name
                    files.append({"path": rel_path, "size": size_val})

    walk(root_ul, [])
    return files


def _load_stats_seeds(stats_file: Optional[Path]) -> Dict[str, int]:
    seeds: Dict[str, int] = {}
    if not stats_file or not stats_file.exists():
        return seeds
    try:
        raw = json.loads(stats_file.read_text(encoding="utf-8"))
        if isinstance(raw, dict):
            for tid, info in raw.items():
                if isinstance(info, dict):
                    try:
                        seeds[str(tid)] = int(info.get("seeds") or 0)
                    except (TypeError, ValueError):
                        pass
    except (OSError, json.JSONDecodeError):
        pass
    return seeds


def _romset_priority(entry: Dict[str, Any], seeds: int) -> tuple[int, int]:
    title_l = str(entry.get("title") or "").lower()
    lang_l = str(entry.get("interface_lang") or "").lower()
    is_ru = 1 if ("рус" in title_l or "rus" in title_l or "рус" in lang_l or "dendy" in title_l) else 0
    is_nointro = 1 if any(k in title_l for k in ("no-intro", "good", "romset", "ромсет", "fullset")) else 0
    return (is_ru * 2 + is_nointro, seeds)


def select_romset_candidates(
    console_id: str,
    games: List[Dict[str, Any]],
    seeds_map: Dict[str, int],
    max_per_console: int,
) -> List[Dict[str, Any]]:
    candidates: List[tuple[tuple[int, int], Dict[str, Any]]] = []
    for g in games:
        if is_noise_release(g) or not is_compilation_release(g):
            continue
        tid = str(g.get("topic_id") or "").strip()
        magnet = str(g.get("magnet") or "").strip()
        if not tid or not magnet:
            continue
        title_l = str(g.get("title") or "").lower()
        if any(bad in title_l for bad in _SKIP_ROMSET_KEYWORDS):
            continue
        foreign_markers = _FOREIGN_CONSOLE_EXCLUDE.get(console_id, ())
        if any(fm in title_l for fm in foreign_markers):
            continue
        s = seeds_map.get(tid, 1)
        if s <= 0:
            continue
        candidates.append((_romset_priority(g, s), g))

    candidates.sort(key=lambda item: item[0], reverse=True)
    return [g for _, g in candidates[:max_per_console]]


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Fetch file lists for Rutracker romset topics.")
    parser.add_argument("--data-dir", type=Path, default=Path("data"), help="Directory with <console>_games.json")
    parser.add_argument("--stats-file", type=Path, default=Path("data/console_games_stats.json"), help="Torrent stats JSON")
    parser.add_argument("--out-dir", type=Path, default=Path("data/.cache/romset_manifests"), help="Output manifest cache dir")
    parser.add_argument("--consoles", nargs="*", default=list(DEFAULT_CONSOLES), help="Target console IDs")
    parser.add_argument("--max-per-console", type=int, default=12, help="Max romset topics per console")
    parser.add_argument("--max-new", type=int, default=60, help="Max network fetches in this run")
    parser.add_argument("--delay", type=float, default=0.8, help="Delay in seconds between fetches")
    args = parser.parse_args(argv)

    repo_root = Path.cwd()
    if str(repo_root) not in sys.path:
        sys.path.insert(0, str(repo_root))

    try:
        from core.network import BASE_URL, fetch_url  # type: ignore
    except Exception as exc:
        print(f"[romset_fetcher] core.network unavailable ({exc}); skipping network fetch.")
        return 0

    seeds_map = _load_stats_seeds(args.stats_file)
    fetched = 0
    cached_ok = 0

    for cid in args.consoles:
        json_path = args.data_dir / f"{cid}_games.json"
        if not json_path.exists():
            continue
        try:
            games = json.loads(json_path.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError):
            continue
        if not isinstance(games, list):
            continue

        picked = select_romset_candidates(cid, games, seeds_map, args.max_per_console)
        c_dir = args.out_dir / cid
        c_dir.mkdir(parents=True, exist_ok=True)

        for g in picked:
            tid = str(g["topic_id"]).strip()
            out_file = c_dir / f"{tid}.json"
            if out_file.exists() and out_file.stat().st_size > 20:
                cached_ok += 1
                continue
            if fetched >= args.max_new:
                continue

            try:
                html = fetch_url(
                    f"{BASE_URL}viewtorrent.php",
                    is_post=True,
                    post_data={"t": tid},
                    wait_keywords=("dir", "file", "ul", "li", "torrent"),
                )
                if not html:
                    print(f"[romset_fetcher] {cid} t={tid}: empty response, stopping network fetch.")
                    return 0
                if "ftree" not in html and ("captcha" in html.lower() or "cf-browser-verification" in html.lower()):
                    print(f"[romset_fetcher] {cid} t={tid}: captcha/challenge detected, stopping gracefully.")
                    return 0

                files = parse_viewtorrent_html(html)
                if files:
                    manifest = {
                        "id": f"rs_{tid}",
                        "console": cid,
                        "topic_id": tid,
                        "magnet": str(g.get("magnet") or ""),
                        "url": str(g.get("url") or f"https://rutracker.org/forum/viewtopic.php?t={tid}"),
                        "label": str(g.get("title") or f"Romset {tid}"),
                        "files": files,
                    }
                    out_file.write_text(json.dumps(manifest, ensure_ascii=False), encoding="utf-8")
                    fetched += 1
                    print(f"[romset_fetcher] {cid} t={tid}: indexed {len(files)} files")
                else:
                    print(f"[romset_fetcher] {cid} t={tid}: no files parsed")

                if args.delay > 0:
                    time.sleep(args.delay)
            except Exception as exc:
                print(f"[romset_fetcher] {cid} t={tid}: error ({exc}), continuing.")

    print(f"[romset_fetcher] done: fetched={fetched}, already_cached={cached_ok}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
