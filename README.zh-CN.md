<div align="center">
  <img src="assets/dota_helper_512.png" alt="DotaHelper" width="128" height="128" />
  <h1>DotaHelper v2.3 — 迷乱奇境实时助手</h1>
  <p>
    <a href="README.md">English</a> &nbsp;|&nbsp;
    <a href="README.ru.md">Русский</a> &nbsp;|&nbsp;
    <strong>简体中文</strong> &nbsp;|&nbsp;
    <a href="README.zh-TW.md">繁體中文</a>
  </p>
  <p>
    <strong>专为 Dota 2 PvE 模式「迷乱奇境」打造的超轻量原生 C++20 实时攻略助手</strong><br/>
    毫秒级启动 Win32 桌面端（DirectWrite → GDI，约 1.6 MB，0% GPU）+ 局域网手机端实时 HUD
  </p>
  <p>
    <a href="https://github.com/beanbo/DotaHelper/releases/latest">
      <img src="https://img.shields.io/badge/下载安装包-DotaHelperSetup.exe-d4a54a?style=for-the-badge&logo=windows" alt="下载安装程序" />
    </a>
    <img src="https://img.shields.io/badge/C%2B%2B20-Win32%20%2B%20DirectWrite-1b263b?style=for-the-badge" alt="C++20 原生" />
    <img src="https://img.shields.io/badge/支持语言-EN%20%7C%20RU%20%7C%20%E7%AE%80%20%7C%20%E7%B9%81-6366f1?style=for-the-badge" alt="四语言支持" />
    <img src="https://img.shields.io/badge/启动速度-16%20ms-10b981?style=for-the-badge" alt="16ms 启动" />
    <img src="https://img.shields.io/badge/VAC-100%25%20安全-10b981?style=for-the-badge" alt="VAC 安全" />
  </p>
</div>

---

## v2.3 更新亮点（完整四语言支持 + 纯原生 C++20 引擎）

- **完整四语言本地化（`English`、`Русский`、`简体中文`、`繁體中文`）：** 直接从 Dota 2 官方 VPK 提取全部 **31 位英雄**、**25 件古董**、**239 件物品**、**186 个纪念品**、**22 张塔罗牌**与 **64 个奇特交换天赋节点**的官方中文译名——完整覆盖 Windows 桌面端（DirectWrite 微软雅黑渲染）、手机实时 HUD、版本主流出装攻略、AI 视觉提示词与 Inno Setup 多语言安装向导。
- **自动识别系统语言 + 一键双端同步切换：** 首次启动自动匹配 Windows 系统语言；在电脑端或手机端切换语言后，两端界面通过 WebSocket 即时同步更新。

### 原生 C++20 性能对比（v2.x vs Python v1.0）

后端服务、图像识别引擎、网络通信与桌面界面全部使用**纯 C++20** 重写，不依赖 Python、OpenCV、Electron、WebView2 或任何外部 DLL（采用 `DirectWrite → GDI DIB` 渲染、静态 CRT `/MT`、零 GPU 上下文）：

| 性能指标 | v1.0（Python + PyInstaller + WebView2） | **v2.x（原生 C++20）** |
|---|---:|---:|
| **主程序体积** | 220 MB（整个文件夹） | **约 1.6 MB**（单 `.exe`，0 个外部 DLL） |
| **安装包体积** | 75.1 MB | **约 15 MB**（其中 13 MB 为官方 Dota 图标） |
| **窗口首帧渲染时间** | 约 4,300 ms（+450 ms WebView2） | **16.4 ms**（点击到显示仅约 `50 ms`） |
| **内存占用（待机与游戏中）** | 130–190 MB | **约 48 MB**（含全部图像模板） |
| **待机 CPU（未开 Dota 2）** | 0.1% | **0.0%** |
| **战斗帧识别耗时** | 约 156 ms | **约 29 ms**（AVX2+FMA SIMD 加速） |
| **静止画面跳过（帧差检测）** | 约 156 ms | **< 0.5 ms**（瞬间跳过） |

---

## 核心功能

