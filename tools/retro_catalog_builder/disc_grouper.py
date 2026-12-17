"""Disc & release grouper matching TorrentShopNX retro_catalog_normalizer."""

from __future__ import annotations

import hashlib
import re
from typing import Any, Dict, List, Optional, Tuple

from genre_normalizer import merge_genres, normalize_genre
from noise_filter import is_compilation_release, is_noise_release

_LEADING_INDEX_RE = re.compile(r"^\s*\d{3,4}\s*[-–]\s+")
_SERIAL_RE = re.compile(r"\[?\b(?:SLUS|SLES|SCUS|SCES|SLPM|SLPS|SCPS|SLED|PAPX|PBPX|NTSC|ULUS|ULES|ULJM|NPJH|BCUS|BLUS|BLES|BCES)[-_ ]?\d{3,6}\b\]?", re.IGNORECASE)
_DISC_RE = re.compile(r"(?:\b(?:disc|disk|cd|gd|dvd)\s*\d+(?:\s*(?:of|/)\s*\d+)?|\(\s*(?:disc|disk|cd)\s*\d+\s*\)|\[\s*(?:disc|disk|cd)\s*\d+\s*\])", re.IGNORECASE)

_KEEP_BRACKET_WORDS = ("pilot", "demo", "vr mission", "bonus disc")
_KEEP_EDITION_WORDS = (
    "director",
    "integral",
    "dual shock",
    "dualshock",
    "extended",
    "deluxe",
    "international",
    "complete",
    "remastered",
    "edition",
    "turbo",
    "plus",
    "dx",
    "special",
    "sub",
    "undub",
    "final mix",
)

_AUTHOR_PATTERNS: List[Tuple[str, str]] = [
    ("chief-net", "Chief-Net"),
    ("shedevr", "Шедевр"),
    ("magic team", "Magic Team"),
    ("pscd", "PSCD"),
    ("rgr", "RGR Studio"),
    ("kudos", "Kudos"),
    ("vector", "Vector"),
    ("вектор", "Vector"),
    ("paradox", "Paradox"),
    ("golden leon", "Golden Leon"),
    ("megera", "Megera"),
    ("russian studio", "Russian Studio"),
    ("fargus", "Фаргус"),
    ("фаргус", "Фаргус"),
    ("akella", "Акелла"),
    ("акелла", "Акелла"),
    ("new game", "New Game"),
    ("exclusive", "Exclusive"),
    ("lis", "LIS"),
    ("rgc", "RGC"),
    ("medusa", "Medusa"),
    ("guyver", "Guyver"),
]

_ROMAN_OR_DECIMAL_END_RE = re.compile(r"\b(\d+|i{1,3}|iv|vi{0,3}|ix|x)\s*$", re.IGNORECASE)


def clean_display_title(raw_title: str) -> str:
    """Clean a raw release title into a user-friendly display title."""
    s = _LEADING_INDEX_RE.sub("", str(raw_title or "").strip())
    s = _SERIAL_RE.sub("", s)

    # Remove [...] except pilot/demo/vr mission/bonus disc
    def _bracket_repl(m: re.Match[str]) -> str:
        inner = m.group(1).lower()
        if any(w in inner for w in _KEEP_BRACKET_WORDS):
            return f"[{m.group(1)}]"
        return ""

    s = re.sub(r"\[([^\]]*)\]", _bracket_repl, s)

    # Remove release/region/disc parens while keeping meaningful subtitle parens if short
    def _paren_repl(m: re.Match[str]) -> str:
        inner = m.group(1).strip()
        low = inner.lower()
        if re.match(r"^(?:usa|eur|europe|jpn|japan|world|rus|eng|ru|en|ger|fra|spa|ita|multi\d*|rev\s*[a-z0-9]*|v\d+(?:\.\d+)*|ntsc(?:-u|-j)?|pal|beta|proto|demo|unl|hack|pirate|pd|disc\s*\d+|cd\s*\d+)$", low):
            return ""
        if any(tok in low for tok in ("перевод", "translation", "rus", "eng", "voice", "text", "redump", "no-intro", "good")):
            return ""
        return f"({inner})"

    s = re.sub(r"\(([^)]*)\)", _paren_repl, s)
    s = _DISC_RE.sub("", s)
    # Remove trailing " - перевод ..." or "& Translator" suffixes
    s = re.sub(r"\s*[-–/]\s*(?:перевод|rus|eng|multi|пиратка|озвучка).*$", "", s, flags=re.IGNORECASE)
    s = re.sub(r"\s+", " ", s).strip(" -–/,|:")
    return s or raw_title.strip()


