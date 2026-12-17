"""Cover (libretro-thumbnails + jsDelivr) and metadata enrichment (gamelist.xml / LaunchBox)."""

from __future__ import annotations

import json
import os
import re
import urllib.error
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

from disc_grouper import canonical_group_key
from genre_normalizer import merge_genres

LIBRETRO_REPOS: Dict[str, str] = {
    "nes": "Nintendo_-_Nintendo_Entertainment_System",
    "snes": "Nintendo_-_Super_Nintendo_Entertainment_System",
    "n64": "Nintendo_-_Nintendo_64",
    "gbc": "Nintendo_-_Game_Boy_Color",
    "gba": "Nintendo_-_Game_Boy_Advance",
    "nds": "Nintendo_-_Nintendo_DS",
    "3ds": "Nintendo_-_Nintendo_3DS",
    "gamecube": "Nintendo_-_GameCube",
    "wii": "Nintendo_-_Wii",
    "wiiu": "Nintendo_-_Wii_U",
    "ps1": "Sony_-_PlayStation",
    "ps2": "Sony_-_PlayStation_2",
    "psp": "Sony_-_PlayStation_Portable",
    "psvita": "Sony_-_PlayStation_Vita",
    "sega_ms": "Sega_-_Master_System_-_Mark_III",
    "sega_gg": "Sega_-_Game_Gear",
    "sega_md": "Sega_-_Mega_Drive_-_Genesis",
    "sega_cd": "Sega_-_Mega-CD_-_Sega_CD",
    "sega_32x": "Sega_-_32X",
    "dreamcast": "Sega_-_Dreamcast",
}

LAUNCHBOX_PLATFORMS: Dict[str, set[str]] = {
    "nes": {"nintendo entertainment system"},
    "snes": {"super nintendo entertainment system"},
    "n64": {"nintendo 64"},
    "gbc": {"nintendo game boy color"},
    "gba": {"nintendo game boy advance"},
    "nds": {"nintendo ds"},
    "3ds": {"nintendo 3ds"},
    "gamecube": {"nintendo gamecube"},
    "wii": {"nintendo wii"},
    "wiiu": {"nintendo wii u"},
    "ps1": {"sony playstation"},
    "ps2": {"sony playstation 2"},
    "psp": {"sony psp", "sony playstation portable"},
    "psvita": {"sony playstation vita"},
    "sega_ms": {"sega master system"},
    "sega_gg": {"sega game gear"},
    "sega_md": {"sega genesis"},
    "sega_cd": {"sega cd"},
    "sega_32x": {"sega 32x"},
    "dreamcast": {"sega dreamcast"},
}

_LIBRETRO_SANITIZE_RE = re.compile(r'[&*/:`<>?\\|"]')


def sanitize_libretro_name(stem: str) -> str:
    """Replace characters disallowed in libretro-thumbnails filenames with `_`."""
    return _LIBRETRO_SANITIZE_RE.sub("_", stem.strip())


def build_libretro_boxart_url(console_id: str, png_filename: str) -> str:
    if not png_filename:
        return ""
    if "::" in png_filename:
        repo, raw_name = png_filename.split("::", 1)
    else:
        repo = LIBRETRO_REPOS.get(console_id, "")
        raw_name = png_filename
    if not repo or not raw_name:
        return ""
    name = raw_name if raw_name.lower().endswith(".png") else f"{raw_name}.png"
    encoded = urllib.parse.quote(name, safe="()-!.,_'")
    # TorrentShopNX automatically adds fastly.jsdelivr.net / cdn.jsdelivr.net mirrors for raw.githubusercontent.com
    return f"https://raw.githubusercontent.com/libretro-thumbnails/{repo}/master/Named_Boxarts/{encoded}"


