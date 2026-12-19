"""Noise filtering and compilation detection matching TorrentShopNX C++ rules."""

from __future__ import annotations

import re
from typing import Any, Dict

_EMULATOR_NAMES = (
    "kingstation",
    "epsxe",
    "pcsx2",
    "ppsspp",
    "dolphin-master",
    "citra",
    "retroarch",
    "desmume",
    "mupen64plus",
    "snes9x",
    "fceux",
    "project64",
    "duckstation",
    "flycast",
    "yuzu",
    "ryujinx",
    "cemu",
    "xemu",
    "redream",
    "vita3k",
    "3dsen",
)

_UTILITY_MARKERS = (
    "bios",
    "firmware",
    "прошивка",
    "freemcboot",
    "wood r4",
    "ysmenu",
    "action replay",
    "gameshark",
    "codebreaker",
    "xploder",
    "nintendont",
    "xenogc",
    "save editor",
    "homebrew launcher",
    "эмулятор",
    "эмуляторы",
)

_COMPILATION_MARKERS = (
    "сборник",
    "коллекция",
    "антология",
    "трилогия",
    "сборка",
    "ромы",
    "ромсет",
    "romset",
    "fullset",
    "full set",
    "no-intro",
    "redump",
    "goodnes",
    "goodsnes",
    "goodgen",
    "goodgba",
    "tosec",
    "1g1r",
    "emuelec",
    "batocera",
    "retrobat",
    "recalbox",
    "hyperpie",
    "coinops",
    "complete collection",
    "roms collection",
    "retro top",
    "3000 roms",
    "complete set",
    "all games",
    "все игры",
    "лучшие игры",
    "хиты",
    " pack",
    "[pack]",
    "megapack",
)

_LEADING_NOISE_RE = re.compile(r"^[\s\[\(]*\d{3,4}\s*[-–]\s*", re.IGNORECASE)
_IN_ONE_RE = re.compile(r"\b\d+\s*(?:in|в)\s*1\b", re.IGNORECASE)


def _strip_brackets(text: str) -> str:
    return re.sub(r"[\[\(][^\]\)]*[\]\)]", " ", text).strip()


def is_noise_release(game: Dict[str, Any]) -> bool:
    """Return True if an entry is a non-game tool, BIOS, emulator, or guide."""
    title = str(game.get("title") or "").strip()
    if not title:
        return True

    t = title.lower()
    content_type = str(game.get("content_type") or "").strip().lower()
    if content_type in ("emulator", "bios", "tool", "utility", "app", "homebrew_app"):
        return True

    genre_l = str(game.get("genre") or "").lower()
    if any(tok in genre_l for tok in ("эмулятор", "emulator", "программа", "софт", "software", "utility")):
        # Allow compilation/romset entries that happen to bundle an emulator unless explicitly tool-only
        if not is_compilation_release(game):
            return True

    base_t = _strip_brackets(_LEADING_NOISE_RE.sub("", t)).strip()
    for emu in _EMULATOR_NAMES:
        if t == emu or base_t == emu or t.startswith(emu + " ") or base_t.startswith(emu + " ") or base_t.startswith(emu + "-"):
            if "game" not in t and "сборник" not in t and "romset" not in t:
                return True

    for marker in _UTILITY_MARKERS:
        if marker in t:
            # Make sure actual games like "BioShock" or "Resident Evil Code..." don't trip substring checks
            if marker == "bios" and re.search(r"\bbios\b", t):
                return True
            if marker in ("эмулятор", "эмуляторы"):
                if "сборник" in t or "для эмуляторов" in t or "emuelec" in t or "batocera" in t:
                    continue
                if t.startswith("эмулятор") or "+ эмулятор" not in t:
                    if not is_compilation_release(game):
                        return True
            elif marker != "bios":
                return True

    return False


def is_compilation_release(game: Dict[str, Any]) -> bool:
    """Return True for multi-game compilations, romsets, packs, and multi-title archives."""
    if bool(game.get("is_romset")):
        return True
    ct = str(game.get("content_type") or "").strip().lower()
    if ct in ("romset", "collection", "compilation", "pack"):
        return True

    title = str(game.get("title") or "")
    t = title.lower()
    if any(m in t for m in _COMPILATION_MARKERS):
        return True
    if _IN_ONE_RE.search(t):
        return True

    # Explicit multi-game separator heuristics (e.g. "Title A / Title B / Title C" with 3+ titles)
    clean = _strip_brackets(title)
    if clean.count(" / ") >= 2 or clean.count(" + ") >= 2:
        return True

    # Genre explicitly tagged as romset / collection of everything
    genre_l = str(game.get("genre") or "").strip().lower()
    if genre_l in ("romset", "сборник", "collection"):
        return True

    # Descriptions mentioning hundreds of ROMs
    desc_l = str(game.get("description") or "").lower()
    if re.search(r"содержит\s+\d{2,}\s+(?:игр|ром|rus)", desc_l) and not re.search(r"\bdisc\b", t):
        return True

    return False
