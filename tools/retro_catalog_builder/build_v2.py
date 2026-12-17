#!/usr/bin/env python3
"""Build Schema v2 retro game catalogs (`<console>_games.json`) for TorrentShopNX."""

from __future__ import annotations

import argparse
import datetime
import json
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from disc_grouper import group_legacy_entries
from metadata_enricher import (
    LIBRETRO_REPOS,
    enrich_console_games,
    load_gamelist_xml,
    load_launchbox_xml,
    load_or_fetch_libretro_index,
)
from romset_indexer import index_romset_sources, load_torrent_sources


def _load_v1_games(json_path: Path) -> List[Dict[str, Any]]:
    data = json.loads(json_path.read_text(encoding="utf-8"))
    if isinstance(data, list):
        return [x for x in data if isinstance(x, dict)]
    if isinstance(data, dict):
        for k in ("games", "entries"):
            if isinstance(data.get(k), list):
                return [x for x in data[k] if isinstance(x, dict)]
    return []


def build_console_catalog(
    console_id: str,
    input_path: Optional[Path],
    output_path: Path,
    torrent_sources: List[Dict[str, Any]],
    libretro_index: Dict[str, str],
    gamelist_data: Dict[str, Dict[str, Any]],
    launchbox_data: Dict[str, Dict[str, Any]],
    pretty: bool = False,
) -> Dict[str, Any]:
    raw_entries = _load_v1_games(input_path) if input_path and input_path.exists() else []
    standalone, compilations, dropped_noise = group_legacy_entries(raw_entries)

    standalone, romset_sources, romset_variants_added = index_romset_sources(
        console_id, standalone, torrent_sources
    )

    covers_added, meta_enriched = enrich_console_games(
        console_id, standalone, libretro_index, gamelist_data, launchbox_data
    )

    all_games = standalone + compilations
    total_variants = sum(len(g.get("variants") or []) for g in standalone)
    missing_covers = sum(1 for g in standalone if not str(g.get("cover") or "").strip())

    # IMPORTANT: `sources` MUST come before `games` so TorrentShopNX GameSaxConsumer resolves `source_id`.
    root: Dict[str, Any] = {
        "schema_version": 2,
        "console": console_id,
        "generated_at": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "sources": {
            "romsets": romset_sources,
        },
        "games": all_games,
    }

    output_path.parent.mkdir(parents=True, exist_ok=True)
    if pretty:
        payload = json.dumps(root, ensure_ascii=False, indent=2)
    else:
        payload = json.dumps(root, ensure_ascii=False, separators=(",", ":"))
    output_path.write_text(payload, encoding="utf-8")

    return {
        "console": console_id,
        "raw": len(raw_entries),
        "dropped_noise": dropped_noise,
        "standalone": len(standalone),
        "compilations": len(compilations),
        "variants": total_variants,
        "romset_variants": romset_variants_added,
        "covers_added": covers_added,
        "meta_enriched": meta_enriched,
        "missing_covers": missing_covers,
        "bytes": output_path.stat().st_size,
    }


def main(argv: List[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Build Schema v2 retro catalogs for TorrentShopNX.")
    parser.add_argument("--input-dir", type=Path, required=True, help="Directory with v1 <console>_games.json files.")
    parser.add_argument("--output-dir", type=Path, required=True, help="Output directory for v2 <console>_games.json files.")
    parser.add_argument("--torrents-dir", type=Path, default=None, help="Optional directory with .torrent / manifest JSON romsets.")
    parser.add_argument("--gamelist-dir", type=Path, default=None, help="Optional directory with EmulationStation/EmuELEC gamelist.xml files.")
    parser.add_argument("--launchbox-xml", type=Path, default=None, help="Optional LaunchBox Metadata.xml file.")
    parser.add_argument("--libretro-index-dir", type=Path, default=None, help="Optional cache/index directory for libretro-thumbnails file lists.")
    parser.add_argument("--fetch-libretro-trees", action="store_true", help="Fetch Named_Boxarts file trees from GitHub libretro-thumbnails.")
    parser.add_argument("--consoles", nargs="*", default=None, help="Subset of console IDs to build (default: all found/known).")
    parser.add_argument("--pretty", action="store_true", help="Write indented JSON instead of compact JSON.")
    parser.add_argument("--report", action="store_true", help="Print detailed per-console summary table.")
    args = parser.parse_args(argv)

    known_consoles = set(LIBRETRO_REPOS.keys())
    if args.consoles:
        target_consoles = [c.lower() for c in args.consoles if c.lower() in known_consoles]
    else:
        found = set()
        if args.input_dir.exists():
            for p in args.input_dir.glob("*_games.json"):
                cid = p.name[: -len("_games.json")].lower()
                if cid in known_consoles:
                    found.add(cid)
        torrent_map_probe = load_torrent_sources(args.torrents_dir, known_consoles) if args.torrents_dir else {}
        found.update(torrent_map_probe.keys())
        target_consoles = sorted(found)

    torrent_map = load_torrent_sources(args.torrents_dir, known_consoles)
    launchbox_all = load_launchbox_xml(args.launchbox_xml, set(target_consoles))

    stats_list: List[Dict[str, Any]] = []
    for cid in target_consoles:
        in_file = args.input_dir / f"{cid}_games.json"
        out_file = args.output_dir / f"{cid}_games.json"
        libretro_idx = load_or_fetch_libretro_index(
            cid, args.libretro_index_dir, fetch_online=args.fetch_libretro_trees
        )
        gamelist_data = load_gamelist_xml(cid, args.gamelist_dir)
        lb_data = launchbox_all.get(cid, {})
        st = build_console_catalog(
            console_id=cid,
            input_path=in_file if in_file.exists() else None,
            output_path=out_file,
            torrent_sources=torrent_map.get(cid, []),
            libretro_index=libretro_idx,
            gamelist_data=gamelist_data,
            launchbox_data=lb_data,
            pretty=args.pretty,
        )
        stats_list.append(st)

    if args.report:
        header = (
            f"{'Console':<10} {'Raw':>6} {'Drop':>5} {'Games':>6} {'Compil':>6} "
            f"{'Vars':>6} {'RomIdx':>6} {'+Cov':>5} {'NoCov':>6} {'SizeKB':>8}"
        )
        print(header)
        print("-" * len(header))
        tot = {k: 0 for k in ("raw", "dropped_noise", "standalone", "compilations", "variants", "romset_variants", "covers_added", "missing_covers", "bytes")}
        for s in stats_list:
            print(
                f"{s['console']:<10} {s['raw']:>6} {s['dropped_noise']:>5} {s['standalone']:>6} "
                f"{s['compilations']:>6} {s['variants']:>6} {s['romset_variants']:>6} "
                f"{s['covers_added']:>5} {s['missing_covers']:>6} {s['bytes'] / 1024.0:>8.1f}"
            )
            for k in tot:
                tot[k] += s[k]
        print("-" * len(header))
        print(
            f"{'TOTAL':<10} {tot['raw']:>6} {tot['dropped_noise']:>5} {tot['standalone']:>6} "
            f"{tot['compilations']:>6} {tot['variants']:>6} {tot['romset_variants']:>6} "
            f"{tot['covers_added']:>5} {tot['missing_covers']:>6} {tot['bytes'] / 1024.0:>8.1f}"
        )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
