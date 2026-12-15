# TorrServer HTTP API Contract (TorrentShopNX)

TorrentShopNX supports external TorrServer MatriX servers and compatible third-party servers (such as FluxTorrent) in **TorrServer service** mode.

## Endpoints Used

- `GET /echo` — Reachability probe (HTTP 200).
- `POST /torrents` — JSON control endpoint (`Content-Type: application/json`):
  - `{"action":"add","link":"<magnet_or_hash>","title":"","poster":"","save_to_db":false}` — Adds torrent, returns object with `hash` (or `Hash`).
  - `{"action":"get","hash":"<btih>"}` — Fetches torrent metadata and `file_stats`.
  - `{"action":"list"}` — Lists active torrents and transfer telemetry.
  - `{"action":"rem","hash":"<btih>"}` / `{"action":"drop","hash":"<btih>"}` — Stops/removes a torrent.
- `GET /stream/<route_name>?link=<hash>&index=<file_id>&preload` — Triggers server-side preload for a file index.
- `GET /stream/<route_name>?link=<hash>&index=<file_id>&play` — Streams file bytes with HTTP `Range: bytes=<start>-<end>` support (`206 Partial Content` preferred, `200 OK` supported as fallback).

## JSON Fields Parsed

### Torrent list / status object (`POST /torrents` `action=list`)

- **Identity & Name:**
  - `hash` (or `Hash`) — Required 40-hex or 32-base32 BTIH info-hash.
  - `name` / `Name` / `title` / `Title` — Display name.
- **Sizes & Progress:**
  - `torrent_size` — Total size in bytes (used for progress normalization and UI display).
  - `progress` / `Progress` / `percent` / `Percent` / `percent_done` / `percentDone` — Normalized `0.0..1.0` or `0..100` (values `> 1.0` are divided by `100.0`).
  - **Fallback when `progress` is absent:**
    1. Highest finite value among `loaded_size`, `bytes_read_useful_data`, `bytes_read_data`, `bytes_read` divided by `torrent_size`.
    2. Only if **none** of the above four fields are present: `preloaded_bytes` (or `PreloadedBytes`) divided by `torrent_size`.
       *(Note: real TorrServer MatriX sets `loaded_size` to `0` initially while reporting a preload buffer in `preloaded_bytes`, so servers that report `loaded_size` are unaffected by `preloaded_bytes`.)*
- **Speed & Swarm:**
  - `download_speed_kbps` / `downloadSpeedKbps`, or `download_speed` / `DownloadSpeed` (bytes/s), or `speed` / `Speed`.
  - `active_peers` / `peers` / `ActivePeers`
  - `active_seeds` / `seeds` / `ActiveSeeds` / `connected_seeders`
  - `known_peers` / `total_peers`
  - `dht_nodes` / `dht` / `DhtNodes`

### File list (`POST /torrents` `action=get`)

- Array under `"file_stats"` (or `"Files"` / `"files"`), where each object provides:
  - `id` (or `index`) — File index passed to `/stream/...&index=<id>` (usually 1-based in TorrServer MatriX).
  - `path` (or `Path`, or `name`/`Name` in fallback mode) — Relative file path inside the torrent.
  - `length` (or `size` / `Size`) — File size in bytes.
  - `wanted` / `Wanted` / `selected` / `Selected` — Optional boolean (defaults to `true`).