def _fetch_repo_boxarts(repo: str, cache_file: Optional[Path], fetch_online: bool) -> List[str]:
    names: List[str] = []
    if cache_file and cache_file.exists():
        names = [line.strip() for line in cache_file.read_text(encoding="utf-8").splitlines() if line.strip()]
    if not names and fetch_online:
        api_url = f"https://api.github.com/repos/libretro-thumbnails/{repo}/git/trees/master?recursive=1"
        headers = {"User-Agent": "TorrentShopNX-CatalogBuilder/2.0"}
        gh_token = os.environ.get("GITHUB_TOKEN", "").strip()
        if gh_token:
            headers["Authorization"] = f"Bearer {gh_token}"
        req = urllib.request.Request(api_url, headers=headers)
        try:
            with urllib.request.urlopen(req, timeout=30) as resp:
                tree = json.loads(resp.read().decode("utf-8"))
            prefix = "Named_Boxarts/"
            for node in tree.get("tree") or []:
                p = str(node.get("path") or "")
                if p.startswith(prefix) and p.lower().endswith(".png"):
                    names.append(p[len(prefix) :])
            if cache_file and names:
                cache_file.parent.mkdir(parents=True, exist_ok=True)
                cache_file.write_text("\n".join(names) + "\n", encoding="utf-8")
        except (urllib.error.URLError, TimeoutError, json.JSONDecodeError):
            names = []
    return names


def _index_key_variants(stem: str) -> List[str]:
    keys: List[str] = []
    k = canonical_group_key(stem)
    if k:
        keys.append(k)
    # Match No-Intro "Legend of Zelda, The" <-> "The Legend of Zelda"
    m_the = re.match(r"^(.*?),\s*(The|A|An)\b(.*)$", stem, re.IGNORECASE)
    if m_the:
        reordered = f"{m_the.group(2)} {m_the.group(1)}{m_the.group(3)}"
        kr = canonical_group_key(reordered)
        if kr and kr not in keys:
            keys.append(kr)
    return keys


def load_or_fetch_libretro_index(
    console_id: str,
    index_dir: Optional[Path],
    fetch_online: bool = False,
) -> Dict[str, str]:
    """Return `{canonical_group_key: exact_png_filename_or_repo::png}` for Named_Boxarts."""
    repo = LIBRETRO_REPOS.get(console_id)
    if not repo:
        return {}

    repos_to_load: List[Tuple[str, Optional[Path], bool]] = [
        (repo, (index_dir / f"{console_id}.txt") if index_dir else None, True)
    ]
    # TorrentShopNX maps both Game Boy and Game Boy Color ROMs under `gbc`
    if console_id == "gbc":
        repos_to_load.append(
            ("Nintendo_-_Game_Boy", (index_dir / "gb.txt") if index_dir else None, False)
        )

    # Rank USA / World / Europe higher than Japan-only or hacks when multiple files share a group key
    def _rank(fn: str) -> int:
        low = fn.lower()
        if "(world)" in low:
            return 5
        if "(usa" in low:
            return 4
        if "(eur" in low:
            return 3
        if "(eng" in low:
            return 2
        if "(jpn" in low:
            return 1
        return 0

    mapping: Dict[str, str] = {}
    ranks: Dict[str, int] = {}
    for repo_name, cache_path, is_primary in repos_to_load:
        names = _fetch_repo_boxarts(repo_name, cache_path, fetch_online)
        if not names and is_primary and index_dir:
            json_path = index_dir / f"{console_id}.json"
            if json_path.exists():
                try:
                    loaded = json.loads(json_path.read_text(encoding="utf-8"))
                    if isinstance(loaded, list):
                        names = [str(x).strip() for x in loaded if x]
                except (OSError, json.JSONDecodeError):
                    pass
        for fn in names:
            stem = fn[:-4] if fn.lower().endswith(".png") else fn
            r = _rank(fn) + (10 if is_primary else 0)
            val = fn if is_primary else f"{repo_name}::{fn}"
            for key in _index_key_variants(stem):
                if key not in mapping or r > ranks.get(key, -1):
                    mapping[key] = val
                    ranks[key] = r
    return mapping


