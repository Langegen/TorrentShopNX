<div align="center">

<img src="resources/icon/icon.png" alt="TorrentShopNX 标志" width="120"/>

# TorrentShopNX

**适用于 Nintendo Switch 的 BitTorrent 客户端、游戏与复古游戏目录及流式直装工具**

[![下载最新版本](https://img.shields.io/badge/下载-最新版本-2ea44f?style=for-the-badge&logo=nintendo-switch&logoColor=white)](https://github.com/Langegen/TorrentShopNX/releases/latest)

[![GitHub 发布版本](https://img.shields.io/github/v/release/Langegen/TorrentShopNX?color=blue&label=版本)](https://github.com/Langegen/TorrentShopNX/releases/latest)
[![GitHub 下载量](https://img.shields.io/github/downloads/Langegen/TorrentShopNX/total?color=success&label=下载量)](https://github.com/Langegen/TorrentShopNX/releases)
[![许可证](https://img.shields.io/badge/许可证-GPL--3.0-orange)](LICENSE)
[![平台](https://img.shields.io/badge/平台-Nintendo%20Switch-e60012?logo=nintendoswitch&logoColor=white)](https://github.com/Langegen/TorrentShopNX)
[![UI 引擎](https://img.shields.io/badge/UI-Borealis-8a2be2)](https://github.com/natinusala/borealis)

[🇷🇺 Русский](README.md) | [🇬🇧 English](README.en.md) | **🇨🇳 简体中文**

---
</div>

**TorrentShopNX** 是一款面向 Nintendo Switch 的一体化自制软件，集大型游戏目录、内置高性能 BitTorrent 客户端、即时流式安装、覆盖 20 个平台的 8,200 多款复古游戏目录、模拟器与 BIOS 管理器，以及带内置归档工具的双栏文件管理器于一体。无需电脑或外部服务器，即可在主机上查找、下载和安装游戏、更新、DLC 与复古 ROM。

> [!IMPORTANT]
> **提示：** 本项目严格用于教育和研究目的。请只将本应用用于你依法有权访问和使用的内容。

---

## 📸 界面截图

<div align="center">
  <img src="docs/screenshots/dashboard.jpg" alt="TorrentShopNX v2.17 主菜单与仪表盘" width="95%"/>
  <p><em>主菜单与仪表盘：快速访问游戏目录、复古游戏平台、游戏管理器、下载和存储空间统计</em></p>
  <br/>

  <img src="docs/screenshots/catalog.jpg" alt="游戏目录与精选合集" width="95%"/>
  <p><em>游戏目录：包含新发布游戏、Metacritic Top 100、收藏，以及 14 个游戏类型合集的主要版块</em></p>
  <br/>

  <img src="docs/screenshots/retro_games.jpg" alt="复古游戏目录" width="95%"/>
  <p><em>复古游戏目录：20 个平台上的 8,200 多款游戏（Nintendo、Sony PlayStation、Sega）；下载的游戏可立即在 Tico、Vita3K 和 Cemu 中使用</em></p>
</div>

---

## ✨ 主要功能

- ⚡ **内置 BitTorrent 引擎（自定义引擎）**：
  - 完全独立运行：可直接在 Nintendo Switch 上运行，无需外部服务器或电脑。
  - 支持多种协议：DHT（Kademlia）、µTP、PEX、UDP/HTTP(S) Tracker，以及快速 Magnet 元数据交换（BEP 9 / ut_metadata）。
  - 智能分块选择器，带有滑动窗口预缓冲，针对直接流式安装到 RAM 进行了优化。
  - 速度快且稳定：优化的 Choke/Unchoke 轮换机制，可稳定处理分块大小达 16 MB 的大型 Torrent，不会因此降低速度。
  - **Swarm 检视器**：实时监控已连接 Peer、Seed、分块状态和 Swarm 总下载速度。
  - 支持入站连接端口转发（默认 TCP `6882`），以便在 Swarm 中连接更多 Peer。

- 🎮 **即时流式直装（流式安装器）**：
  - 将 NSP、NCZ、XCI、更新和 DLC 直接流式安装到主机存储设备（SD 卡或 NAND）。
  - **兼容 FAT32**：无需先下载 20–40 GB 甚至更大的中间归档文件，节省存储空间并减少 SD 卡写入次数。
  - **固件 / SDK 兼容性检查**：如果更新或 DLC 所需的 Horizon OS / SDK 版本高于主机当前版本，会自动发出警告。
  - **解包后大小计算**：安装前预先计算 NSZ/NCZ 软件包解压后的实际大小，避免空间不足。

- 🕹️ **复古游戏目录、ROM 与模拟器管理器**：
  - 海量游戏库：涵盖 20 个游戏平台的 **8,200 多款游戏**：
    - **Nintendo（10 个系统）**：NES / Famicom、Super Nintendo（SNES）、Nintendo 64、Game Boy / Color、Game Boy Advance、Nintendo DS、Nintendo 3DS、GameCube、Wii、Wii U。
    - **Sony（4 个系统）**：PlayStation 1、PlayStation 2、PlayStation Portable（PSP）、PlayStation Vita。
    - **Sega（6 个系统）**：Mega Drive / Genesis、Master System、Game Gear、Sega CD / Mega CD、Sega 32X、Dreamcast。
  - 收录原版未修改镜像、本地化版本和热门玩家自制改版。
  - **无需手动设置**：除 PS Vita 和 Wii U 外，各平台游戏都可在 [Tico](https://ticoverse.com) 中运行。应用会安装 Tico 及所需的模拟器模块，将游戏放入 Tico 对应目录（`sdmc:/tico/roms/<console>/`），直接从 Torrent 解包归档，为多碟游戏生成 `.m3u` 播放列表，将 `.ccd` / `.mds` 镜像转换为 `.cue`，并保存封面。PS Vita 游戏保存到 `sdmc:/roms/vita`（以文件夹形式发布的内容会打包成一个 ZIP），之后可从 Vita3K 的文件管理器安装；Wii U 游戏则放入 Cemu 的目录。
  - **模拟器管理器**：通过 GitHub 更新 Tico 及其模块、Vita3K 和 Cemu；检查 BIOS 和固件，并提示相应文件的存放位置。
  - **文件夹树浏览器**：浏览 Torrent 内的多层目录，不受文件数量限制（已移除 256 个文件的限制），并支持从 ROM 集合中选择性下载。
  - 目录中显示游戏是否已存储在 SD 卡上，也可连同所有相关文件一起从卡中移除游戏。
  - 按下 `-` 键可直接从 GitHub 在线更新复古游戏数据库。

- 🗂️ **内置双栏文件管理器与实用工具**：
  - 在应用的任何界面按 `+` 键即可快速打开。
  - **双栏模式（分屏）**：按 `-` 键快速切换分屏视图，在两个目录间并排浏览并轻松复制或移动文件。
  - **归档解压与打包（7zsdk）**：支持对 `.7z`、`.zip`、`.rar` 归档进行流式解压并实时显示进度，也可直接在主机上创建 `.zip` 归档。
  - **软件包安装器**：直接从 SD 卡安装 NSP、NSZ、XCI、XCZ 文件。
  - **内置文本查看器**：直接在 Switch 上查看 NFO 文件、游戏指南和文本文档。
  - 批量文件操作：按 `Y` 多选、按 `LB` 全选、按 `RB` 取消全选。
  - 对已完成的非游戏下载按 `A`，即可在文件管理器中打开该文件。

- 🎨 **系统主题与界面自定义**：
  - 默认浅色主题、深色主题和 6 种鲜明配色：Emerald、Amber、Amethyst、Cyberpunk、Graphite、Ruby。
  - 支持自定义壁纸：可选用内置主题壁纸，或直接从 SD 卡加载图片。
  - 精细调节背景模糊度（0–3）和暗度（0–4），确保文字清晰易读。
  - 可隐藏仪表盘底部的统计信息栏，让布局更简洁。

- 📚 **丰富的游戏目录与精选合集**：
  - 内置定期更新的英文、俄文及其他语言目录。
  - **ETag 增量更新**：通过差异同步快速更新目录，无需重新下载整个数据库。
  - **主要版块**：全部目录（数千款游戏）、新发布游戏、Metacritic Top 100 和收藏。
  - **14 个精选类型与主题合集**，支持 A–Z 字母导航，并可使用 Switch 原生屏幕键盘即时搜索。
  - 使用统一游戏类型分类体系，支持多选筛选。

- 🖼️ **游戏详情卡片**：
  - 高分辨率封面，并支持将缩略图缓存到本地 SD 卡，以便流畅滚动浏览。
  - 内置截图图库和全屏图片查看器。
  - 显示详细说明、下载大小、语音与字幕语言信息以及所需 SDK 版本。
  - 收藏功能可标记稍后准备安装的游戏。

- 📱 **远程添加 Torrent（Web 界面与二维码）**：
  - Switch 上内置本地 HTTP 服务器（端口 `8080`），并即时显示二维码。
  - 可直接从手机或电脑发送 Magnet 链接或上传 `.torrent` 文件。

- 🎯 **选择性下载文件**：
  - 查看 Torrent 中的完整目录树，并在下载前选择特定文件（基础游戏、指定更新、单个 DLC 或指定 ROM）。

- 📥 **高级下载管理器**：
  - 实时显示下载进度、传输速度、Peer/Seed 数量、安装阶段状态和 Swarm 检视器。
  - 可暂停、取消下载并管理安装队列。

- 💾 **游戏管理器与存储监控**：
  - 查看已安装的游戏、版本、DLC 和正在运行的 SDK 版本信息。
  - 在仪表盘标题栏实时监控 SD 卡和 NAND 存储空间的已用量与剩余量。

- 🔋 **电源管理与使用体验**：
  - 活跃下载期间防止主机进入睡眠模式。
  - **安全唤醒屏幕**：首次按键只会唤醒屏幕，不会意外触发按钮或菜单操作。
  - 可配置屏幕背光超时时间，在长时间下载时节省电量并保护 OLED 屏幕。
  - 检测并警告 Applet Mode，同时建议使用 Title Override 启动以获得完整内存。

- 🔄 **内置自动更新器**：
  - 自动检查 GitHub Releases 并直接安装应用更新，安全地热重启应用。

- 🌐 **替代后端（TorrServer）**：
  - 可连接本地网络中的外部 TorrServer 实例，以便在家庭服务器或 NAS 上缓存数据。

---

## 🎮 按键与快捷操作

| 按键 | 操作 |
| :---: | :--- |
| **`+`** | 打开**文件管理器**（任意界面）/ 在文件选择器中开始下载 / 退出文件管理器 |
| **`-`** | **远程添加**（Web 界面 / 二维码）/ 在复古游戏界面中**更新数据库** / 在文件管理器中切换分屏模式 |
| **`A`** | 选择 / 确认 / 打开文件夹 / 在 ROM 集合中浏览文件夹树 / 在文件管理器中打开下载文件 |
| **`B`** | 返回 / 关闭对话框 / 取消 |
| **`X`** | 快速搜索 / 文件管理器中的操作菜单 / 在文件选择器中切换全选状态 / 刷新仪表盘 |
| **`Y`** | 多选筛选与排序 / 添加到收藏 / 在文件管理器中切换项目选择状态 / 打开复古主机界面中的模拟器管理器 |
| **`LT` / `RT`** | 在文件管理器分屏模式中切换当前操作面板 |
| **`LB` / `RB`** | 在文件管理器中全选 / 取消全选；浏览截图图库 |

---

## 🚀 快速开始与安装

### 1. 下载
从[发布页面](https://github.com/Langegen/TorrentShopNX/releases/latest)下载最新的 `TorrentShopNX.nro`，或点击本页顶部的下载按钮。

### 2. 复制到 SD 卡
将 `TorrentShopNX.nro` 放到 SD 卡的以下路径：
```text
sdmc:/switch/TorrentShopNX/TorrentShopNX.nro
```

### 3. 启动应用

> [!WARNING]
> **重要：请通过 Title Override 以完整内存模式运行！**
>
> 请勿通过 **Album（Applet Mode）** 启动应用。Applet Mode 下主机只会为自制软件分配约 400 MB RAM，在解压和安装游戏时可能导致内存不足。
>
> **正确启动方法：**
> 1. 按住手柄上的 **`R`** 键不放。
> 2. 按住 `R` 的同时，从 Switch 主菜单启动**任意已安装的游戏**。
> 3. Homebrew Menu 将以完整主机内存池（High Memory Mode）启动。
> 4. 启动 **TorrentShopNX**。

---

## 📱 从手机或电脑添加 Torrent

如果内置目录中没有所需游戏，可以通过手机或电脑快速发送任意 Torrent 或 Magnet 链接：

```text
+-----------------------------------------------------------+
| 1. 按下 "-"，或在应用中打开“远程添加”版块                 |
| 2. 使用手机相机扫描显示的二维码                            |
|    （或者访问屏幕上显示的网址，例如                        |
|     http://192.168.1.50:8080）                             |
| 3. 粘贴 Magnet 链接或上传 .torrent 文件                    |
| 4. 点击“发送”——Switch 将打开文件选择器                    |
+-----------------------------------------------------------+
```

---

## ⚙️ 配置（`config.ini`）

首次启动时会自动创建配置文件：
```text
sdmc:/switch/TorrentShopNX/config.ini
```

### 配置示例：
```ini
[general]
data_mode=local_client
torrserver_url=http://192.168.1.100:8090
catalog_source_url=https://raw.githubusercontent.com/Langegen/switch-game-collection/refs/heads/main/ZH_Hans_catalog.json
install_location=auto
keep_awake_during_downloads=true
backlight_timeout=0
cache_cover_thumbnails=false
listen_port=6882
app_update_url=https://api.github.com/repos/Langegen/TorrentShopNX/releases/latest
auto_app_update=true
language=zh-Hans

# 复古游戏设置
retro_roms_mode=auto
retro_custom_path=

# 界面主题与外观
theme=light
background_mode=auto
custom_background_path=
background_blur=0
background_dim=2
show_bottom_dashboard=true
```

### 设置说明：

| 参数 | 可用值 | 说明 |
| :--- | :--- | :--- |
| `data_mode` | `local_client` / `torrserver` | 后端模式：内置自定义引擎（`local_client`）或外部 TorrServer（`torrserver`）。 |
| `catalog_source_url` | `http(s)://...` | 远程 JSON 游戏目录 URL；留空时会根据语言自动选择。 |
| `install_location` | `auto` / `sd` / `nand` | 游戏安装目标存储：自动选择（`auto`）、SD 卡（`sd`）或内部 NAND（`nand`）。 |
| `torrserver_url` | `http(s)://...` | 外部 TorrServer 地址（`data_mode=torrserver` 时使用）。 |
| `keep_awake_during_downloads`| `true` / `false` | 下载期间防止主机进入睡眠。 |
| `backlight_timeout` | `0`、`15`、`30`、`60`、`120` | 屏幕背光变暗或关闭前的秒数（`0` = 永不关闭）。 |
| `cache_cover_thumbnails` | `true` / `false` | 将缩略图缓存到本地，以便在 SD 卡上流畅浏览。 |
| `listen_port` | `1024–65535`（默认 `6882`） | Peer 连接使用的入站 TCP 监听端口。在路由器上转发该端口可获得最佳速度。 |
| `auto_app_update` | `true` / `false` | 启动时自动检查应用更新。 |
| `app_update_url` | `http(s)://...` | 用于检查发布版本更新的 GitHub API 端点。 |
| `language` | `auto` / `en` / `ru` / `es` / `fr` / `de` / `it` / `pt-BR` / `zh-Hans` / `ja` | 应用界面语言（`auto` 使用主机系统语言）。 |
| `theme` | `light` / `emerald` / `cyberpunk` / `ruby` / `amethyst` / `amber` / `graphite` | 界面元素和高亮所用配色（默认为 `light`）。 |
| `background_mode` | `auto` / `custom` / `<theme_name>` | 背景壁纸模式：按主题动态选择（`auto`）、使用预设壁纸，或使用自定义文件（`custom`）。 |
| `custom_background_path` | `sdmc:/...` | 自定义壁纸图片在 SD 卡上的路径（`background_mode=custom` 时使用）。 |
| `background_blur` | `0`（关闭）、`1`（低）、`2`（中）、`3`（高） | 背景模糊程度。 |
| `background_dim` | `0`（0%）、`1`（15%）、`2`（28%）、`3`（45%）、`4`（65%） | 背景遮罩暗度，有助于提高文字的可读性。 |
| `show_bottom_dashboard` | `true` / `false` | 是否在仪表盘显示底部统计信息栏。 |
| `retro_roms_mode` | `auto` / `custom` | 复古游戏的存放位置：自动选择（Tico、Vita3K 和 Cemu 目录），或自定义为 `<folder>/<console>/`；之后可在 Tico 的 Settings › General › Game folders 中添加该目录。 |
| `retro_custom_path` | `sdmc:/...` | 复古游戏自定义目录（`retro_roms_mode=custom` 时使用）。 |

---

## 📋 目录数据格式

TorrentShopNX 支持使用以下结构的自定义 JSON 游戏目录：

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

## 🛠️ 从源代码构建

### 前置条件：
- [devkitPro](https://devkitpro.org/) 工具链（`devkitA64`）。
- 依赖库：`libnx`、`switch-curl`、`switch-mbedtls`、`switch-zlib`、`switch-libpng`、`switch-libjpeg-turbo`。
- [Borealis](https://github.com/natinusala/borealis) UI 子模块（已包含在 `_external/borealis` 中）。

### 构建：
```bash
# 克隆仓库及其子模块
git clone --recursive https://github.com/Langegen/TorrentShopNX.git
cd TorrentShopNX

# 构建 NRO 文件
make -j$(nproc)
```

构建产物：
```text
TorrentShopNX.nro
```

---

## 📂 项目结构

```text
TorrentShopNX/
├── source/
│   ├── 7zsdk/         # 归档解压引擎（7z、ZIP、RAR）
│   ├── buffer/        # 环形缓冲区与分块池管理
│   ├── catalog/       # 目录解析、复古游戏数据库、搜索、筛选与合集
│   ├── config/        # 配置文件（config.ini）的读取与写入
│   ├── datasource/    # 数据源抽象（自定义引擎与 TorrServer）
│   ├── download/      # 下载队列管理与调度
│   ├── engine/        # 自定义 BitTorrent 引擎（DHT、uTP、Bencode、Wire）
│   ├── installer/     # 流式内容安装器（NSP、NCZ、XCI、NCM）
│   ├── net/           # 网络工具、HTTP 客户端（curl）与 Web 界面服务器
│   ├── rss/           # RSS Feed 解析
│   ├── torrent/       # Torrent 文件与 Magnet 链接处理
│   ├── ui/            # Borealis 界面视图、卡片与对话框
│   │   └── dashboard/ # 仪表盘主组件与统计信息
│   └── utils/         # 系统工具、日志和文件辅助功能
├── resources/         # 字体、图标、本地化文件（i18n）、声音和 RomFS 资源
└── docs/              # 技术文档、架构方案和截图
    └── screenshots/   # 应用界面截图
```

---

## 📄 许可证

本项目根据 **GNU 通用公共许可证第 3 版（GNU General Public License v3.0，GPLv3）**授权。完整许可证文本请参阅 [LICENSE](LICENSE)。

---

<div align="center">
  <sub>为 Nintendo Switch 自制软件社区倾情打造 ❤️</sub>
</div>
