<div align="center">
  <img src="assets/dota_helper_512.png" alt="DotaHelper" width="128" height="128" />
  <h1>DotaHelper v2.7 — Midway of Madness</h1>
  <p>
    <strong>English</strong> &nbsp;|&nbsp;
    <a href="README.ru.md">Русский</a> &nbsp;|&nbsp;
    <a href="README.zh-CN.md">简体中文</a> &nbsp;|&nbsp;
    <a href="README.zh-TW.md">繁體中文</a>
  </p>
  <p>
    <strong>Ultra-lightweight native C++20 real-time companion for Dota 2's PvE mode "Midway of Madness"</strong><br/>
    Instant Win32 desktop app (DirectWrite → GDI, about 2.4 MiB) + live mobile HUD on your phone over local Wi-Fi
  </p>
  <p>
    <a href="https://github.com/beanbo/DotaHelper/releases/latest">
      <img src="https://img.shields.io/badge/Download-DotaHelperSetup.exe-d4a54a?style=for-the-badge&logo=windows" alt="Download Installer" />
    </a>
    <img src="https://img.shields.io/badge/C%2B%2B20-Win32%20%2B%20DirectWrite-1b263b?style=for-the-badge" alt="C++20 Native" />
    <img src="https://img.shields.io/badge/Languages-EN%20%7C%20RU%20%7C%20%E7%AE%80%20%7C%20%E7%B9%81-6366f1?style=for-the-badge" alt="4 Languages" />
  </p>
</div>

---

## What's New in v2.7