def canonical_group_key(raw_title: str) -> str:
    """Compute canonical grouping key matching C++ `canonicalRetroGroupKey`."""
    s = _LEADING_INDEX_RE.sub("", str(raw_title or "").strip())
    s = _SERIAL_RE.sub("", s)

    # Preserve [Pilot Disc], [Demo], [VR Mission], [Bonus Disc]
    preserved_tags: List[str] = []

    def _bracket_repl(m: re.Match[str]) -> str:
        inner = m.group(1).lower()
        if any(w in inner for w in _KEEP_BRACKET_WORDS):
            preserved_tags.append(re.sub(r"[^a-z0-9]+", "", inner))
        return " "

    s = re.sub(r"\[([^\]]*)\]", _bracket_repl, s)
    s = re.sub(r"\(([^)]*)\)", lambda m: f" {m.group(1)} " if any(k in m.group(1).lower() for k in _KEEP_EDITION_WORDS) else " ", s)
    s = _DISC_RE.sub(" ", s)
    s = re.sub(r"\s*&\s*[a-zа-яё0-9 ._-]{2,30}$", "", s, flags=re.IGNORECASE)
    s = s.lower()

    # Keep important edition tokens & alphanumerics, strip spaces/punctuation
    s = re.sub(r"[^a-zа-яё0-9]+", " ", s).strip()
    key = s.replace(" ", "")
    if preserved_tags:
        key += "__" + "_".join(sorted(set(preserved_tags)))
    return key


def extract_author(raw_title: str, explicit_notes: str = "") -> str:
    blob = f"{raw_title} {explicit_notes}".lower()
    for needle, label in _AUTHOR_PATTERNS:
        if needle in blob:
            return label
    m = re.search(r"(?:перевод|by|studio)\s+([A-ZА-ЯЁ0-9][A-Za-zА-Яа-яЁё0-9._ -]{1,24})", raw_title)
    if m:
        return m.group(1).strip(" []()")
    return ""


def detect_region(raw_title: str) -> str:
    blob = raw_title.lower()
    if "(usa" in blob or "[u]" in blob or "ntsc-u" in blob or "[usa]" in blob:
        return "USA"
    if "(eur" in blob or "(europe" in blob or "[e]" in blob or "pal" in blob:
        return "EUR"
    if "(jpn" in blob or "(japan" in blob or "[j]" in blob or "ntsc-j" in blob:
        return "JPN"
    if "(world" in blob:
        return "World"
    if any(t in blob for t in ("[rus", "(rus", "рус", "rus]", "[t+rus")):
        return "RUS"
    if any(t in blob for t in ("[eng", "(eng", "eng]", "[e]")):
        return "ENG"
    return ""


