"""Single-file torrent romset indexer for Retro Catalog Builder v2."""

from __future__ import annotations

import hashlib
import json
import re
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

from bencode import BencodeError, parse_torrent_file
from disc_grouper import canonical_group_key, clean_display_title, detect_region, extract_author

_CONSOLE_EXTS: Dict[str, set[str]] = {
    "nes": {"nes", "fds", "unf", "unif", "zip", "7z"},
    "snes": {"sfc", "smc", "fig", "swc", "bs", "zip", "7z"},
    "n64": {"z64", "n64", "v64", "ndd", "zip", "7z"},
    "gbc": {"gbc", "gb", "sgb", "zip", "7z"},
    "gba": {"gba", "agb", "zip", "7z"},
    "nds": {"nds", "dsi", "zip", "7z"},
    "3ds": {"3ds", "cci", "cia", "cxi", "zip", "7z"},
    "gamecube": {"iso", "gcm", "rvz", "gcz", "ciso", "nkit"},
    "wii": {"wbfs", "iso", "rvz", "wad", "gcz", "ciso"},
    "wiiu": {"wux", "wud", "wua", "rpx"},
    "ps1": {"chd", "cue", "bin", "pbp", "iso", "mdf", "img"},
    "ps2": {"iso", "chd", "cso", "bin"},
    "psp": {"iso", "cso", "pbp", "chd"},
    "psvita": {"vpk", "zip", "7z"},
    "sega_ms": {"sms", "sg", "sc", "zip", "7z"},
    "sega_gg": {"gg", "zip", "7z"},
    "sega_md": {"md", "gen", "smd", "bin", "zip", "7z"},
    "sega_cd": {"chd", "cue", "iso", "bin"},
    "sega_32x": {"32x", "md", "bin", "zip", "7z"},
    "dreamcast": {"chd", "cdi", "gdi", "cue", "iso"},
}

_SKIP_DIR_PARTS = {
    "images",
    "image",
    "media",
    "covers",
    "boxart",
    "snap",
    "snaps",
    "videos",
    "video",
    "manuals",
    "manual",
    "screenshots",
    "screenshot",
    "wheel",
    "marquee",
    "bios",
    "emulators",
    "emulator",
    "soft",
    "tools",
}


def format_size(num_bytes: int) -> str:
    if num_bytes <= 0:
        return ""
    units = ("B", "KB", "MB", "GB", "TB")
    val = float(num_bytes)
    idx = 0
    while val >= 1024.0 and idx + 1 < len(units):
        val /= 1024.0
        idx += 1
    if idx == 0:
        return f"{int(val)} B"
    return f"{val:.2f} {units[idx]}" if val < 10 else f"{val:.1f} {units[idx]}"


_BAD_ROM_TAGS_RE = re.compile(
    r"\[(?:b|o|f|p)\d*[^\]]*\]|\[t[.\d][^\]]*\]|\[bios\]|\((?:bios|bad rom|program|test program|kiosk|competition cart)\)|"
    r"\((?:proto|sample|beta|demo)\b[^)]*\)",
    re.IGNORECASE,
)

_FOREIGN_PATH_MARKERS: Dict[str, tuple[str, ...]] = {
    "nes": ("super nintendo", "sega - ", "game boy", "nintendo 64", "pc engine"),
    "snes": ("nintendo entertainment system", "sega - ", "game boy", "nintendo 64"),
    "n64": ("super nintendo", "nintendo entertainment system", "sega - ", "game boy"),
    "gbc": ("game boy advance", "super nintendo", "nintendo entertainment system", "sega - "),
    "gba": ("game boy color", "super nintendo", "nintendo entertainment system", "sega - "),
    "sega_ms": ("mega drive", "genesis", "sega - 32x", "game gear", "nintendo"),
    "sega_gg": ("mega drive", "genesis", "sega - 32x", "master system", "nintendo"),
    "sega_md": ("sega - 32x", "master system", "game gear", "nintendo"),
    "sega_32x": ("mega drive - genesis", "master system", "game gear", "nintendo"),
}

_NON_GAME_FILENAMES = {
    "readme.txt",
    "readme.zip",
    "gamelist.xml",
    "images.zip",
    "images.7z",
    "manuals.zip",
    "manuals.7z",
    "boxart.zip",
    "bios.zip",
    "bios.7z",
}


