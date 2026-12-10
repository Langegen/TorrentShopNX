<div align="center">

<img src="resources/icon/icon.png" alt="TorrentShopNX Logo" width="140"/>

# TorrentShopNX

**BitTorrent client, Switch, Retro & PC game catalogs, and Homebrew Store with direct stream installation for Nintendo Switch**

[![Download Latest Release](https://img.shields.io/badge/Download-Latest_Release-2ea44f?style=for-the-badge&logo=nintendo-switch&logoColor=white)](https://github.com/Langegen/TorrentShopNX/releases/latest)
[![Switch to Russian](https://img.shields.io/badge/Language-Русский-0969da?style=for-the-badge&logo=googletranslate&logoColor=white)](README.md)
[![简体中文](https://img.shields.io/badge/Language-简体中文-de2910?style=for-the-badge&logo=googletranslate&logoColor=white)](README.zh-CN.md)

[![GitHub Release](https://img.shields.io/github/v/release/Langegen/TorrentShopNX?color=blue&label=Release)](https://github.com/Langegen/TorrentShopNX/releases/latest)
[![GitHub Downloads](https://img.shields.io/github/downloads/Langegen/TorrentShopNX/total?color=success&label=Downloads)](https://github.com/Langegen/TorrentShopNX/releases)
[![License](https://img.shields.io/badge/License-GPL--3.0-orange)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-Nintendo%20Switch-e60012?logo=nintendoswitch&logoColor=white)](https://github.com/Langegen/TorrentShopNX)
[![UI Engine](https://img.shields.io/badge/UI-Borealis-8a2be2)](https://github.com/natinusala/borealis)

[🇷🇺 Русский](README.md) | **🇬🇧 English** | [🇨🇳 简体中文](README.zh-CN.md)

---
</div>

**TorrentShopNX** is an all-in-one homebrew application for Nintendo Switch combining an extensive Switch game catalog, a built-in standalone BitTorrent client, direct on-the-fly stream installation (SD, NAND, and external USB), a unified **Retro, PC & Homebrew** hub (8,200+ retro games across 20 platforms, a PC games catalog with **Autorun / Wine-NX** setup, a Homebrew Store, and a Sysmodules Manager), an automated homebrew ports installer, a Game Manager with update & mod checks (ModCD / ModKitNX), and a dual-pane file manager with built-in archive tools. Discover, download, and install content directly on your console without requiring a PC or external servers.

> [!IMPORTANT]
> **Notice:** This project is developed strictly for educational and research purposes. Only use this application with content that you have the legal right to access and use.

---

## 📸 Screenshots

<div align="center">
  <img src="docs/screenshots/dashboard.jpg" alt="TorrentShopNX v2.31 Main Menu & Dashboard" width="95%"/>
  <p><em>Main Menu & Dashboard (v2.31): Quick access to the Switch catalog, Retro/PC/Homebrew hub, Game Manager, Downloads, Settings, and storage overview</em></p>
  <br/>

  <img src="docs/screenshots/catalog.jpg" alt="Game Catalog & Curated Collections in Master-Detail UI" width="95%"/>
  <p><em>Game Catalog (Master-Detail UI): 5 main sections (All Catalog, Ports, Favorites, New Releases, Metacritic Top 100) and 15 genre collections</em></p>
  <br/>

  <img src="docs/screenshots/retro_games.jpg" alt="Retro, PC & Homebrew Hub — Retro Games and Emulator Manager" width="95%"/>
  <p><em>Retro Games & Emulator Manager: Over 8,200 games across 20 systems (Nintendo, Sony PlayStation, Sega) with automated Tico, Vita3K, Cemu, and BIOS setup</em></p>
  <br/>

  <img src="docs/screenshots/pc_autorun.jpg" alt="Retro, PC & Homebrew Hub — PC Catalog and Autorun Wine-NX" width="95%"/>
  <p><em>PC Games Catalog & Autorun (Wine-NX): Categorized PC and Retro PC sections with one-click Wine-NX runtime installation and updates directly on Switch</em></p>
  <br/>

  <img src="docs/screenshots/settings.jpg" alt="Settings & Appearance (Default Light Theme)" width="95%"/>
  <p><em>Settings & Appearance: Default Light theme, 6 dark color palettes, custom wallpapers, font scaling, catalog mirrors, and built-in virtual keyboard</em></p>
</div>

---

## ✨ Key Features

- ⚡ **Built-in BitTorrent Engine (Custom Engine)**:
  - Fully standalone — runs natively on Nintendo Switch without requiring an external server or PC.
  - Comprehensive protocol support: DHT (Kademlia), outbound & inbound µTP, PEX, BEP 55 (`ut_holepunch`), NAT-PMP, non-blocking UDP/HTTP(S) trackers, and fast magnet metadata exchange (BEP 9 / `ut_metadata`).
  - **Peer Encryption (MSE/PE)**: optional "Prefer encryption (MSE)" setting to bypass ISP BitTorrent throttling (e.g., in China) with automatic fallback to plaintext handshakes.
  - Intelligent piece picker with a sliding-window pre-buffer, optimized choke/unchoke rotation, and rock-solid support for large torrents with 16 MB piece sizes.
  - **Swarm Inspector**: real-time monitoring of connected peers, seeds, piece states, and aggregate swarm transfer speeds.
  - Configurable inbound TCP listen port (default `6882`) to maximize reachable peers.

- 🎮 **Direct On-The-Fly Stream Installation & Flexible Download Modes**:
  - Stream install NSP, NSZ, NCZ, XCI, XCZ, updates, and DLCs directly to **SD card**, internal **NAND**, or **external USB storage via Nexus-USB**.
  - **FAT32-friendly**: bypasses the 4 GB file limit without storing huge intermediate archive files on your SD card.
  - **Download Without Install**: save package files directly to SD card with built-in FAT32 >4 GB checks.
  - **Resumable Downloads & Durable Queue**: opt-in download-then-install mode with pause/resume support, plus queue persistence across app restarts.
  - **SDK Compatibility & Unpacked Size Calculation**: pre-calculates decompressed NSZ/NCZ sizes, cleans up obsolete patches/NCAs on update, and offers one-click **ModKitNX** installation when a game's SDK exceeds console firmware.

- 📚 **Game Catalog, Collections, Languages & Mirrors**:
  - Unified **Master-Detail** Collections View with HD hero banners: **5 main sections** ("All Catalog", "Ports", "Favorites", "New Releases", "Metacritic Top 100") and **15 genre collections**.
  - **TitleDB** language metadata and locale-aware language badges on game cards.
  - Multi-select filters by genre, release year, player count, and language (including **CHS / CHT / ARA**), plus sorting by seeds, downloads, release date, size, year, and title.
  - **Favorite Tags**: built-in and custom user tags with grouped tag sections inside Favorites.
  - **14 UI languages** (`ru`, `en-US`, `es`, `fr`, `de`, `it`, `pt-BR`, `zh-Hans`, `zh-Hant`, `ja`, `ar`, `hu`, `vi`, `ua`) and an independent **Catalog Language** setting (8 catalog languages).
  - **ETag Delta Updates** and selectable **Multi-Mirror Fallback** (`Auto` / `GitHub` / `jsDelivr CDN` / `GitLab & GitVerse`) for reliable access worldwide (including China).

- 🧩 **Automated Homebrew Ports Installer**:
  - Recipe-driven installation of Switch homebrew and PC ports directly from torrents.
  - Supports variant selection (RUS / ENG / Modded / Vanilla), optional add-on extras, automatic Home Menu NSP forwarder installation, version & release-change tracking, and clean uninstallation with progress.

- 🕹️ **Unified "Retro, PC & Homebrew" Hub (`L` / `R` tabs)**:
  - **Retro Games & Emulator Manager**: over **8,200+ games across 20 platforms** (10 Nintendo, 4 Sony PlayStation, 6 Sega) including clean dumps, translations, and fan hacks; automated setup for [Tico](https://ticoverse.com) & its modules, Vita3K, Cemu, and NetherSX2; BIOS & firmware verification and auto-install; automatic `.m3u` playlists for multi-disc titles, `.ccd`/`.mds` → `.cue` conversion, cover art fetching, unlimited-file Folder Tree Explorer, "On SD" badges, and clean game removal.
  - **PC Games & Autorun (Wine-NX)**: categorized PC and Retro PC catalog with `Portable` badges (saved to `sdmc:/pc_games/`) and built-in **Autorun (Wine-NX)** (`qret/autorun`) runtime installer/updater (`sdmc:/switch/wine/`, safe uninstall preserving `drive_c` and your games).
  - **Homebrew Store & Sysmodules Manager**: built-in Homebrew Store (Apps, Games, Emulators, Overlays, Sysmodules, Themes, Installed) with multiple sources (including GitLab), dependency installation, **"Update All"**, clean removal (keep or wipe settings), and a **Sysmodules Manager** (`atmosphere/contents` live start/stop and boot autostart toggle).

- 💾 **Game Manager, Updates & Mods Integration (ModCD)**:
  - Inspect installed titles, versions, DLCs, and required SDK versions alongside real-time SD & NAND storage usage.
  - Catalog update checker and batch **"Update All"** (multi-release & port-aware), clear status explanations (`UP TO DATE`, `UPDATE`, `VERSION UNAVAILABLE`, etc.), and per-game update freeze/ignore.
  - **Component Manager**: selectively uninstall the base game, updates, DLCs, or mods.
  - **ModCD Integration**: shows available graphics mods on game cards, offers one-click ModCD installation, and warns before updating games that have installed mods.

- 🗂️ **Built-in Dual-Pane File Manager & Utilities**:
  - Instant access from anywhere via `+`; toggle split-screen dual-pane mode with `-`.
  - Streaming `.7z`, `.zip`, `.rar` extraction with live progress (libarchive + 7zsdk) and on-console `.zip` archive creation.
  - Local NSP, NSZ, XCI, XCZ package installer targeting SD, NAND, or USB; built-in Text Viewer; batch selection (`Y`, `LB`, `RB`).

- 📥 **Downloads Manager, Power & Comfort**:
  - Pause, cancel, "Download next" prioritization, slow torrent auto-skip (`slow_skip_hours`), and Swarm Inspector.
  - Console sleep prevention, **Safe Backlight Wakeup**, configurable screen timeout, **Battery Auto-Pause** (10% / 15% / 20%, auto-resumes on charger), optional completion chime, and Applet Mode detection.

- 🎨 **Theming, UI Customization & Input**:
  - Default Light theme plus 6 dark color palettes: Emerald, Cyberpunk, Ruby, Amethyst, Amber, Graphite.
  - Custom SD card wallpapers with Blur (0–3) and Dim (0–4), **Font Scaling** (100% / 115% / 130%), toggleable bottom dashboard panel, UI sound effects, and Joy-Con rumble.
  - **Built-in On-Screen Keyboard** (alternative to Switch `swkbd`), touch fast-scrollbar, and touch-clickable game detail badges.

- 📱 **Remote Add, TorrServer, Auto Updater & Bug Reports**:
  - **Web UI & QR Code** (port `8080`): send magnet links or upload `.torrent` files from any phone or PC.
  - **TorrServer with HTTP Auth**: supports username/password authentication across all download and install flows.
  - **Built-in Auto Updater**: check and install stable or test releases from GitHub Releases with safe relaunch.
  - **Bug Report Tool**: packages recent logs and sanitized config (no credentials) to send directly to the developer, transfer to your phone via QR for Telegram, or save to the SD card.

---

## 🎮 Controls & Shortcuts

| Button | Action |
| :---: | :--- |
| **`+`** | Open **File Manager** (any screen) / Start download (file selector) / Exit File Manager |
| **`-`** | **Remote Add** (Web UI / QR) / **Update Databases** (Retro / PC / Homebrew) / Toggle split-screen (File Manager) |
| **`A`** | Select / Confirm / Open folder / Romset folder navigation / Open completed download in File Manager |
| **`B`** | Back / Close dialog / Cancel |
| **`X`** | Search / Actions menu (File Manager) / Toggle all (file selector) / Refresh dashboard |
| **`Y`** | Sort / Favorites & tags / Toggle selection (File Manager) / Emulator Manager (Retro) / New Releases (PC) |
| **`L` / `R`** | Switch **Retro / PC / Homebrew** tabs; filters & reset (Catalog); navigate screenshots; select all / deselect all (File Manager) |
| **`ZL` / `ZR`** | Quick A–Z jump (Catalog); switch active pane (File Manager); category jump (Homebrew) |

---

## 🚀 Quick Start & Installation

### 1. Download
Download the latest `TorrentShopNX.nro` from the [Releases](https://github.com/Langegen/TorrentShopNX/releases/latest) page or click the download button at the top of this page.

### 2. Copy to SD Card
Place `TorrentShopNX.nro` onto your SD card at:
```text
sdmc:/switch/TorrentShopNX/TorrentShopNX.nro
```

### 3. Launching the App

> [!WARNING]
> **Important: Run with Full Memory Access (Title Override)!**
> 
> Do **not** launch the app via the **Album (Applet Mode)**. In Applet Mode, the console only allocates ~400–450 MB of RAM to homebrew, which will cause out-of-memory errors during extraction and installation.
> 
> **How to launch properly:**
> 1. Press and hold the **`R`** button on your controller.
> 2. Launch **any installed game** from the Switch Home Menu while holding `R`.
> 3. The Homebrew Menu will open with access to the console's full memory pool (High Memory Mode).
> 4. Launch **TorrentShopNX**.

---

## 📱 Adding Torrents from Smartphone or PC

If a title is not in the built-in catalog, you can push any magnet link or `.torrent` file from your phone or PC:

```text
+-----------------------------------------------------------+
| 1. Press "-" on the Main Menu                             |
| 2. Scan the displayed QR code with your phone camera      |
|    (or open the URL shown, e.g. http://192.168.1.50:8080) |
| 3. Paste a magnet link or upload a .torrent file          |
| 4. Tap "Send" — the Switch will open the file picker      |
+-----------------------------------------------------------+
```

---

## ⚙️ Configuration (`config.ini`)

The configuration file is created automatically on first launch:
```text
sdmc:/switch/TorrentShopNX/config.ini
```

### Example Configuration:
```ini
[general]
torrserver_url=http://192.168.1.100:8090
torrserver_login=
torrserver_password=
catalog_source_url=
catalog_mirror_mode=auto
data_mode=local_client
keep_awake_during_downloads=true
backlight_timeout=0
battery_auto_pause_percent=0
download_complete_sound=false
cache_cover_thumbnails=true
listen_port=6882
prefer_mse=false
slow_skip_hours=3
install_location=auto
app_update_url=https://api.github.com/repos/Langegen/TorrentShopNX/releases/latest
auto_app_update=true
language=auto
catalog_language=auto

# Retro Games settings
retro_roms_mode=auto
retro_custom_path=

# Appearance and input
theme=light
background_mode=auto
custom_background_path=
background_blur=0
background_dim=2
show_bottom_dashboard=true
font_scale=0
sound_effects=true
joycon_rumble=true
use_builtin_keyboard=false
report_contact=
```

### Settings Reference:

| Parameter | Possible Values | Description |
| :--- | :--- | :--- |
| `data_mode` | `local_client` / `torrserver` | Backend mode: built-in BitTorrent engine (`local_client`) or external TorrServer (`torrserver`). |
| `torrserver_url` | `http(s)://...` | Address of external TorrServer (when `data_mode=torrserver`). |
| `torrserver_login` / `torrserver_password` | string | Credentials for a TorrServer instance protected with `--httpauth`. |
| `catalog_source_url` | `http(s)://...` | Custom JSON catalog URL (if empty, picked automatically). |
| `catalog_mirror_mode` | `auto` / `github` / `jsdelivr` / `gitlab` | Preferred mirror for catalogs and cover art (`jsdelivr` is ideal for China). |
| `catalog_language` | `auto` / `ru` / `en` / `es` / `fr` / `de` / `it` / `pt-BR` / `zh-Hans` | Language of the Switch game catalog independent of the UI language. |
| `install_location` | `auto` / `sd` / `nand` / `usb` | Target install storage: Automatic (`auto`), SD Card (`sd`), internal NAND (`nand`), or Nexus-USB (`usb`). |
| `listen_port` | `1024–65535` (default `6882`) | Inbound TCP listen port for peers. Forward this port on your router for maximum speed. |
| `prefer_mse` | `true` / `false` | Prefer encrypted MSE/PE BitTorrent handshakes (helps bypass ISP throttling) with plaintext fallback. |
| `slow_skip_hours` | `0`, `1`, `2`, `3`, `6` (default `3`) | Move slow torrents to the end of the queue if other items wait and ETA exceeds N hours (`0` = off). |
| `keep_awake_during_downloads` | `true` / `false` | Prevents the console from going to sleep during active downloads. |
| `backlight_timeout` | `0`, `15`, `30`, `60`, `120` | Seconds before screen backlight turns off while downloading (`0` = never). |
| `battery_auto_pause_percent` | `0`, `10`, `15`, `20` | Auto-pause active downloads when battery drops to or below threshold (`0` = off). |
| `download_complete_sound` | `true` / `false` | Play a short notification chime when a download completes. |
| `cache_cover_thumbnails` | `true` / `false` | Cache resized cover thumbnails on SD card for smooth scrolling. |
| `auto_app_update` | `true` / `false` | Automatically check for app updates on startup. |
| `app_update_url` | `http(s)://...` | GitHub API endpoint for release updates. |
| `language` | `auto` / `ru` / `en-US` / `es` / `fr` / `de` / `it` / `pt-BR` / `zh-Hans` / `zh-Hant` / `ja` / `ar` / `hu` / `vi` / `ua` | Application UI language (14 locales + `auto`). |
| `retro_roms_mode` | `auto` / `custom` | Where retro games are saved: automatically (Tico, Vita3K, Cemu) or `<custom>/<console>/`. |
| `retro_custom_path` | `sdmc:/...` | Custom folder for retro games (when `retro_roms_mode=custom`). |
| `theme` | `light` / `emerald` / `cyberpunk` / `ruby` / `amethyst` / `amber` / `graphite` | UI color theme (defaults to `light`). |
| `background_mode` | `auto` / `custom` / `<theme_name>` | Background wallpaper mode: theme default (`auto`), preset art, or custom file (`custom`). |
| `custom_background_path` | `sdmc:/...` | SD card path to a custom wallpaper image. |
| `background_blur` | `0` (Off), `1`, `2`, `3` | Background image blur level. |
| `background_dim` | `0` (0%), `1` (15%), `2` (28%), `3` (45%), `4` (65%) | Background dimming overlay for text contrast. |
| `show_bottom_dashboard` | `true` / `false` | Show or hide the bottom statistics panel on the Main Menu. |
| `font_scale` | `0` (100%), `1` (115%), `2` (130%) | Interface font scale multiplier. |
| `sound_effects` | `true` / `false` | UI navigation and notification sound effects. |
| `joycon_rumble` | `true` / `false` | Controller haptic feedback. |
| `use_builtin_keyboard` | `true` / `false` | Use the built-in on-screen keyboard instead of the Nintendo Switch system keyboard. |
| `report_contact` | `@username` | Telegram username included when sending bug reports. |

---

## 📋 Catalog Source Format

TorrentShopNX supports custom JSON game catalogs matching the following structure:

```json
[
  {
    "title": "Super Game Odyssey",
    "size": "5.42 GB",
    "magnet": "magnet:?xt=urn:btih:EXAMPLEHASH&dn=Game...",
    "topic_id": "1234567",
    "url": "https://example.com/topic/1234567",
    "year": "2023",
    "genre": "Platformer, Adventure",
    "developer": "Awesome Studio",
    "publisher": "Awesome Publisher",
    "image_format": "NSP",
    "interface_lang": "English, Russian",
    "voice_lang": "English",
    "cover": "https://example.com/covers/game.png",
    "screenshots": [
      "https://example.com/screens/1.jpg",
      "https://example.com/screens/2.jpg"
    ],
    "description": "Detailed description of the game..."
  }
]
```

---

## 🛠️ Building from Source

### Prerequisites (Nintendo Switch):
- [devkitPro](https://devkitpro.org/) toolchain (`devkitA64`).
- Portlibs: `libnx`, `switch-curl`, `switch-mbedtls`, `switch-zlib`, `switch-zstd`, `switch-liblzma`, `switch-bzip2`, `switch-lz4`, `switch-expat`, `switch-glfw`.
- Local `libarchive` built with ARM64 7z/LZMA2 support (`scripts/build_libarchive_switch.sh`).
- [Borealis](https://github.com/natinusala/borealis) UI submodule (included in `_external/borealis`).

### Build for Nintendo Switch:
```bash
# Clone the repository with submodules
git clone --recursive https://github.com/Langegen/TorrentShopNX.git
cd TorrentShopNX

# (Optional) Build libarchive with 7z ARM64 support
bash scripts/build_libarchive_switch.sh

# Build the NRO binary
make -j$(nproc)
```

Build artifact:
```text
TorrentShopNX.nro
```

### Desktop Build (Windows / PC):
For UI development and testing, a Windows desktop build is supported via CMake + MinGW-w64 (`-DPLATFORM_DESKTOP=ON`) using `build_pc.ps1`:
```powershell
.\build_pc.ps1
```

---

## 📂 Project Structure

```text
TorrentShopNX/
├── source/
│   ├── 7zsdk/         # Streaming 7z archive extraction engine
│   ├── buffer/        # Ring buffer and piece pool management
│   ├── catalog/       # Switch/Retro/PC catalogs, Homebrew Store, ModCD, collections, stats
│   ├── config/        # Configuration reader and writer (config.ini)
│   ├── datasource/    # Data source abstractions (Custom Engine & TorrServer)
│   ├── download/      # Download queue manager, scheduler, and durable persistence
│   ├── engine/        # Custom BitTorrent engine (DHT, uTP, MSE, NAT-PMP, Bencode, Wire)
│   ├── installer/     # Stream content installer (NSP, NSZ, NCZ, XCI, Nexus-USB, PortInstallPlanner)
│   ├── net/           # HTTP client (curl), mirror fallback policy, Web UI, and image cache
│   ├── rss/           # RSS feed parsing
│   ├── torrent/       # Torrent files and magnet links processing
│   ├── ui/            # Borealis UI views, cards, and dialogs
│   │   ├── dashboard/ # Main dashboard widgets and speed sparkline
│   │   ├── homebrew/  # Homebrew Store and Sysmodules Manager views
│   │   └── style/     # Shared UI tokens and header hint helpers
│   └── utils/         # System utilities, i18n helpers, keyboard layouts, logging, bug reports
├── resources/         # Fonts, icons, 14 localizations (i18n), sounds, and RomFS XML/assets
├── scripts/           # Switch libarchive build scripts and helper tools
└── docs/              # Technical documentation, architecture plans, and screenshots
    └── screenshots/   # Application interface screenshots
```

---

## 📄 License

This project is licensed under the **GNU General Public License v3.0 (GPLv3)**. See [LICENSE](LICENSE) for the full license text.

---

<div align="center">
  <sub>Made with ❤️ for the Nintendo Switch Homebrew Community</sub>
</div>