def classify_release_variant(game: Dict[str, Any], index: int = 0) -> Dict[str, Any]:
    """Convert one standalone v1 release entry into a v2 `RetroVariant` dict."""
    title = str(game.get("title") or "")
    iface = str(game.get("interface_lang") or "")
    voice = str(game.get("voice_lang") or "")
    desc = str(game.get("description") or "")
    ct = str(game.get("content_type") or "").lower()
    blob = f"{title} {iface} {voice} {ct}".lower()

    is_hack = any(w in blob for w in ("hack", "хак", "mod", "мод", "randomizer", "рандомайзер", "kaizo", "undub", "un-censored")) or ct in ("hack", "mod")
    has_rus = any(w in blob for w in ("rus", "рус", "пират", "chief-net", "shedevr", "шедевр", "kudos", "rgr", "vector", "вектор", "paradox", "фаргус", "акелла", "t+rus"))

    if is_hack:
        kind = "hack"
    elif has_rus:
        kind = "translation"
    else:
        kind = "original"

    author = extract_author(title, desc[:200])
    region = detect_region(title)
    lang = iface if iface and iface.lower() != "unknown" else ("Русский" if has_rus else ("English" if region in ("USA", "EUR", "ENG", "World") else ""))
    voice_clean = "" if not voice or voice.lower() == "unknown" else voice
    fmt = str(game.get("image_format") or "")
    if fmt.lower() == "unknown":
        fmt = ""

    # Short human-readable variant label
    if kind == "translation":
        label = f"Русский ({author})" if author else "Русский"
    elif kind == "hack":
        tag = "Undub" if "undub" in blob else ("Hack" if not author else f"Hack ({author})")
        label = tag
    else:
        if region:
            label = f"Оригинал ({region})"
        elif lang:
            label = lang
        else:
            label = "Оригинал"

    if fmt and fmt not in label:
        label = f"{label} [{fmt}]"

    topic_id = str(game.get("topic_id") or "")
    vid = f"v_{topic_id}" if topic_id else f"v_{index}_{hashlib.sha1(title.encode('utf-8')).hexdigest()[:8]}"

    return {
        "id": vid,
        "kind": kind,
        "label": label,
        "region": region,
        "lang": lang,
        "voice": voice_clean,
        "author": author,
        "format": fmt,
        "size": str(game.get("size") or ""),
        "topic_id": topic_id,
        "magnet": str(game.get("magnet") or ""),
        "url": str(game.get("url") or ""),
        "file_path": str(game.get("file_path") or ""),
        "notes": "",
    }


def _variant_priority(v: Dict[str, Any]) -> Tuple[int, int, int, int]:
    """Higher tuple = better default pick (Russian translation w/ voice > text > original ENG/USA > JPN > hack)."""
    kind = v.get("kind", "")
    lang_l = (v.get("lang") or "").lower()
    voice_l = (v.get("voice") or "").lower()
    has_rus_text = "рус" in lang_l or "rus" in lang_l
    has_rus_voice = "рус" in voice_l or "rus" in voice_l
    if kind == "translation" or has_rus_text:
        tier = 4
    elif kind == "original" and (v.get("region") in ("USA", "EUR", "ENG", "World") or "eng" in lang_l or "англ" in lang_l):
        tier = 3
    elif kind == "original":
        tier = 2
    else:
        tier = 1
    return (tier, 1 if has_rus_voice else 0, 1 if v.get("author") else 0, 1 if v.get("cover") else 0)