def _is_clean_rom_filename(fname_lower: str) -> bool:
    if fname_lower in _NON_GAME_FILENAMES:
        return False
    if fname_lower.startswith(("!", "(bad rom)")) or "-bezel." in fname_lower:
        return False
    if _BAD_ROM_TAGS_RE.search(fname_lower):
        return False
    return True


def _is_rom_file(console_id: str, rel_path: str) -> bool:
    if not rel_path:
        return False
    low_rel = rel_path.replace("\\", "/").lower()
    if "nongood" in low_rel:
        return False
    parts = [p for p in low_rel.split("/") if p]
    if any(p in _SKIP_DIR_PARTS for p in parts[:-1]):
        return False
    if console_id == "sega_32x":
        if not ("sega - 32x" in low_rel or ".32x" in low_rel):
            return False
    else:
        # Reject cross-console subdirectories (e.g., Sega 32X folder inside Mega Drive)
        for fm in _FOREIGN_PATH_MARKERS.get(console_id, ()):
            if fm in low_rel:
                return False
    fname = parts[-1]
    if fname.startswith(".") or "." not in fname:
        return False
    if not _is_clean_rom_filename(fname):
        return False
    ext = fname.rsplit(".", 1)[-1]
    # For multi-file bin/cue sets inside subfolders, prefer .cue or .chd over raw tracks unless track-less
    if ext == "bin" and console_id in ("ps1", "sega_cd", "dreamcast"):
        return False
    allowed = _CONSOLE_EXTS.get(console_id)
    if allowed:
        return ext in allowed
    return ext not in ("txt", "xml", "nfo", "jpg", "jpeg", "png", "gif", "mp4", "pdf", "url", "ini", "cfg")


def _detect_console_from_name(name: str, known_consoles: set[str]) -> Optional[str]:
    low = name.lower()
    for cid in sorted(known_consoles, key=len, reverse=True):
        if re.search(rf"(?:^|[^a-z0-9]){re.escape(cid)}(?:[^a-z0-9]|$)", low):
            return cid
    aliases = {
        "dendy": "nes",
        "famicom": "nes",
        "super nintendo": "snes",
        "sfc": "snes",
        "megadrive": "sega_md",
        "mega drive": "sega_md",
        "genesis": "sega_md",
        "playstation 2": "ps2",
        "playstation": "ps1",
        "psx": "ps1",
    }
    for needle, cid in aliases.items():
        if needle in low:
            return cid
    return None


def _parse_rom_filename(console_id: str, rel_path: str, size_bytes: int, source_id: str, torrent_label: str) -> Dict[str, Any]:
    fname = rel_path.replace("\\", "/").rsplit("/", 1)[-1]
    stem = fname.rsplit(".", 1)[0] if "." in fname else fname
    ext = fname.rsplit(".", 1)[-1].upper() if "." in fname else ""

    low = f"{fname} {torrent_label}".lower()
    is_hack = bool(re.search(r"\[h\d*[^\]]*\]|\(hack|randomizer|kaizo|msu-?1|undub|\bmod\b", low))
    is_rus = bool(re.search(r"\[t\+rus|\(rus|\brus\b|русиф|русский", low))

    if is_hack:
        kind = "hack"
    elif is_rus:
        kind = "translation"
    else:
        kind = "original"

    author = extract_author(stem, torrent_label)
    if not author:
        m = re.search(r"\[T\+Rus[^_\]]*_([^\]]+)\]", stem, re.IGNORECASE)
        if m:
            author = m.group(1).strip()

    region = detect_region(stem)
    if not region and is_rus:
        region = "RUS"

    lang = "Русский" if is_rus else ("English" if region in ("USA", "EUR", "ENG", "World") else ("日本語" if region == "JPN" else ""))

    if kind == "translation":
        label = f"Русский ({author})" if author else "Русский"
    elif kind == "hack":
        m_hack = re.search(r"\(([^)]*hack[^)]*)\)|\[([^\]]*hack[^\]]*)\]", stem, re.IGNORECASE)
        h_name = (m_hack.group(1) or m_hack.group(2)) if m_hack else "Hack"
        label = f"{h_name} ({author})" if author and author not in h_name else h_name
    else:
        label = region if region else "Original"
        if "rev " in stem.lower():
            m_rev = re.search(r"\((Rev\s+[A-Z0-9.]+)\)", stem, re.IGNORECASE)
            if m_rev:
                label = f"{label} ({m_rev.group(1)})"

    if ext:
        label = f"{label} [{ext}]"

    clean_title = clean_display_title(stem)
    group_key = canonical_group_key(stem)
    vid = "rs_" + hashlib.sha1(f"{source_id}:{rel_path}".encode("utf-8")).hexdigest()[:10]

    return {
        "group_key": group_key,
        "clean_title": clean_title,
        "raw_stem": stem,
        "variant": {
            "id": vid,
            "kind": kind,
            "label": label,
            "region": region,
            "lang": lang,
            "voice": "",
            "author": author,
            "format": ext,
            "size": format_size(size_bytes),
            "source_id": source_id,
            "file_path": rel_path,
            "notes": torrent_label,
        },
        "size_bytes": size_bytes,
    }