def load_gamelist_xml(console_id: str, gamelist_dir: Optional[Path]) -> Dict[str, Dict[str, Any]]:
    """Load EmulationStation / EmuELEC / Batocera `gamelist.xml` indexed by canonical key."""
    if not gamelist_dir or not gamelist_dir.exists():
        return {}
    candidates = [
        gamelist_dir / console_id / "gamelist.xml",
        gamelist_dir / f"{console_id}.xml",
        gamelist_dir / f"{console_id}_gamelist.xml",
    ]
    xml_path = next((p for p in candidates if p.exists()), None)
    if not xml_path:
        return {}

    out: Dict[str, Dict[str, Any]] = {}
    try:
        tree = ET.parse(xml_path)
    except (ET.ParseError, OSError):
        return out

    for node in tree.getroot().findall("game"):
        name = (node.findtext("name") or "").strip()
        path_txt = (node.findtext("path") or "").strip()
        stem = Path(path_txt).stem if path_txt else name
        desc = (node.findtext("desc") or "").strip()
        genre = (node.findtext("genre") or "").strip()
        dev = (node.findtext("developer") or "").strip()
        pub = (node.findtext("publisher") or "").strip()
        rel = (node.findtext("releasedate") or "").strip()
        year = rel[:4] if len(rel) >= 4 and rel[:4].isdigit() else ""
        players = (node.findtext("players") or "").strip()
        rating_raw = (node.findtext("rating") or "").strip()
        rating = 0
        try:
            if rating_raw:
                f = float(rating_raw)
                rating = max(0, min(100, int(round(f * 100.0 if f <= 1.0 else f))))
        except ValueError:
            rating = 0

        entry = {
            "description": desc,
            "genre": genre,
            "developer": dev,
            "publisher": pub,
            "year": year,
            "multiplayer": players,
            "rating": rating,
        }
        for cand in (name, stem):
            k = canonical_group_key(cand)
            if k and k not in out:
                out[k] = entry
    return out


def load_launchbox_xml(launchbox_path: Optional[Path], target_consoles: set[str]) -> Dict[str, Dict[str, Dict[str, Any]]]:
    """Load LaunchBox Metadata.xml once for all requested consoles."""
    result: Dict[str, Dict[str, Dict[str, Any]]] = {c: {} for c in target_consoles}
    if not launchbox_path or not launchbox_path.exists():
        return result

    platform_to_cids: Dict[str, List[str]] = {}
    for cid in target_consoles:
        for pname in LAUNCHBOX_PLATFORMS.get(cid, set()):
            platform_to_cids.setdefault(pname, []).append(cid)

    try:
        for event, elem in ET.iterparse(launchbox_path, events=("end",)):
            if elem.tag != "Game":
                continue
            plat = (elem.findtext("Platform") or "").strip().lower()
            cids = platform_to_cids.get(plat)
            if cids:
                name = (elem.findtext("Name") or "").strip()
                k = canonical_group_key(name)
                if k:
                    rel = (elem.findtext("ReleaseDate") or elem.findtext("ReleaseYear") or "").strip()
                    year = rel[:4] if len(rel) >= 4 and rel[:4].isdigit() else ""
                    rating_s = (elem.findtext("CommunityRating") or "").strip()
                    rating = 0
                    try:
                        if rating_s:
                            rating = max(0, min(100, int(round(float(rating_s) * 20.0))))
                    except ValueError:
                        rating = 0
                    record = {
                        "description": (elem.findtext("Overview") or "").strip(),
                        "genre": (elem.findtext("Genres") or "").strip(),
                        "developer": (elem.findtext("Developer") or "").strip(),
                        "publisher": (elem.findtext("Publisher") or "").strip(),
                        "year": year,
                        "rating": rating,
                    }
                    for cid in cids:
                        if k not in result[cid]:
                            result[cid][k] = record
            elem.clear()
    except (ET.ParseError, OSError):
        pass
    return result


