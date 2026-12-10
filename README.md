<div align="center">
  <img src="assets/dota_helper_512.png" alt="DotaHelper" width="128" height="128" />
  <h1>DotaHelper v2.3 — Midway of Madness</h1>
  <p>
    <strong>English</strong> &nbsp;|&nbsp;
    <a href="README.ru.md">Русский</a> &nbsp;|&nbsp;
    <a href="README.zh-CN.md">简体中文</a> &nbsp;|&nbsp;
    <a href="README.zh-TW.md">繁體中文</a>
  </p>
  <p>
    <strong>Ultra-lightweight native C++20 real-time companion for Dota 2's PvE mode "Midway of Madness"</strong><br/>
    Instant Win32 desktop app (DirectWrite → GDI, ~1.6 MB, 0% GPU) + live mobile HUD on your phone over local Wi-Fi
  </p>
  <p>
    <a href="https://github.com/beanbo/DotaHelper/releases/latest">
      <img src="https://img.shields.io/badge/Download-DotaHelperSetup.exe-d4a54a?style=for-the-badge&logo=windows" alt="Download Installer" />
    </a>
    <img src="https://img.shields.io/badge/C%2B%2B20-Win32%20%2B%20DirectWrite-1b263b?style=for-the-badge" alt="C++20 Native" />
    <img src="https://img.shields.io/badge/Languages-EN%20%7C%20RU%20%7C%20%E7%AE%80%20%7C%20%E7%B9%81-6366f1?style=for-the-badge" alt="4 Languages" />
    <img src="https://img.shields.io/badge/Startup-16%20ms-10b981?style=for-the-badge" alt="16ms startup" />
    <img src="https://img.shields.io/badge/VAC-100%25%20Safe-10b981?style=for-the-badge" alt="VAC Safe" />
  </p>
</div>

---

## What's New in v2.3 (Full 4-Language Support + C++20 Native Engine)

- **Full multi-language localization (`English`, `Русский`, `简体中文`, `繁體中文`):** official Dota 2 VPK terminology for all **31 heroes**, **25 Antiques**, **239 items**, **186 Souvenirs**, **22 Tarots**, and **64 Strange Exchange blessings** — across the Win32 desktop app (DirectWrite CJK typography), Mobile Live HUD PWA, curated meta guides, AI Vision prompts, and the Inno Setup installer.
- **Automatic Windows locale detection + instant 1-click switcher:** auto-picks your Windows language on first launch, and switching language on either your PC or your phone immediately syncs both screens in real time over WebSocket.

### Native C++20 Architecture (v2.x vs Python v1.0)

The entire server, computer vision engine, networking, and desktop UI are written in **pure C++20** with zero Python, OpenCV, Electron, WebView2, or external DLLs (`DirectWrite → GDI DIB`, static CRT `/MT`, zero GPU context):

| Metric | v1.0 (Python + PyInstaller + WebView2) | **v2.x (Native C++20)** |
|---|---:|---:|
| **Executable size** | 220 MB (folder) | **~1.6 MB** (single `.exe`, 0 DLLs) |
| **Installer size** | 75.1 MB | **~15 MB** (mostly official Dota PNG icons) |
| **Time to first window frame** | ~4,300 ms (+450 ms WebView2) | **16.4 ms** (`~50 ms` click-to-screen) |
| **RAM usage (idle & in-game)** | 130–190 MB | **~48 MB** (including all CV templates) |
| **Idle CPU (Dota 2 closed)** | 0.1% | **0.0%** |
| **Gameplay frame analysis** | ~156 ms | **~29 ms** (AVX2+FMA SIMD) |
| **Static frame skip (frame-diff)** | ~156 ms | **< 0.5 ms** (instant skip) |

---

## Features