def load_torrent_sources(
    torrents_dir: Optional[Path],
    known_consoles: set[str],
) -> Dict[str, List[Dict[str, Any]]]:
    """Load `.torrent` files or JSON romset manifests grouped by `console_id`."""
    by_console: Dict[str, List[Dict[str, Any]]] = {}
    if not torrents_dir or not torrents_dir.exists():
        return by_console

    for path in sorted(torrents_dir.rglob("*")):
        if not path.is_file():
            continue
        cid: Optional[str] = None
        for part in path.relative_to(torrents_dir).parts[:-1]:
            if part.lower() in known_consoles:
                cid = part.lower()
                break
        if not cid:
            cid = _detect_console_from_name(path.stem, known_consoles)

        if path.suffix.lower() == ".torrent":
            try:
                parsed = parse_torrent_file(path)
            except (BencodeError, OSError):
                continue
            if not cid:
                cid = _detect_console_from_name(parsed.get("name") or "", known_consoles)
            if not cid:
                continue
            source_id = f"rs_{path.stem}"
            topic_m = re.search(r"\b(\d{5,9})\b", path.stem)
            by_console.setdefault(cid, []).append(
                {
                    "id": source_id,
                    "topic_id": topic_m.group(1) if topic_m else parsed["info_hash"][:10],
                    "magnet": parsed["magnet"],
                    "url": f"https://rutracker.org/forum/viewtopic.php?t={topic_m.group(1)}" if topic_m else "",
                    "label": parsed.get("name") or path.stem,
                    "files": parsed["files"],
                }
            )
        elif path.suffix.lower() == ".json":
            try:
                data = json.loads(path.read_text(encoding="utf-8"))
            except (OSError, json.JSONDecodeError):
                continue
            items = data if isinstance(data, list) else [data]
            for item in items:
                if not isinstance(item, dict) or "files" not in item:
                    continue
                item_cid = str(item.get("console") or cid or "").lower()
                if not item_cid or item_cid not in known_consoles:
                    continue
                sid = str(item.get("id") or f"rs_{item.get('topic_id') or path.stem}")
                by_console.setdefault(item_cid, []).append(
                    {
                        "id": sid,
                        "topic_id": str(item.get("topic_id") or ""),
                        "magnet": str(item.get("magnet") or ""),
                        "url": str(item.get("url") or ""),
                        "label": str(item.get("label") or item.get("title") or sid),
                        "files": item.get("files") or [],
                    }
                )
    return by_console


def _rom_variant_rank(v: Dict[str, Any]) -> Tuple[int, int, int, int]:
    kind = str(v.get("kind") or "")
    reg = str(v.get("region") or "").upper()
    lang_l = str(v.get("lang") or "").lower()
    if kind == "translation" or "рус" in lang_l or "rus" in lang_l:
        tier = 4
    elif kind == "original":
        tier = 3
    else:
        tier = 1
    reg_score = {"RUS": 6, "WORLD": 5, "USA": 4, "EUR": 3, "ENG": 2, "JPN": 1}.get(reg, 0)
    # Prefer standalone (non-file_path) release first within same tier, or author-credited translation
    is_standalone = 1 if not v.get("file_path") else 0
    has_author = 1 if v.get("author") else 0
    return (tier, reg_score, is_standalone, has_author)


def _dedupe_and_cap_variants(variants: List[Dict[str, Any]], cap: int = 12) -> List[Dict[str, Any]]:
    ranked = sorted(variants, key=_rom_variant_rank, reverse=True)
    out: List[Dict[str, Any]] = []
    seen_sigs: set[Tuple[str, str, str, str]] = set()
    for v in ranked:
        sig = (
            str(v.get("kind") or ""),
            str(v.get("region") or ""),
            str(v.get("author") or "").lower(),
            str(v.get("format") or "").upper(),
        )
        # Always keep distinct standalone releases (no file_path), dedupe romset duplicates with same signature
        if v.get("file_path") and sig in seen_sigs:
            continue
        seen_sigs.add(sig)
        out.append(v)
        if len(out) >= cap:
            break
    return out


