<div align="center">

<img src="resources/icon/icon.png" alt="TorrentShopNX 标志" width="140"/>

# TorrentShopNX

**适用于 Nintendo Switch 的 BitTorrent 客户端、Switch / 复古 / PC 游戏目录、自制软件商店及流式直装工具**

[![下载最新版本](https://img.shields.io/badge/下载-最新版本-2ea44f?style=for-the-badge&logo=nintendo-switch&logoColor=white)](https://github.com/Langegen/TorrentShopNX/releases/latest)
[![Switch to Russian](https://img.shields.io/badge/语言-Русский-0969da?style=for-the-badge&logo=googletranslate&logoColor=white)](README.md)
[![Switch to English](https://img.shields.io/badge/Language-English-0969da?style=for-the-badge&logo=googletranslate&logoColor=white)](README.en.md)

[![GitHub 发布版本](https://img.shields.io/github/v/release/Langegen/TorrentShopNX?color=blue&label=版本)](https://github.com/Langegen/TorrentShopNX/releases/latest)
[![GitHub 下载量](https://img.shields.io/github/downloads/Langegen/TorrentShopNX/total?color=success&label=下载量)](https://github.com/Langegen/TorrentShopNX/releases)
[![许可证](https://img.shields.io/badge/许可证-GPL--3.0-orange)](LICENSE)
[![平台](https://img.shields.io/badge/平台-Nintendo%20Switch-e60012?logo=nintendoswitch&logoColor=white)](https://github.com/Langegen/TorrentShopNX)
[![UI 引擎](https://img.shields.io/badge/UI-Borealis-8a2be2)](https://github.com/natinusala/borealis)

[🇷🇺 Русский](README.md) | [🇬🇧 English](README.en.md) | **🇨🇳 简体中文**

---
</div>

**TorrentShopNX** 是一款面向 Nintendo Switch 的一体化自制软件，集 Switch 游戏目录、内置独立高性能 BitTorrent 客户端、即时流式安装（支持 SD 卡、NAND 和外接 USB）、统一 **「复古、PC 与自制软件」中心**（覆盖 20 个平台的 8,200+ 款复古游戏、带 **Autorun / Wine-NX** 运行环境的 PC 游戏目录、自制软件商店与系统模块管理器）、自制移植版自动安装器、支持更新与 Mod 检测（ModCD / ModKitNX）的游戏管理器，以及带内置归档工具的双栏文件管理器于一体。无需电脑或外部服务器，即可直接在主机上查找、下载并安装各类内容。

> [!IMPORTANT]
> **提示：** 本项目严格用于教育和研究目的。请只将本应用用于你依法有权访问和使用的内容。

---

## 📸 界面截图

<div align="center">
  <img src="docs/screenshots/dashboard.jpg" alt="TorrentShopNX v2.31 主菜单与仪表盘" width="95%"/>
  <p><em>主菜单与仪表盘（v2.31）：快速访问 Switch 游戏目录、复古/PC/自制软件中心、游戏管理器、下载、设置与存储空间统计</em></p>
  <br/>

  <img src="docs/screenshots/catalog.jpg" alt="Master-Detail 风格游戏目录与精选合集" width="95%"/>
  <p><em>游戏目录（Master-Detail 布局）：5 个主要版块（全部目录、移植版、收藏、新发布、Metacritic Top 100）与 15 个游戏类型合集</em></p>
  <br/>

  <img src="docs/screenshots/retro_games.jpg" alt="复古、PC 与自制软件中心 — 复古游戏与模拟器管理器" width="95%"/>
  <p><em>复古游戏与模拟器管理器：20 个系统上的 8,200+ 款游戏（Nintendo、Sony PlayStation、Sega），支持自动安装 Tico、Vita3K、Cemu 与 BIOS 检查</em></p>
  <br/>

  <img src="docs/screenshots/pc_autorun.jpg" alt="复古、PC 与自制软件中心 — PC 游戏目录与 Autorun Wine-NX" width="95%"/>
  <p><em>PC 游戏目录与 Autorun（Wine-NX）：按分类浏览 PC 与怀旧 PC 游戏，并可在主机上一键安装和更新 Wine-NX 运行环境</em></p>
  <br/>

  <img src="docs/screenshots/settings.jpg" alt="设置与外观自定义（默认浅色主题）" width="95%"/>
  <p><em>设置与外观：默认浅色主题与 6 种深色配色方案，支持自定义壁纸、字体缩放、目录镜像源与内置屏幕键盘</em></p>
</div>

---

## ✨ 主要功能

- ⚡ **内置 BitTorrent 引擎（自定义引擎）**：
  - 完全独立运行：直接在 Nintendo Switch 上原生运行，无需外部服务器或电脑。
  - 全面支持现代协议：DHT（Kademlia）、出站与入站 µTP、PEX、BEP 55（`ut_holepunch`）、NAT-PMP、无队头阻塞的 UDP/HTTP(S) Tracker，以及快速 Magnet 元数据交换（BEP 9 / `ut_metadata`）。
  - **协议加密（MSE/PE）**：提供「优先使用加密（MSE）」选项，可有效绕过运营商对 BitTorrent 的限速（例如中国大陆网络环境），并在对方拒绝时自动回退到明文握手。
  - 智能分块选择器与滑动窗口预缓冲、优化的 Choke/Unchoke 轮换机制，稳定支持 16 MB 大分块的 Torrent。
  - **Swarm 检视器**：实时监控已连接 Peer、Seed、分块状态与 Swarm 总体传输速度。
  - 支持自定义入站 TCP 监听端口（默认 `6882`），连接更多 Peer。

- 🎮 **即时流式直装与灵活下载模式**：
  - 将 NSP、NSZ、NCZ、XCI、XCZ、更新和 DLC 直接流式安装到 **SD 卡**、内部 **NAND** 或通过 **Nexus-USB** 安装到**外接 USB 存储**。
  - **兼容 FAT32**：绕过单文件 4 GB 限制，无需先在 SD 卡存放庞大的临时归档文件。
  - **仅下载不安装**：将安装包直接保存到 SD 卡，并内置 FAT32 大于 4 GB 文件提醒。
  - **断点续传与持久化队列**：可选先下载到 SD 再安装（支持暂停/继续），并在应用重启后保留下载队列。
  - **SDK 兼容性与解包大小计算**：安装前计算 NSZ/NCZ 解压后实际大小，更新时自动清理旧补丁与无用 NCA，并在游戏所需 SDK 高于系统固件时提供一键安装 **ModKitNX**。

- 📚 **游戏目录、精选合集、语言与镜像源**：
  - 统一 **Master-Detail** 布局搭配高清横幅：**5 个主要版块**（全部目录、移植版、收藏、新发布、Metacritic Top 100）与 **15 个类型合集**。
  - 基于 **TitleDB** 的语言元数据与适配界面语言的语言徽章。
  - 支持按类型、年份、玩家数和语言（含 **CHS 简中 / CHT 繁中 / ARA 阿拉伯语**）多选筛选，并可按 Seed 数、下载量、日期、大小、年份和标题排序。
  - **收藏标签**：内置预设标签与自定义标签，并在收藏页面按标签分组展示。
  - **14 种界面语言**（`ru`、`en-US`、`es`、`fr`、`de`、`it`、`pt-BR`、`zh-Hans`、`zh-Hant`、`ja`、`ar`、`hu`、`vi`、`ua`）与独立的**目录语言**设置（8 种目录语言）。
  - **ETag 增量更新**与多镜像源切换（`自动` / `GitHub` / `jsDelivr CDN` / `GitLab 与 GitVerse`），在中国大陆等地区也能流畅拉取目录与封面。

- 🧩 **自制移植版自动安装器**：
  - 根据经过验证的安装方案，直接从 Torrent 自动安装 Switch 自制版与 PC 移植游戏。
  - 支持版本分支选择（俄语 / 英语 / Mod 整合版 / 原版）、可选扩展包、自动安装主界面 NSP 快捷图标、版本与资源变更跟踪，以及带进度条的干净卸载。

- 🕹️ **统一「复古、PC 与自制软件」中心（`L` / `R` 切换标签）**：
  - **复古游戏与模拟器管理器**：涵盖 **20 个平台 8,200+ 款游戏**（10 个 Nintendo、4 个 Sony PlayStation、6 个 Sega），包含原版镜像、汉化/本地化版及玩家改版；自动安装 [Tico](https://ticoverse.com) 及其核心模块、Vita3K、Cemu 和 NetherSX2；BIOS 与固件检查及一键安装；自动为多碟游戏生成 `.m3u`、将 `.ccd`/`.mds` 转为 `.cue`、下载封面；无 256 文件限制的文件夹树浏览器；目录内「已在 SD 卡」标记与连同文件一起移除。
  - **PC 游戏与 Autorun（Wine-NX）**：按分类浏览 PC 与怀旧 PC 游戏目录（带 `Portable` 标识，保存至 `sdmc:/pc_games/`），并内置 **Autorun（Wine-NX）**（`qret/autorun`）安装与更新器（安装至 `sdmc:/switch/wine/`，卸载时保留 `drive_c` 与已安装游戏）。
  - **自制软件商店与系统模块管理器**：内置自制软件商店（应用、游戏、模拟器、超频/悬浮层插件、系统模块、主题、已安装），支持多数据源（含 GitLab）、依赖自动安装、**「全部更新」**、保留或清除设置的卸载，以及 `atmosphere/contents` **系统模块管理器**（即时启停与开机自启开关）。

- 💾 **游戏管理器、更新与 Mod 集成（ModCD）**：
  - 查看已安装游戏、版本号、DLC 及所需 SDK 信息，同时实时监控 SD 卡与 NAND 剩余空间。
  - 与目录对比检查更新并支持批量**「全部更新」**（适配多资源与移植版），提供清晰状态说明（`已是最新`、`可更新`、`无版本信息` 等）及单游戏忽略/冻结更新。
  - **组件管理器**：可单独卸载基础游戏、更新补丁、DLC 或 Mod。
  - **ModCD 集成**：在游戏卡片显示可用画质/汉化 Mod，一键安装 ModCD，并在更新带有 Mod 的游戏前给出提示。

- 🗂️ **内置双栏文件管理器与实用工具**：
  - 在任意界面按 `+` 快速打开，按 `-` 切换双栏分屏视图。
  - 支持 `.7z`、`.zip`、`.rar` 归档流式解压并实时显示进度（libarchive + 7zsdk），以及在 Switch 上直接创建 `.zip` 压缩包。
  - 支持从本地安装 NSP、NSZ、XCI、XCZ 到 SD、NAND 或 USB；内置文本查看器与批量操作（`Y`、`LB`、`RB`）。

- 📥 **高级下载管理、电源与使用体验**：
  - 暂停、取消、「下一个下载」优先调度、慢速任务自动跳过（`slow_skip_hours`）与 Swarm 检视器。
  - 下载期间阻止主机休眠、**安全唤醒屏幕**、可配置背光超时、**低电量自动暂停**（10% / 15% / 20%，插上电源自动恢复）、可选下载完成提示音以及 Applet Mode 检测警告。

- 🎨 **主题外观与输入体验**：
  - 默认浅色主题搭配 6 种深色配色：Emerald、Cyberpunk、Ruby、Amethyst、Amber、Graphite。
  - 支持 SD 卡自定义壁纸、背景模糊（0–3）与暗度（0–4）调节、**字体缩放**（100% / 115% / 130%）、可隐藏的底部统计栏、界面音效与 Joy-Con 震动反馈。
  - **内置屏幕键盘**（可替代 Switch 系统 `swkbd`）、触控快速滚动条以及可点击的详情页徽章。

- 📱 **远程添加、TorrServer、自动更新与问题反馈**：
  - **Web 界面与二维码**（端口 `8080`）：从手机或电脑一键发送 Magnet 链接或上传 `.torrent` 文件。
  - **支持 HTTP 认证的 TorrServer**：在所有下载与安装流程中均支持用户名和密码验证。
  - **内置自动更新器**：直接从 GitHub Releases 检查并安装正式版或测试版更新，安全热重启。
  - **错误报告工具**：自动打包近期日志与脱敏配置（不含密码），可直接发送给开发者、通过手机扫码发至 Telegram 或保存到 SD 卡。

---

## 🎮 按键与快捷操作

| 按键 | 操作 |
| :---: | :--- |
| **`+`** | 打开**文件管理器**（任意界面）/ 在文件选择器中开始下载 / 退出文件管理器 |
| **`-`** | **远程添加**（Web 界面 / 二维码）/ **更新数据库**（复古、PC、自制软件）/ 切换双栏分屏（文件管理器） |
| **`A`** | 选择 / 确认 / 打开文件夹 / 浏览 ROM 集合目录树 / 在文件管理器中打开已下载文件 |
| **`B`** | 返回 / 关闭对话框 / 取消 |
| **`X`** | 搜索 / 文件管理器操作菜单 / 文件选择器切换全选 / 刷新仪表盘 |
| **`Y`** | 排序 / 收藏与标签 / 文件管理器多选切换 / 模拟器管理器（复古）/ 新游戏（PC） |
| **`L` / `R`** | 切换 **复古 / PC / 自制软件** 标签页；筛选与重置（目录）；翻阅截图；全选 / 取消全选（文件管理器） |
| **`ZL` / `ZR`** | 字母 A–Z 快速跳转（目录）；切换左右面板（双栏文件管理器）；分类跳转（自制软件） |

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
> 请勿通过 **Album（Applet Mode）** 启动应用。Applet Mode 下主机只会为自制软件分配约 400–450 MB RAM，在解压和安装游戏时可能导致内存不足。
>
> **正确启动方法：**
> 1. 按住手柄上的 **`R`** 键不放。
> 2. 按住 `R` 的同时，从 Switch 主菜单启动**任意已安装的游戏**。
> 3. Homebrew Menu 将以完整主机内存池（High Memory Mode）启动。
> 4. 启动 **TorrentShopNX**。

---

## 📱 从手机或电脑添加 Torrent

如果内置目录中没有所需内容，可以通过手机或电脑快速发送任意 Magnet 链接或 `.torrent` 文件：

```text
+-----------------------------------------------------------+
| 1. 在主菜单按下 "-"                                       |
| 2. 使用手机相机扫描显示的二维码                            |
|    （或访问屏幕上显示的网址，例如 http://192.168.1.50:8080）|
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

# 复古游戏设置
retro_roms_mode=auto
retro_custom_path=

# 外观与输入设置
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

### 设置说明：

| 参数 | 可用值 | 说明 |
| :--- | :--- | :--- |
| `data_mode` | `local_client` / `torrserver` | 后端模式：内置自定义引擎（`local_client`）或外部 TorrServer（`torrserver`）。 |
| `torrserver_url` | `http(s)://...` | 外部 TorrServer 地址（`data_mode=torrserver` 时使用）。 |
| `torrserver_login` / `torrserver_password` | 字符串 | 开启 `--httpauth` 的 TorrServer 登录用户名与密码。 |
| `catalog_source_url` | `http(s)://...` | 自定义远程 JSON 游戏目录 URL；留空时会根据语言自动选择。 |
| `catalog_mirror_mode` | `auto` / `github` / `jsdelivr` / `gitlab` | 目录与封面的镜像优先级（中国大陆地区推荐 `jsdelivr`）。 |
| `catalog_language` | `auto` / `ru` / `en` / `es` / `fr` / `de` / `it` / `pt-BR` / `zh-Hans` | Switch 游戏目录语言（独立于界面语言）。 |
| `install_location` | `auto` / `sd` / `nand` / `usb` | 游戏安装目标存储：自动（`auto`）、SD 卡（`sd`）、内部 NAND（`nand`）或 Nexus-USB（`usb`）。 |
| `listen_port` | `1024–65535`（默认 `6882`） | Peer 入站 TCP 监听端口。在路由器转发该端口可提升连接速度。 |
| `prefer_mse` | `true` / `false` | 优先使用加密 MSE/PE 握手（有助绕过运营商限速），失败时自动回退普通连接。 |
| `slow_skip_hours` | `0`、`1`、`2`、`3`、`6`（默认 `3`） | 队列中有其他任务等待且剩余时间超过 N 小时时，将慢速任务移至队尾（`0` = 关闭）。 |
| `keep_awake_during_downloads` | `true` / `false` | 活跃下载期间防止主机进入睡眠。 |
| `backlight_timeout` | `0`、`15`、`30`、`60`、`120` | 下载期间关闭屏幕背光前的秒数（`0` = 永不关闭）。 |
| `battery_auto_pause_percent` | `0`、`10`、`15`、`20` | 电量低于阈值时自动暂停下载（`0` = 关闭）。 |
| `download_complete_sound` | `true` / `false` | 下载完成时播放简短提示音。 |
| `cache_cover_thumbnails` | `true` / `false` | 将压缩后的封面缩略图缓存到 SD 卡以提升滚动流畅度。 |
| `auto_app_update` | `true` / `false` | 启动时自动检查应用更新。 |
| `app_update_url` | `http(s)://...` | 用于检查发布版本更新的 GitHub API 地址。 |
| `language` | `auto` / `ru` / `en-US` / `es` / `fr` / `de` / `it` / `pt-BR` / `zh-Hans` / `zh-Hant` / `ja` / `ar` / `hu` / `vi` / `ua` | 应用界面语言（14 种语言 + `auto`）。 |
| `retro_roms_mode` | `auto` / `custom` | 复古游戏保存路径：自动（Tico、Vita3K、Cemu 目录）或自定义 `<folder>/<console>/`。 |
| `retro_custom_path` | `sdmc:/...` | 复古游戏自定义目录（`retro_roms_mode=custom` 时使用）。 |
| `theme` | `light` / `emerald` / `cyberpunk` / `ruby` / `amethyst` / `amber` / `graphite` | 界面配色方案（默认为浅色 `light`）。 |
| `background_mode` | `auto` / `custom` / `<theme_name>` | 背景壁纸模式：随主题自动选择（`auto`）、预设壁纸或自定义图片（`custom`）。 |
| `custom_background_path` | `sdmc:/...` | SD 卡上自定义壁纸图片的路径。 |
| `background_blur` | `0`（关）、`1`、`2`、`3` | 背景模糊等级。 |
| `background_dim` | `0`（0%）、`1`（15%）、`2`（28%）、`3`（45%）、`4`（65%） | 背景遮罩暗度，确保文字清晰可读。 |
| `show_bottom_dashboard` | `true` / `false` | 是否在主菜单显示底部统计信息栏。 |
| `font_scale` | `0`（100%）、`1`（115%）、`2`（130%） | 界面字体缩放倍率。 |
| `sound_effects` | `true` / `false` | 导航与提示音效开关。 |
| `joycon_rumble` | `true` / `false` | 手柄震动反馈开关。 |
| `use_builtin_keyboard` | `true` / `false` | 使用应用内置屏幕键盘代替 Nintendo Switch 系统键盘。 |
| `report_contact` | `@username` | 发送错误报告时附带的 Telegram 联系方式。 |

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
    "interface_lang": "简体中文, English",
    "voice_lang": "English",
    "cover": "https://example.com/covers/game.png",
    "screenshots": [
      "https://example.com/screens/1.jpg",
      "https://example.com/screens/2.jpg"
    ],
    "description": "游戏详细介绍..."
  }
]
```

---

## 🛠️ 从源代码构建

### 前置条件（Nintendo Switch）：
- [devkitPro](https://devkitpro.org/) 工具链（`devkitA64`）。
- 依赖库：`libnx`、`switch-curl`、`switch-mbedtls`、`switch-zlib`、`switch-zstd`、`switch-liblzma`、`switch-bzip2`、`switch-lz4`、`switch-expat`、`switch-glfw`。
- 使用 `scripts/build_libarchive_switch.sh` 构建支持 ARM64 7z/LZMA2 的本地 `libarchive`。
- [Borealis](https://github.com/natinusala/borealis) UI 子模块（位于 `_external/borealis`）。

### 构建 Nintendo Switch 版本：
```bash
# 克隆仓库及其子模块
git clone --recursive https://github.com/Langegen/TorrentShopNX.git
cd TorrentShopNX

# （可选）构建支持 7z ARM64 的 libarchive
bash scripts/build_libarchive_switch.sh

# 构建 NRO 文件
make -j$(nproc)
```

构建产物：
```text
TorrentShopNX.nro
```

### PC 桌面版构建（Windows）：
为便于界面调试与测试，支持通过 CMake + MinGW-w64（`-DPLATFORM_DESKTOP=ON`）使用 `build_pc.ps1` 构建 Windows 版本：
```powershell
.\build_pc.ps1
```

---

## 📂 项目结构

```text
TorrentShopNX/
├── source/
│   ├── 7zsdk/         # 7z 流式归档解压引擎
│   ├── buffer/        # 环形缓冲区与分块池管理
│   ├── catalog/       # Switch/复古/PC 目录、自制软件商店、ModCD、合集与统计
│   ├── config/        # 配置文件（config.ini）读取与写入
│   ├── datasource/    # 数据源抽象（自定义引擎与 TorrServer）
│   ├── download/      # 下载队列管理、调度与持久化
│   ├── engine/        # 自定义 BitTorrent 引擎（DHT、uTP、MSE、NAT-PMP、Bencode、Wire）
│   ├── installer/     # 流式内容安装器（NSP、NSZ、NCZ、XCI、Nexus-USB、PortInstallPlanner）
│   ├── net/           # HTTP 客户端（curl）、镜像回退策略、Web 界面与图片缓存
│   ├── rss/           # RSS Feed 解析
│   ├── torrent/       # Torrent 文件与 Magnet 链接处理
│   ├── ui/            # Borealis 界面视图、卡片与对话框
│   │   ├── dashboard/ # 仪表盘主组件与速率曲线图
│   │   ├── homebrew/  # 自制软件商店与系统模块管理界面
│   │   └── style/     # 统一样式令牌与标题提示辅助
│   └── utils/         # 系统工具、多语言辅助、键盘布局、日志与错误报告
├── resources/         # 字体、图标、14 种语言本地化（i18n）、声音与 RomFS XML/资源
├── scripts/           # Switch libarchive 构建脚本与辅助工具
└── docs/              # 技术文档、架构方案与界面截图
    └── screenshots/   # 应用界面截图
```

---

## 📄 许可证

本项目根据 **GNU 通用公共许可证第 3 版（GNU General Public License v3.0，GPLv3）** 授权。完整许可证文本请参阅 [LICENSE](LICENSE)。

---

<div align="center">
  <sub>为 Nintendo Switch 自制软件社区倾情打造 ❤️</sub>
</div>