- **Hero Challenge Tracker (All 31 Heroes, D5+):** auto-reads Valve's 31-hero Achievement tooltip in Strange Exchange (resolution- and language-independent), auto-records new D5+ victories, and highlights uncompleted heroes right on the **Hero Pick** overlay and mobile Live HUD (`★ NEW!` / `✓ DONE` + progress `X/31`).
- **Tall / Cursed Scroll & Shop OCR Overhaul (4 Full Match Audits):** dynamically scans tall 8-line & multi-line `RARE` scrolls (stopping cleanly at the gold bottom border so `Whirling Axes` scrolls and pushed-down LTO #2 offers are always captured), fixes darker emerald `▼` discount arrows (`Vladmir's Offering`), separates plain unaffordable red prices from `▲` markup, recognizes bright green `OWNED` labels (`Talisman of Evasion`), suppresses dark-teal hover tooltips over LTOs and yellow chat text `legendary` false positives, and matches `.DualAbility` split icons + cursed red-eye augments.
- **Cooldown & Ally-Inspection Vision Hardening:** recovers thin anti-aliased cooldown digits (`'7'` on `Phase Boots` / `Slippers of the Abyss`, `Admiral's Cutlass`), diagonal ready-glare (`Ballista`), toggled INT `Treads of Ermacor` / `Vambrace`, and 88×64 `Frostburn Skull` souvenirs; catches dead & Immortal-skinned ally inspections (`Oracle`), eliminates arena-floor phantom souvenirs, preserves desaturated hearts (`S~51`), and protects skill pips while dead.
- **Smarter Pin & Event Advice:** pinned pool-upgrade intermediates and ready-to-combine columns never emit bogus `UNPIN` badges, and single-card Smuggler / combat forest dark bands never trigger false `event_choice` overlays.

### Native C++20 Architecture (v2.x vs Python v1.0)

The entire server, computer vision engine, networking, and desktop UI are written in **pure C++20** with zero Python, OpenCV, Electron, WebView2, or external DLLs (`DirectWrite → GDI DIB`, static CRT `/MT`, zero GPU context):

| Metric | v1.0 (Python + PyInstaller + WebView2) | **v2.x (Native C++20)** |
|---|---:|---:|
| **Executable size** | 220 MB (folder) | **about 2.4 MiB** (single `.exe`, 0 DLLs) |
| **Installer size** | 75.1 MB | **~15 MB** (mostly official Dota PNG icons) |
| **Time to first window frame** | ~4,300 ms (+450 ms WebView2) | **16.4 ms** (`historical click-to-screen estimate) |
| **RAM usage (idle & in-game)** | 130–190 MB | **~48 MB** (including all CV templates) |
| **Idle CPU (Dota 2 closed)** | 0.1% | **0.0%** |
| **Gameplay frame analysis** | ~156 ms | **~29 ms** (AVX2+FMA SIMD) |
| **Static frame skip (frame-diff)** | ~156 ms | **< 0.5 ms** (instant skip) |

---

## Features

- **Instant 100% Local Analysis (No AI Key Required):** native C++20 AVX2/SIMD vision engine (supports **1080p 16:9**, 2K/4K, 16:10, and 21:9 ultrawide) detects your hero, allies, inventory, gold, lives, skill levels, shop columns (including **22% discounts**, **curses**, and **pin status 📌** with Pin / Keep / Unpin advice), Crumpy souvenir picks, all 3 **Augment** types, and 25+ NPC events (including multi-language Splashy stat parsing).
- **Builds and shop.** Starter plans for all **31 heroes** use in-game pools and [winning run data](https://sweetdotahub.ru/balagan/) as of December 14, 2026. Standalone augments and paid souvenirs appear under the shop advice. Component scoring compares price, curse, ability and recognized stat. Check the exact roll and open sockets in game. The catalog includes 25 Antiques and 186 souvenir records, 184 of which occur in hero pools.
- **Auto-Sync Strange Exchange (64 Blessings + 22 Unlockable Heroes):** simply open the Strange Exchange screen in Dota 2 — DotaHelper reads all 64 nodes in ~2 ms (**16:9, 16:10, and 21:9**, resilient to hover tooltips and resets), syncs your tree to Windows and your phone via WebSocket, warns you with a **free respec tip** if you invest in early trap branches, and gives step-by-step recommendations backed by 87,600+ runs (`esport.vision`, `r/DotA2`, RU guides, CN NGA).
- **Phone as Second Screen (Local Wi-Fi Only):** built-in QR code (no VPN or Tailscale), instant port `8210` check via Windows Firewall COM API (zero PowerShell spawn), and a one-click **Open Port 8210 for Phone** button.
- **Native Windows Experience:** multi-language installer (`DotaHelperSetup.exe`), desktop shortcut, system tray, optional Windows autostart, configurable scan interval (`0.5–3.0s`), and **automatic update checks on GitHub Releases** (WinHTTP).
- **Optional `🧠` AI Vision Button:** send the current screen + full run context to OpenAI Vision via native WinHTTP (uses your own API key; everything else works 100% offline and free without a key).

---

## System Impact

> Live analysis processes pixels in memory. An accepted state change writes the run JSON; a manual scan also writes a JPEG. CPU and frame timings below are historical measurements on 1280×788 frames, not a current FPS benchmark.


| Mode / Scan Interval | CPU (16C/32T, Ryzen 9 7950X) | CPU (est. 6C/12T, i5 / R5) | RAM | GPU |
|---|---:|---:|---:|---:|
| **Idle (Dota 2 closed)** | **0.0%** | **0.0%** | ~48 MB | 0% |
| **3.0s** (lowest CPU) | **0.04%** *(peak 0.14%)* | **~0.1%** *(peak 0.35%)* | ~49 MB | 0% |
| **2.0s** (eco) | **0.06%** *(peak 0.22%)* | **~0.15%** *(peak 0.55%)* | ~49 MB | 0% |
| **1.5s** (balanced) | **0.08%** *(peak 0.29%)* | **~0.2%** *(peak 0.7%)* | ~49 MB | 0% |
| **1.0s (recommended)** | **0.12%** *(peak 0.43%)* | **~0.3%** *(peak 1.1%)* | ~50 MB | 0% |
| **0.5s** (max responsiveness) | **0.24%** *(peak 0.87%)* | **~0.6%** *(peak 2.2%)* | ~51 MB | 0% |

- *Typical* CPU accounts for built-in **frame-diff** skipping of static frames (<0.5 ms); *peak* assumes the shop changes every single tick.
- The historical 16.4 ms window timer starts in the window constructor and ends after the first `DwmFlush`. Process startup and settings loading precede this interval.

---

## Quick Start & Phone Setup

1. Download and run **[DotaHelperSetup.exe](https://github.com/beanbo/DotaHelper/releases/latest)** (installs per-user to `%LOCALAPPDATA%\Programs\DotaHelper` without admin privileges; automatically cleans up legacy v1 Python files on upgrade).
2. Open **DotaHelper** — the **📱 Phone & Network** tab displays your local **QR code** and port `8210` status right away.
3. If port `8210` is closed, click **🛡️ Open port 8210 for phone** (creates a Windows Firewall rule scoped strictly to Private/Home networks).
4. On the phone, scan the QR code or open the displayed address on the same Wi-Fi. The live HUD opens immediately.

> The LAN HUD works over HTTP. Screen Wake Lock and service workers require a secure origin on the phone. The settings panel shows availability.

---

## Windows capture

Live recognition uses the visible game region. Manual game scans target the Dota window. Capturing the primary monitor requires an explicit monitor setting. Enter or remove the AI key on the desktop; Windows protects it with DPAPI.

---

## Building from Source (C++20)

Requires Visual Studio 2022 (with CMake + Ninja) and [Inno Setup 6](https://jrsoftware.org/isinfo.php):

For a complete installer, install Dota 2 with the Dark Carnival files, Python 3.11+ with Pillow and the Microsoft YaHei/JhengHei fonts. The packaging script builds Release, validates all data including four OCR banks and publishes the selected snapshot. Automatic updates require an Authenticode signature matching this executable and an official release asset with a SHA-256 digest. Unsigned builds can be updated from the Releases page.

```powershell
python -m pip install -r tools/requirements.txt
pwsh -NoProfile -File packaging/build.ps1
```

For a signed release, pass `-SigningThumbprint` with the thumbprint of your Windows code-signing certificate. The script signs and verifies both the executable and the installer. `-TimestampUrl` accepts an RFC 3161 service.

Output binary: `native\build\Release\DotaHelper.exe` · Installer: `dist\installer\DotaHelperSetup.exe`.
