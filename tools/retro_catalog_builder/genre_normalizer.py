"""Genre tokenization and canonicalization aligned with genre_taxonomy.hpp."""

from __future__ import annotations

import re
from typing import Iterable, List, Optional

_SEP_RE = re.compile(r"(?:\s*(?:->|»|>|\\|/|,|;|\||\+)\s*)")

_IGNORED_NOISE = {
    "",
    "all",
    "other",
    "unknown",
    "various",
    "misc",
    "разное",
    "другое",
    "неизвестно",
    "прочее",
    "игры",
    "game",
    "games",
    "ntsc",
    "pal",
    "ntsc-u",
    "ntsc-j",
    "iso",
    "cso",
    "chd",
    "rom",
    "roms",
    "bin",
    "cue",
    "repack",
    "ps1",
    "ps2",
    "psp",
    "nes",
    "snes",
    "gba",
    "gbc",
    "n64",
    "nds",
    "3ds",
    "wii",
    "wiiu",
    "sega",
    "dreamcast",
    "gamecube",
    "игры для psp",
    "игры для ps2",
    "игры для ps1",
    "для детей",
    "детская",
    "детские",
}

_CANONICAL_RULES: List[tuple[tuple[str, ...], str]] = [
    (("tactical rpg", "тактическая рпг", "srpg", "strategy rpg"), "Tactical RPG"),
    (("action-rpg", "action rpg", "экшен-рпг", "экшн-рпг"), "Action-RPG"),
    (("jrpg", "japanese rpg"), "JRPG"),
    (("roguelike", "roguelite", "рогалик"), "Roguelike"),
    (("rpg", "role-playing", "role playing", "рпг", "ролевая", "ролевые"), "RPG"),
    (("survival horror", "survivor horror", "horror", "хоррор", "ужасы"), "Horror"),
    (("stealth", "tactical espionage", "стелс"), "Stealth"),
    (("metroidvania", "метроидвания"), "Metroidvania"),
    (("beat 'em up", "beat-'em-up", "beat em up", "brawler", "избей их всех"), "Beat 'em up"),
    (("shoot 'em up", "shoot-'em-up", "shoot em up", "shmup", "bullet hell", "скролл-шутер"), "Shoot 'em up"),
    (("light gun", "rail shooter", "световой пистолет", "рельсовый шутер"), "Rail Shooter"),
    (("first-person shooter", "first person shooter", "fps"), "Shooter"),
    (("third-person shooter", "third person shooter", "tps"), "Shooter"),
    (("shooter", "шутер"), "Shooter"),
    (("2d platformer", "3d platformer", "platformer", "platform", "платформер"), "Platformer"),
    (("fighting", "файтинг", "драки", "единоборства"), "Fighting"),
    (("hack and slash", "hack & slash", "слэшер", "слешер"), "Action"),
    (("action-adventure", "action adventure", "экшн-приключения", "экшен-приключения"), "Action-Adventure"),
    (("action", "экшен", "экшн", "боевик"), "Action"),
    (("point & click", "point-and-click", "квест", "quest"), "Point & Click"),
    (("visual novel", "визуальная новелла"), "Visual Novel"),
    (("adventure", "приключения", "адвенчура"), "Adventure"),
    (("kart", "rally", "racing", "автосимулятор", "гонки", "гонка", "мотогонки"), "Racing"),
    (("baseball", "basketball", "football", "soccer", "hockey", "tennis", "golf", "boxing", "wrestling", "bowling",
      "sports", "спорт", "спортивные", "футбол", "баскетбол", "хоккей", "бокс", "реслинг", "гольф", "теннис", "бейсбол"), "Sports"),
    (("flight simulator", "aviation", "авиасимулятор", "авиа"), "Simulation"),
    (("simulation", "simulator", "симулятор", "менеджер", "tycoon"), "Simulation"),
    (("real-time strategy", "rts", "turn-based strategy", "tbs", "tower defense", "strategy", "стратегия"), "Strategy"),
    (("match-3", "hidden object", "tetris", "puzzle", "головоломка", "логическая", "логические", "пазл"), "Puzzle"),
    (("arcade", "аркада", "pinball", "пинбол"), "Arcade"),
    (("rhythm", "music", "dance", "karaoke", "музыкальная", "музыка", "ритм", "танцы"), "Music"),
    (("party", "minigame", "mini-games", "вечеринка", "мини-игры"), "Party"),
    (("board", "card", "chess", "mahjong", "настольная", "карточная", "шахматы"), "Card & Board"),
    (("education", "educational", "обучающая", "развивающая"), "Educational"),
]


def _map_token(raw_token: str) -> Optional[str]:
    tok = re.sub(r"\s+", " ", raw_token).strip(" .:-_()[]{}")
    if not tok:
        return None
    low = tok.lower()
    if low in _IGNORED_NOISE or len(low) <= 1 or low.isdigit():
        return None

    for needles, canonical in _CANONICAL_RULES:
        for n in needles:
            if n in low:
                return canonical

    # Preserve non-noise ASCII/title-cased token if unknown
    if re.search(r"[a-zа-яё]", low):
        return tok[0].upper() + tok[1:]
    return None


def normalize_genre(raw_genre: str, max_tags: int = 3) -> str:
    """Normalize raw/hierarchical Rutracker or XML genre strings into clean CSV tags."""
    if not raw_genre:
        return ""
    tokens = _SEP_RE.split(str(raw_genre))
    seen: List[str] = []
    seen_low: set[str] = set()
    for part in tokens:
        mapped = _map_token(part)
        if not mapped:
            continue
        k = mapped.lower()
        if k not in seen_low:
            seen_low.add(k)
            seen.append(mapped)
            if len(seen) >= max_tags:
                break
    return ", ".join(seen)


def merge_genres(*raw_genres: Iterable[str], max_tags: int = 3) -> str:
    """Merge multiple genre strings into a deduplicated canonical tag list."""
    combined = ", ".join(str(g) for g in raw_genres if g)
    return normalize_genre(combined, max_tags=max_tags)