- **Instant 100% Local Analysis (No AI Key Required):** native C++20 AVX2/SIMD vision engine (supports **1080p 16:9**, 2K/4K, 16:10, and 21:9 ultrawide) detects your hero, allies, inventory, gold, lives, skill levels, shop columns (including **22% discounts**, **curses**, and **pin status 📌** with Pin / Keep / Unpin advice), Crumpy souvenir picks, all 3 **Augment** types, and 25+ NPC events (including multi-language Splashy stat parsing).
- **Up-to-Date Global Meta (EN + RU + CN NGA):** curated builds for all **31 heroes**, strictly craftable **25 Antiques** and **186 Souvenirs**, dynamic team composition balancing, 22% discount priority, skill build advisor, and interactive tap-to-inspect crafting trees.
- **Auto-Sync Strange Exchange (64 Blessings + 22 Unlockable Heroes):** simply open the Strange Exchange screen in Dota 2 — DotaHelper reads all 64 nodes in ~2 ms (**16:9, 16:10, and 21:9**, resilient to hover tooltips and resets), syncs your tree to Windows and your phone via WebSocket, warns you with a **free respec tip** if you invest in early trap branches, and gives step-by-step recommendations backed by 87,600+ runs (`esport.vision`, `r/DotA2`, RU guides, CN NGA).
- **Phone as Second Screen (Local Wi-Fi Only):** built-in QR code (no VPN or Tailscale), instant port `8210` check via Windows Firewall COM API (zero PowerShell spawn), and a one-click **Open Port 8210 for Phone** button.
- **Native Windows Experience:** multi-language installer (`DotaHelperSetup.exe`), desktop shortcut, system tray, optional Windows autostart, configurable scan interval (`0.5–3.0s`), and **one-click GitHub Releases auto-updates** (WinHTTP).
- **Optional `🧠` AI Vision Button:** send the current screen + full run context to OpenAI Vision via native WinHTTP (uses your own API key; everything else works 100% offline and free without a key).

---

## System Impact

> Measured on the compiled C++20 `DotaHelper.exe` against live Dota 2 gameplay frames (`1280×788`).  
> **Disk I/O:** `0 MB/s` (all frames stay in RAM). **GPU:** `0%` (DirectWrite → GDI DIB, no Direct2D/D3D, no overlays). **Dota 2 FPS impact:** `0%`.

| Mode / Scan Interval | CPU (16C/32T, Ryzen 9 7950X) | CPU (est. 6C/12T, i5 / R5) | RAM | GPU |
|---|---:|---:|---:|---:|
| **Idle (Dota 2 closed)** | **0.0%** | **0.0%** | ~48 MB | 0% |
| **3.0s** (lowest CPU) | **0.04%** *(peak 0.14%)* | **~0.1%** *(peak 0.35%)* | ~49 MB | 0% |
| **2.0s** (eco) | **0.06%** *(peak 0.22%)* | **~0.15%** *(peak 0.55%)* | ~49 MB | 0% |
| **1.5s** (balanced) | **0.08%** *(peak 0.29%)* | **~0.2%** *(peak 0.7%)* | ~49 MB | 0% |
| **1.0s (recommended)** | **0.12%** *(peak 0.43%)* | **~0.3%** *(peak 1.1%)* | ~50 MB | 0% |
| **0.5s** (max responsiveness) | **0.24%** *(peak 0.87%)* | **~0.6%** *(peak 2.2%)* | ~51 MB | 0% |

- *Typical* CPU accounts for built-in **frame-diff** skipping of static frames (<0.5 ms); *peak* assumes the shop changes every single tick.
- Cold window startup (`DwmFlush` first-frame): **16.4 ms** (~50 ms total from launch to visible window).

---

## Quick Start & Phone Setup

1. Download and run **[DotaHelperSetup.exe](https://github.com/beanbo/DotaHelper/releases/latest)** (installs per-user to `%LOCALAPPDATA%\Programs\DotaHelper` without admin privileges; automatically cleans up legacy v1 Python files on upgrade).
2. Open **DotaHelper** — the **📱 Phone & Network** tab displays your local **QR code** and port `8210` status right away.
3. If port `8210` is closed, click **🛡️ Open port 8210 for phone** (creates a Windows Firewall rule scoped strictly to Private/Home networks).
4. Scan the QR code with your phone camera (on the same Wi-Fi as your PC) and launch Dota 2!

> **Tip:** Tap *Add to Home Screen* on your phone to install the Live HUD as a fullscreen PWA, and tap `☀️` in the top-right to keep your phone screen awake during runs.

---

## Security & VAC Safety

**DotaHelper is 100% VAC-safe:**
- It **never reads Dota 2 process memory**, never injects DLLs, never modifies game files, and never draws overlays on top of the game window.
- It only uses standard Windows window capture (`BitBlt`), the exact same mechanism used by OBS Studio and Discord screen share.

---

## Building from Source (C++20)

Requires Visual Studio 2022 (with CMake + Ninja) and [Inno Setup 6](https://jrsoftware.org/isinfo.php):

```powershell
# Build the native C++20 binary (static CRT /MT, LTCG):
pwsh -NoProfile -File native\build.ps1 -Config Release

# Build the multi-language Windows installer (EN / RU / zh-CN / zh-TW):
& "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe" packaging\DotaHelper.iss

# (Optional) Re-extract 4-language DB & icons directly from Dota 2 VPK after a Valve patch:
pip install -r tools\requirements.txt
python -m tools.extract_db
python -m tools.extract_icons
```

Output binary: `native\build\Release\DotaHelper.exe` · Installer: `dist\installer\DotaHelperSetup.exe`.