- **零延迟纯本地识别（无需 AI 密钥与付费）：** 原生 C++20 AVX2/SIMD 视觉引擎（适配 **1080p 16:9**、2K/4K、16:10 与 21:9 带鱼屏）自动识别英雄、队友、物品栏、金币、生命值、技能等级、商店商品（含 **22% 折扣**、**诅咒**与**固定状态 📌** 及「固定 / 保持 / 取消固定」建议）、炸毛怪纪念品三选一、全部 3 类**随机强化**以及 25+ 种 NPC 事件。
- **同步全球高难主流攻略（CN NGA + Reddit + RU）：** 内置全部 **31 位英雄**的高胜率出装、严格按英雄物品池过滤的 **25 件古董**与 **186 个纪念品**、根据队友阵容动态调整前排/输出定位、优先吃满 22% 折扣、技能加点推荐以及点击可查看的完整可视化合成树。
- **「奇特交换」自动读取（64 个天赋节点 + 22 位解锁英雄）：** 在 Dota 2 中打开奇特交换界面，DotaHelper 仅需约 2 ms 即可自动读取全部 64 个节点（支持 **16:9 / 16:10 / 21:9**，无视鼠标悬停弹窗），通过 WebSocket 同步至桌面端与手机端；若误点了前期陷阱分支会自动给出**免费洗点建议**，并基于 87,600+ 局大数据（NGA、`esport.vision`、`r/DotA2`）提供分阶段最优加点路线。
- **手机秒变第二副屏（仅限本地 Wi-Fi）：** 原生生成二维码（无需 Tailscale 或 VPN），通过 Windows 防火墙 COM API 瞬间检测 `8210` 端口状态，支持一键**「为手机开放 8210 端口」**。
- **原生 Windows 体验：** 多语言安装程序（`DotaHelperSetup.exe`）、桌面快捷方式、系统托盘常驻、可选开机自启、自定义扫描频率（`0.5–3.0 秒`）以及基于 WinHTTP 的 **GitHub Releases 一键自动更新**。
- **可选 `🧠` AI 深度分析按钮：** 将当前游戏画面与完整对局上下文发送给 OpenAI Vision（需自行填写 API Key；不填密钥时全部核心功能依然 100% 本地免费运行）。

---

## 系统资源占用实测

> 以上数据来自已编译的 C++20 `DotaHelper.exe` 在真实 Dota 2 实机画面（`1280×788`）下的实测结果。  
> **磁盘读写：** `0 MB/s`（全程在内存中处理）。**显卡占用（GPU）：** `0%`（DirectWrite → GDI DIB，无 Direct2D/D3D，无游戏内浮窗）。**对 Dota 2 帧率影响：** `0%`。

| 运行模式 / 扫描间隔 | CPU（16 核 32 线程，Ryzen 9 7950X） | CPU（估算 6 核 12 线程，i5 / R5） | 内存 (RAM) | GPU |
|---|---:|---:|---:|---:|
| **待机（Dota 2 未运行）** | **0.0%** | **0.0%** | 约 48 MB | 0% |
| **3.0 秒**（最低占用） | **0.04%** *（峰值 0.14%）* | **约 0.1%** *（峰值 0.35%）* | 约 49 MB | 0% |
| **2.0 秒**（节能） | **0.06%** *（峰值 0.22%）* | **约 0.15%** *（峰值 0.55%）* | 约 49 MB | 0% |
| **1.5 秒**（均衡） | **0.08%** *（峰值 0.29%）* | **约 0.2%** *（峰值 0.7%）* | 约 49 MB | 0% |
| **1.0 秒（推荐）** | **0.12%** *（峰值 0.43%）* | **约 0.3%** *（峰值 1.1%）* | 约 50 MB | 0% |
| **0.5 秒**（极速响应） | **0.24%** *（峰值 0.87%）* | **约 0.6%** *（峰值 2.2%）* | 约 51 MB | 0% |

---

## 安装与连接手机

1. 下载并运行 **[DotaHelperSetup.exe](https://github.com/beanbo/DotaHelper/releases/latest)**（默认安装至 `%LOCALAPPDATA%\Programs\DotaHelper`，无需管理员权限；从 v1.0 升级会自动清理旧版 Python 文件）。
2. 启动 **DotaHelper**，在 **「📱 手机与网络」** 页面即可看到本地 **二维码** 与 `8210` 端口状态。
3. 如提示端口未开放，点击 **「🛡️ 为手机开放 8210 端口」**（防火墙规则仅限家庭/专用局域网）。
4. 手机连接与电脑相同的 Wi-Fi，扫码打开网页，再启动 Dota 2 即可自动同步！

> **小技巧：** 在手机浏览器中点击 *「添加到主屏幕」*（PWA 全屏模式），并点亮右上角的 `☀️` 按钮即可防止对局中途息屏。

---

## 安全性与 VAC 说明

**DotaHelper 对 VAC 100% 安全：**
- 本程序**绝不读取 Dota 2 进程内存**、绝不注入 DLL、绝不修改游戏文件，也不会在游戏窗口上绘制任何覆盖层。
- 仅调用 Windows 标准窗口截屏接口 `BitBlt`（与 OBS Studio、Discord 屏幕共享原理完全相同）。

---

## 从源码编译（C++20）

需要安装 Visual Studio 2022（含 CMake + Ninja）与 [Inno Setup 6](https://jrsoftware.org/isinfo.php)：

```powershell
# 编译原生 C++20 主程序（静态 CRT /MT，LTCG）：
pwsh -NoProfile -File native\build.ps1 -Config Release

# 打包多语言 Windows 安装程序（EN / RU / 简体中文 / 繁體中文）：
& "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe" packaging\DotaHelper.iss

# （可选）Valve 更新补丁后，从本地 Dota 2 VPK 重新提取四语言数据库与图标：
pip install -r tools\requirements.txt
python -m tools.extract_db
python -m tools.extract_icons
```

编译产物：`native\build\Release\DotaHelper.exe` · 安装包：`dist\installer\DotaHelperSetup.exe`。