def index_romset_sources(
    console_id: str,
    standalone_games: List[Dict[str, Any]],
    sources: List[Dict[str, Any]],
) -> Tuple[List[Dict[str, Any]], List[Dict[str, Any]], int]:
    """Merge per-file romset entries into `standalone_games`.

    Returns `(updated_games, sources_romsets_metadata, indexed_variants_count)`.
    """
    if not sources:
        return standalone_games, [], 0

    key_to_idx: Dict[str, int] = {}
    for idx, g in enumerate(standalone_games):
        k = canonical_group_key(str(g.get("title") or ""))
        if k and k not in key_to_idx:
            key_to_idx[k] = idx

    romset_meta: List[Dict[str, Any]] = []
    source_lookup: Dict[str, Dict[str, Any]] = {}
    romset_only_indices: set[int] = set()
    added_variants = 0

    for src in sources:
        sid = src["id"]
        src_entry = {
            "id": sid,
            "topic_id": src.get("topic_id") or "",
            "magnet": src.get("magnet") or "",
            "url": src.get("url") or "",
        }
        romset_meta.append(src_entry)
        source_lookup[sid] = src_entry
        for fentry in src.get("files") or []:
            rel = str(fentry.get("full_path") or fentry.get("path") or "")
            if not _is_rom_file(console_id, rel):
                continue
            size_b = int(fentry.get("size") or 0)
            parsed = _parse_rom_filename(console_id, rel, size_b, sid, src.get("label") or "")
            gkey = parsed["group_key"]
            if not gkey:
                continue
            variant = parsed["variant"]
            added_variants += 1

            if gkey in key_to_idx:
                target = standalone_games[key_to_idx[gkey]]
                variants = target.setdefault("variants", [])
                if not any(v.get("file_path") == variant["file_path"] and v.get("source_id") == sid for v in variants):
                    variants.append(variant)
                existing_alt = str(target.get("alt_titles") or "")
                alt_parts = [p.strip() for p in existing_alt.split("|") if p.strip()]
                if len(alt_parts) < 5 and parsed["raw_stem"] not in existing_alt:
                    alt_parts.append(parsed["raw_stem"])
                    target["alt_titles"] = " | ".join(alt_parts)
            else:
                new_game: Dict[str, Any] = {
                    "title": parsed["clean_title"] or parsed["raw_stem"],
                    "alt_titles": parsed["raw_stem"] if parsed["raw_stem"] != parsed["clean_title"] else "",
                    "size": variant["size"],
                    "magnet": src.get("magnet") or "",
                    "topic_id": src.get("topic_id") or "",
                    "url": src.get("url") or "",
                    "year": "",
                    "genre": "",
                    "developer": "",
                    "publisher": "",
                    "image_format": variant["format"],
                    "interface_lang": variant["lang"],
                    "voice_lang": "",
                    "multiplayer": "",
                    "cover": "",
                    "screenshots": [],
                    "description": "",
                    "is_romset": False,
                    "content_type": "game",
                    "variants": [variant],
                }
                idx = len(standalone_games)
                key_to_idx[gkey] = idx
                romset_only_indices.add(idx)
                standalone_games.append(new_game)

    for idx, g in enumerate(standalone_games):
        variants = g.get("variants") or []
        if not variants:
            continue
        deduped = _dedupe_and_cap_variants(variants, cap=12)
        g["variants"] = deduped
        langs = sorted({str(v.get("lang") or "") for v in deduped if v.get("lang")})
        if langs:
            g["interface_lang"] = ", ".join(langs)
        if idx in romset_only_indices and deduped:
            best = deduped[0]
            sid = str(best.get("source_id") or "")
            src_info = source_lookup.get(sid, {})
            if src_info.get("magnet"):
                g["magnet"] = src_info["magnet"]
            if src_info.get("topic_id"):
                g["topic_id"] = src_info["topic_id"]
            if src_info.get("url"):
                g["url"] = src_info["url"]
            if best.get("size"):
                g["size"] = best["size"]
            if best.get("format"):
                g["image_format"] = best["format"]

    return standalone_games, romset_meta, added_variants
