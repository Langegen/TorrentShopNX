# Retro Catalog Builder (Schema v2)

Portable Python 3 toolkit (zero external pip dependencies — standard library only) for generating clean **Schema v2** emulator catalogs (`<console>_games.json`) for `TorrentShopNX` and `Langegen/console-games`.

## Pipeline Stages

1. **Noise Filtering** (`noise_filter.py`): Removes standalone emulators, BIOS packs, flashcart kernels, and trainer/utility discs; marks multi-game romsets/anthologies cleanly as `is_romset: true`.
2. **Genre Normalization** (`genre_normalizer.py`): Splits multi-level hierarchy delimiters (`->`, `»`, `>`, `/`), strips noise tokens (`All`, `Other`, `ISO`, region codes), and maps tags into canonical genres (`Action`, `Platformer`, `RPG`, `Fighting`, `Shooter`, `Racing`, etc.).
3. **Disc & Release Grouping** (`disc_grouper.py`): Merges multiple Rutracker releases of the same game (`Original ENG`, `RUS [Vector]`, `RUS [Kudos]`, `Hack`) into one `Game` with structured `variants[]`. Keeps numbered sequels and standalone editions (`[Pilot Disc]`, `Director's Cut`) separate.
4. **Torrent Romset Indexing** (`romset_indexer.py`): Parses `.torrent` files (via pure-Python `bencode.py`) or JSON torrent manifests to index individual cartridge/arcade/CHD ROM files inside No-Intro, Russian-translated, and hack collections using `source_id` + `file_path`.
5. **Metadata & Cover Enrichment** (`metadata_enricher.py`):
   - **Covers**: Direct links to `libretro-thumbnails` (`Named_Boxarts`) using local file trees, optional `--fetch-libretro-trees` cache, or No-Intro canonical filename matching.
   - **Descriptions / Ratings / Dates**: Optional EmulationStation/EmuELEC `gamelist.xml` (Russian descriptions!) and LaunchBox `Metadata.xml`.

## Usage

### 1. Clean & group existing v1 JSON catalogs (no external files needed)

```bash
python tools/retro_catalog_builder/build_v2.py \
  --input-dir data/retro \
  --output-dir data/retro/v2 \
  --report
```

### 2. Full pipeline with `.torrent` romsets + `gamelist.xml` + LaunchBox + `libretro-thumbnails`

```bash
python tools/retro_catalog_builder/build_v2.py \
  --input-dir data/retro \
  --output-dir data/retro/v2 \
  --torrents-dir path/to/romset_torrents \
  --gamelist-dir path/to/emuelec_gamelists \
  --launchbox-xml path/to/LaunchBox/Metadata.xml \
  --libretro-index-dir path/to/libretro_cache \
  --fetch-libretro-trees \
  --report
```

See [schema_v2.md](schema_v2.md) for the output JSON format specification.