def group_legacy_entries(
    raw_entries: List[Dict[str, Any]],
) -> Tuple[List[Dict[str, Any]], List[Dict[str, Any]], int]:
    """Filter noise, split compilations vs grouped standalone games.

    Returns: `(standalone_games, compilations, dropped_noise_count)`.
    """
    dropped = 0
    compilations: List[Dict[str, Any]] = []
    buckets: Dict[str, List[Dict[str, Any]]] = {}
    bucket_order: List[str] = []

    for entry in raw_entries:
        if is_noise_release(entry):
            dropped += 1
            continue

        item = dict(entry)
        if item.get("genre"):
            item["genre"] = normalize_genre(str(item["genre"]))

        if is_compilation_release(item):
            item["is_romset"] = True
            item["content_type"] = "romset"
            compilations.append(item)
            continue

        key = canonical_group_key(str(item.get("title") or ""))
        if not key:
            key = f"id_{item.get('topic_id') or len(bucket_order)}"
        if key not in buckets:
            buckets[key] = []
            bucket_order.append(key)
        buckets[key].append(item)

    standalone: List[Dict[str, Any]] = []
    for key in bucket_order:
        group = buckets[key]
        if len(group) == 1:
            g = dict(group[0])
            clean_t = clean_display_title(str(g.get("title") or ""))
            raw_t = str(g.get("title") or "").strip()
            g["is_romset"] = False
            if str(g.get("content_type") or "").lower() not in ("hack", "mod"):
                g["content_type"] = "game"
            if clean_t and clean_t != raw_t:
                g["alt_titles"] = raw_t
                g["title"] = clean_t
            if not g.get("variants"):
                v = classify_release_variant(g, 0)
                if v["kind"] != "original" or v["author"] or v["region"]:
                    g["variants"] = [v]
            standalone.append(g)
            continue

        # Merge multi-release group into one entry with `variants[]`
        variants: List[Dict[str, Any]] = []
        raw_titles: List[str] = []
        all_genres: List[str] = []
        best_cover = ""
        best_desc = ""
        best_shots: List[str] = []
        best_dev = ""
        best_pub = ""
        best_year = ""
        best_multi = ""
        best_rating = 0

        scored_entries: List[Tuple[Tuple[int, int, int, int], Dict[str, Any], Dict[str, Any]]] = []
        for idx, g in enumerate(group):
            v = classify_release_variant(g, idx)
            prio = _variant_priority({**v, "cover": g.get("cover")})
            scored_entries.append((prio, g, v))

            rt = str(g.get("title") or "").strip()
            if rt and rt not in raw_titles:
                raw_titles.append(rt)
            if g.get("genre"):
                all_genres.append(str(g["genre"]))
            cov = str(g.get("cover") or "").strip()
            if cov and not best_cover:
                best_cover = cov
            desc = str(g.get("description") or "").strip()
            if len(desc) > len(best_desc):
                best_desc = desc
            shots = g.get("screenshots") or []
            if isinstance(shots, list) and len(shots) > len(best_shots):
                best_shots = list(shots)
            dev = str(g.get("developer") or "").strip()
            if dev and dev.lower() != "unknown" and not best_dev:
                best_dev = dev
            pub = str(g.get("publisher") or "").strip()
            if pub and pub.lower() != "unknown" and not best_pub:
                best_pub = pub
            yr = str(g.get("year") or "").strip()
            if yr and yr.lower() != "unknown" and not best_year:
                best_year = yr
            mp = str(g.get("multiplayer") or "").strip()
            if mp and mp.lower() != "unknown" and not best_multi:
                best_multi = mp
            try:
                r = int(g.get("rating") or 0)
                if r > best_rating:
                    best_rating = r
            except (TypeError, ValueError):
                pass

        scored_entries.sort(key=lambda x: x[0], reverse=True)
        for _, _, v in scored_entries:
            variants.append(v)

        primary = dict(scored_entries[0][1])
        clean_title = clean_display_title(str(primary.get("title") or ""))
        merged: Dict[str, Any] = {
            "title": clean_title or str(primary.get("title") or ""),
            "size": primary.get("size") or "",
            "magnet": primary.get("magnet") or "",
            "topic_id": primary.get("topic_id") or "",
            "url": primary.get("url") or "",
            "year": best_year or str(primary.get("year") or ""),
            "genre": merge_genres(*all_genres),
            "developer": best_dev or str(primary.get("developer") or ""),
            "publisher": best_pub or str(primary.get("publisher") or ""),
            "image_format": str(primary.get("image_format") or ""),
            "interface_lang": ", ".join(sorted({v["lang"] for v in variants if v.get("lang")})),
            "voice_lang": ", ".join(sorted({v["voice"] for v in variants if v.get("voice")})),
            "multiplayer": best_multi or str(primary.get("multiplayer") or ""),
            "cover": best_cover or str(primary.get("cover") or ""),
            "screenshots": best_shots,
            "description": best_desc,
            "is_romset": False,
            "content_type": "game",
            "variants": variants,
        }
        if best_rating > 0:
            merged["rating"] = best_rating
        alt = [t for t in raw_titles if t != merged["title"]]
        if alt:
            merged["alt_titles"] = " | ".join(alt[:6])
        standalone.append(merged)

    return standalone, compilations, dropped
