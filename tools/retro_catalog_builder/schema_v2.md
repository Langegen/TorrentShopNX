# Retro Catalog Schema v2 (`TorrentShopNX`)

Schema v2 separates clean individual games from multi-game compilations/romsets and groups multiple translations, original region dumps, and hacks/mods of the same title into a single catalog entry with selectable variants.

## Top-Level JSON Envelope

> **Important for SAX parsing**: `"sources"` must appear **before** `"games"` in the root object so streaming parsers (`GameSaxConsumer`) resolve `"source_id"` references in a single pass.

```json
{
  "schema_version": 2,
  "console": "ps1",
  "generated_at": "2026-12-17T00:00:00Z",
  "sources": {
    "romsets": [
      {
        "id": "rs_6663717",
        "topic_id": "6663717",
        "magnet": "magnet:?xt=urn:btih:...",
        "url": "https://rutracker.org/forum/viewtopic.php?t=6663717"
      }
    ]
  },
  "games": [
    {
      "title": "Metal Gear Solid",
      "alt_titles": "Metal Gear Solid [RUS] | MGS",
      "size": "1.12 GB",
      "magnet": "magnet:?xt=urn:btih:...",
      "topic_id": "123456",
      "url": "https://rutracker.org/forum/viewtopic.php?t=123456",
      "year": "1998",
      "genre": "Action, Stealth",
      "developer": "Konami",
      "publisher": "Konami",
      "image_format": "BIN/CUE",
      "interface_lang": "Русский, English",
      "voice_lang": "Русский, English",
      "multiplayer": "1",
      "rating": 94,
      "cover": "https://raw.githubusercontent.com/libretro-thumbnails/Sony_-_PlayStation/master/Named_Boxarts/Metal%20Gear%20Solid%20(USA).png",
      "screenshots": [],
      "description": "...",
      "is_romset": false,
      "content_type": "game",
      "variants": [
        {
          "id": "v_ru_1",
          "kind": "translation",
          "label": "Русский (RGR Studio)",
          "region": "RUS",
          "lang": "Русский",
          "voice": "Русский",
          "author": "RGR Studio",
          "format": "BIN/CUE",
          "size": "1.12 GB",
          "topic_id": "123456",
          "magnet": "magnet:?xt=urn:btih:...",
          "url": "https://rutracker.org/forum/viewtopic.php?t=123456",
          "file_path": "",
          "notes": ""
        },
        {
          "id": "v_orig_1",
          "kind": "original",
          "label": "USA (Redump)",
          "region": "USA",
          "lang": "English",
          "voice": "English",
          "format": "CHD",
          "size": "740 MB",
          "source_id": "rs_redump_ps1",
          "file_path": "Metal Gear Solid (USA) (Disc 1).chd"
        }
      ]
    }
  ]
}
```

## Field Reference

### Game Object
- Standard v1 fields: `title`, `size`, `magnet`, `topic_id`, `url`, `year`, `genre`, `developer`, `publisher`, `image_format`, `interface_lang`, `voice_lang`, `languages`, `performance`, `multiplayer`, `cover`, `screenshots`, `description`, `title_id`, `is_romset`, `content_type`.
- New v2 fields:
  - `variants` (`RetroVariant[]`): Available versions of the game (translations, originals, hacks).
  - `rating` (`0..100` integer): Normalized community/catalog score used for "Top Games" sections and sorting.
  - `alt_titles` (`string`): Alternative / original / Russian titles for search indexing.
- Compilations & Romsets:
  - Multi-game packs and romsets have `"is_romset": true` and `"content_type": "romset"`.
  - Standalone games have `"is_romset": false` and `"content_type": "game"` (or `"hack"`/`"mod"` on a hack variant).

### `RetroVariant` Object
- `id`: Stable variant identifier within the game (e.g. `"t123456"`, `"rs_01"`).
- `kind`: One of `"original"`, `"translation"`, `"hack"`.
- `label`: Short UI label shown in the variant picker (e.g. `"Русский (Chief-Net)"`, `"USA"`, `"Hack: Mario Adventure"`).
- `region`: `"USA"`, `"EUR"`, `"JPN"`, `"World"`, `"RUS"`, `"ENG"`, etc.
- `lang` / `voice`: Language(s) of UI/text and audio.
- `author`: Translation team or hack creator.
- `format`: ROM/image container (`NES`, `SFC`, `GBA`, `BIN/CUE`, `ISO`, `CHD`, etc.).
- `size`: Human-readable size (`"256 KB"`, `"1.12 GB"`).
- `source_id` **or** `topic_id` + `magnet` + `url`:
  - Per-file romset entries specify `"source_id"` (matching `sources.romsets[].id`) and `"file_path"` (exact relative path inside the torrent).
  - Standalone disc/release entries specify `topic_id`, `magnet`, `url` (with empty `"file_path"`).
- `notes`: Optional version/revision notes (e.g. `"v1.2"`, `"Disc 1 of 2"`, `"No-Intro"`).

## Cover URL Policy
Covers may use direct `https://raw.githubusercontent.com/libretro-thumbnails/...` links. `TorrentShopNX` automatically accelerates `raw.githubusercontent.com` images via jsDelivr mirrors (`fastly.jsdelivr.net` / `cdn.jsdelivr.net`).