def enrich_console_games(
    console_id: str,
    games: List[Dict[str, Any]],
    libretro_index: Dict[str, str],
    gamelist_data: Dict[str, Dict[str, Any]],
    launchbox_data: Dict[str, Dict[str, Any]],
) -> Tuple[int, int]:
    """Apply cover URLs and missing metadata in-place. Returns `(covers_added, meta_enriched)`."""
    covers_added = 0
    meta_enriched = 0

    for g in games:
        title = str(g.get("title") or "")
        alt = str(g.get("alt_titles") or "")
        candidate_keys = [canonical_group_key(title)]
        for part in alt.split("|"):
            k = canonical_group_key(part.strip())
            if k and k not in candidate_keys:
                candidate_keys.append(k)
        for v in g.get("variants") or []:
            fp = str(v.get("file_path") or "").lstrip("./")
            if fp:
                stem = Path(fp).stem
                k = canonical_group_key(stem)
                if k and k not in candidate_keys:
                    candidate_keys.append(k)
                stripped_stem = re.sub(r"\[[^\]]*\]", " ", stem).strip()
                ks = canonical_group_key(stripped_stem)
                if ks and ks not in candidate_keys:
                    candidate_keys.append(ks)

        # 1. Cover enrichment (only replace missing/empty or placeholder covers, never valid existing ones)
        cover = str(g.get("cover") or "").strip()
        is_placeholder = (
            not cover
            or cover.lower().endswith("cover_blank.png")
            or cover.lower().endswith("placeholder.png")
        )
        if is_placeholder and not bool(g.get("is_romset")):
            matched_png = ""
            for k in candidate_keys:
                if k in libretro_index:
                    matched_png = libretro_index[k]
                    break
            if not matched_png:
                # Deterministic No-Intro / Redump boxart candidate from clean filename with region tag
                for v in g.get("variants") or []:
                    fp = str(v.get("file_path") or "")
                    if fp and re.search(r"\((?:USA|World|Europe|Japan)\)", fp, re.IGNORECASE):
                        matched_png = sanitize_libretro_name(Path(fp).stem) + ".png"
                        break
            if matched_png:
                g["cover"] = build_libretro_boxart_url(console_id, matched_png)
                covers_added += 1

        # 2. Metadata enrichment (gamelist.xml preferred for RU descriptions, then LaunchBox)
        enriched = False
        for src_map in (gamelist_data, launchbox_data):
            if not src_map:
                continue
            rec = None
            for k in candidate_keys:
                if k in src_map:
                    rec = src_map[k]
                    break
            if not rec:
                continue
            if not str(g.get("description") or "").strip() and rec.get("description"):
                g["description"] = rec["description"]
                enriched = True
            if (not str(g.get("developer") or "").strip() or str(g.get("developer")).lower() == "unknown") and rec.get("developer"):
                g["developer"] = rec["developer"]
                enriched = True
            if (not str(g.get("publisher") or "").strip() or str(g.get("publisher")).lower() == "unknown") and rec.get("publisher"):
                g["publisher"] = rec["publisher"]
                enriched = True
            if (not str(g.get("year") or "").strip() or str(g.get("year")).lower() == "unknown") and rec.get("year"):
                g["year"] = rec["year"]
                enriched = True
            if not str(g.get("genre") or "").strip() and rec.get("genre"):
                g["genre"] = merge_genres(rec["genre"])
                enriched = True
            if int(g.get("rating") or 0) <= 0 and int(rec.get("rating") or 0) > 0:
                g["rating"] = int(rec["rating"])
                enriched = True
            if (not str(g.get("multiplayer") or "").strip() or str(g.get("multiplayer")).lower() == "unknown") and rec.get("multiplayer"):
                g["multiplayer"] = rec["multiplayer"]
                enriched = True

        if enriched:
            meta_enriched += 1

    return covers_added, meta_enriched
