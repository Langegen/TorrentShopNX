"""Pure-Python Bencode decoder and .torrent metadata extractor (stdlib only)."""

from __future__ import annotations

import hashlib
from pathlib import Path
from typing import Any, Dict, List, Tuple


class BencodeError(ValueError):
    """Raised when bencoded data is malformed."""


def _decode_at(buf: bytes, idx: int) -> Tuple[Any, int]:
    if idx >= len(buf):
        raise BencodeError("Unexpected end of bencode stream")

    ch = buf[idx : idx + 1]
    if ch == b"i":
        end = buf.find(b"e", idx + 1)
        if end == -1:
            raise BencodeError("Unterminated integer")
        return int(buf[idx + 1 : end]), end + 1

    if ch == b"l":
        out: List[Any] = []
        pos = idx + 1
        while pos < len(buf) and buf[pos : pos + 1] != b"e":
            val, pos = _decode_at(buf, pos)
            out.append(val)
        if pos >= len(buf):
            raise BencodeError("Unterminated list")
        return out, pos + 1

    if ch == b"d":
        out_dict: Dict[bytes, Any] = {}
        pos = idx + 1
        while pos < len(buf) and buf[pos : pos + 1] != b"e":
            key, pos = _decode_at(buf, pos)
            if not isinstance(key, bytes):
                raise BencodeError("Dictionary key must be bytes")
            val, pos = _decode_at(buf, pos)
            out_dict[key] = val
        if pos >= len(buf):
            raise BencodeError("Unterminated dict")
        return out_dict, pos + 1

    if b"0" <= ch <= b"9":
        colon = buf.find(b":", idx)
        if colon == -1:
            raise BencodeError("Malformed byte string length")
        length = int(buf[idx:colon])
        start = colon + 1
        end = start + length
        if end > len(buf):
            raise BencodeError("Truncated byte string")
        return buf[start:end], end

    raise BencodeError(f"Unexpected token {ch!r} at offset {idx}")


def bdecode(data: bytes) -> Any:
    """Decode a complete bencoded buffer into Python objects."""
    val, end = _decode_at(data, 0)
    if end != len(data):
        # Trailing bytes in corrupted/extended torrents shouldn't crash valid dict roots,
        # unless root isn't a dict.
        if not isinstance(val, dict):
            raise BencodeError("Trailing data after non-dict root")
    return val


def _extract_info_raw_slice(buf: bytes) -> bytes:
    """Locate the exact byte slice of the top-level `info` dictionary for SHA1."""
    if not buf.startswith(b"d"):
        raise BencodeError("Torrent root is not a dictionary")
    pos = 1
    while pos < len(buf) and buf[pos : pos + 1] != b"e":
        key, pos = _decode_at(buf, pos)
        val_start = pos
        _, pos = _decode_at(buf, pos)
        if key == b"info":
            return buf[val_start:pos]
    raise BencodeError("Missing 'info' dictionary in torrent")


def _decode_str(raw: Any) -> str:
    if isinstance(raw, str):
        return raw
    if not isinstance(raw, (bytes, bytearray)):
        return ""
    for enc in ("utf-8", "cp1251", "latin-1"):
        try:
            return bytes(raw).decode(enc)
        except UnicodeDecodeError:
            continue
    return bytes(raw).decode("utf-8", errors="replace")


def parse_torrent_file(path: Path) -> Dict[str, Any]:
    """Parse a `.torrent` file and return magnet, info_hash, name, and file list."""
    raw = path.read_bytes()
    meta = bdecode(raw)
    if not isinstance(meta, dict) or b"info" not in meta:
        raise BencodeError(f"Invalid torrent structure in {path}")

    info_slice = _extract_info_raw_slice(raw)
    info_hash = hashlib.sha1(info_slice).hexdigest().lower()
    info = meta[b"info"]

    name = _decode_str(info.get(b"name.utf-8") or info.get(b"name") or b"")
    files: List[Dict[str, Any]] = []
    total_size = 0

    if b"files" in info and isinstance(info[b"files"], list):
        for entry in info[b"files"]:
            if not isinstance(entry, dict):
                continue
            length = int(entry.get(b"length", 0))
            parts_raw = entry.get(b"path.utf-8") or entry.get(b"path") or []
            parts = [_decode_str(p) for p in parts_raw if p]
            rel_path = "/".join(parts)
            # Some libtorrent single-torrent layouts omit top folder, some include `name/`.
            # Store path as seen inside info.files so TorrentShopNX substring/exact match works.
            if name and rel_path and not rel_path.startswith(name + "/"):
                full_rel = f"{name}/{rel_path}"
            else:
                full_rel = rel_path
            files.append({"path": rel_path, "full_path": full_rel, "size": length})
            total_size += length
    else:
        length = int(info.get(b"length", 0))
        if name:
            files.append({"path": name, "full_path": name, "size": length})
        total_size = length

    trackers: List[str] = []
    if b"announce" in meta:
        tr = _decode_str(meta[b"announce"])
        if tr:
            trackers.append(tr)
    if b"announce-list" in meta and isinstance(meta[b"announce-list"], list):
        for tier in meta[b"announce-list"]:
            if isinstance(tier, list):
                for item in tier:
                    tr = _decode_str(item)
                    if tr and tr not in trackers:
                        trackers.append(tr)

    from urllib.parse import quote

    magnet = f"magnet:?xt=urn:btih:{info_hash}"
    if name:
        magnet += f"&dn={quote(name)}"
    for tr in trackers[:5]:
        magnet += f"&tr={quote(tr, safe='')}"

    return {
        "info_hash": info_hash,
        "magnet": magnet,
        "name": name,
        "files": files,
        "total_size": total_size,
    }
