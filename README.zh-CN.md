<div align="center">
  <img src="assets/dota_helper_512.png" alt="DotaHelper" width="128" height="128" />
  <h1>DotaHelper v2.5 — 迷乱奇境实时助手</h1>
  <p>
    <a href="README.md">English</a> &nbsp;|&nbsp;
    <a href="README.ru.md">Русский</a> &nbsp;|&nbsp;
    <strong>简体中文</strong> &nbsp;|&nbsp;
    <a href="README.zh-TW.md">繁體中文</a>
  </p>
  <p>
    <strong>专为 Dota 2 PvE 模式「迷乱奇境」打造的超轻量原生 C++20 实时攻略助手</strong><br/>
    毫秒级启动 Win32 桌面端（DirectWrite → GDI，约 2.4 MiB）+ 局域网手机端实时 HUD
  </p>
  <p>
    <a href="https://github.com/beanbo/DotaHelper/releases/latest">
      <img src="https://img.shields.io/badge/下载安装包-DotaHelperSetup.exe-d4a54a?style=for-the-badge&logo=windows" alt="下载安装程序" />
    </a>
    <img src="https://img.shields.io/badge/C%2B%2B20-Win32%20%2B%20DirectWrite-1b263b?style=for-the-badge" alt="C++20 原生" />
    <img src="https://img.shields.io/badge/支持语言-EN%20%7C%20RU%20%7C%20%E7%AE%80%20%7C%20%E7%B9%81-6366f1?style=for-the-badge" alt="四语言支持" />
    <img src="https://img.shields.io/badge/启动速度-16%20ms-10b981?style=for-the-badge" alt="16ms 启动" />
  </p>
</div>

---

## v2.5 更新亮点

- **60 FPS 全 6 个小游戏实时助手：** 为**神秘箱子**、**英雄炮弹**（提前量准星 + 连击 + 红鸭安全偏移）、**滚球杂技**（炸弹倒计时/安全区/强风提示）、**独轮车**（香蕉预警与冷却）、**走钢丝**（5s 背后飞刀与 15–35s 生命窗口）及**大乱斗**提供实时追踪与鼠标穿透悬浮层。
- **游戏内悬浮建议层：** 直接在 Dota 2 画面上标注商店必买/限时特惠/锁定建议、纪念品与 NPC 事件首选、3×3 强化镶孔及加点提示（Windows 10 2004+ / Windows 11 自动防录屏捕获）。
- **收藏猎手与战绩统计（进度标签页）：** 自动追踪全部 **28 项成就**、**31 位英雄通关**、**25 件古董**与 **186 个纪念品**，支持「收藏猎手」高亮模式与个人局次胜率统计。
- **全面稳定性加固（51 项修复）：** 切屏 Alt-Tab 不断局、修复手机端 4 标签底栏与 iOS 顶部安全区、消除空闲 WebSocket 刷新、修复多路线合成配方（`Apex`/`Trident`/`Vambrace`/`Power Treads`）与最后 1 命事件判断、加固录屏隐私保护并清除数据库中的原始 HTML 标签。

### 原生 C++20 性能对比（v2.x vs Python v1.0）

后端服务、图像识别引擎、网络通信与桌面界面全部使用**纯 C++20** 重写，不依赖 Python、OpenCV、Electron、WebView2 或任何外部 DLL（采用 `DirectWrite → GDI DIB` 渲染、静态 CRT `/MT`、零 GPU 上下文）：

| 性能指标 | v1.0（Python + PyInstaller + WebView2） | **v2.x（原生 C++20）** |
|---|---:|---:|
| **主程序体积** | 220 MB（整个文件夹） | **约 2.4 MiB**（单 `.exe`，0 个外部 DLL） |
| **安装包体积** | 75.1 MB | **约 15 MB**（其中 13 MB 为官方 Dota 图标） |
| **窗口首帧渲染时间** | 约 4,300 ms（+450 ms WebView2） | **16.4 ms**（点击到显示仅约 `50 ms`） |
| **内存占用（待机与游戏中）** | 130–190 MB | **约 48 MB**（含全部图像模板） |
| **待机 CPU（未开 Dota 2）** | 0.1% | **0.0%** |
| **战斗帧识别耗时** | 约 156 ms | **约 29 ms**（AVX2+FMA SIMD 加速） |
| **静止画面跳过（帧差检测）** | 约 156 ms | **< 0.5 ms**（瞬间跳过） |

---

## 核心功能

- **零延迟纯本地识别（无需 AI 密钥与付费）：** 原生 C++20 AVX2/SIMD 视觉引擎（适配 **1080p 16:9**、2K/4K、16:10 与 21:9 带鱼屏）自动识别英雄、队友、物品栏、金币、生命值、技能等级、商店商品（含 **22% 折扣**、**诅咒**与**固定状态 📌** 及「固定 / 保持 / 取消固定」建议）、炸毛怪纪念品三选一、全部 3 类**随机强化**以及 25+ 种 NPC 事件。
- **出装与商店。** 全部 **31 位英雄**的基础出装参考游戏物品池和截至 2026 年 12 月 14 日的[通关记录](https://sweetdotahub.ru/balagan/)。商店建议下方显示独立强化和付费纪念品。配件评分考虑价格、诅咒、技能及识别到的属性。具体数值和可用插槽请在游戏中确认。目录包含 25 件古董和 186 条纪念品记录，其中 184 件在英雄池中。
- **「奇特交换」自动读取（64 个天赋节点 + 22 位解锁英雄）：** 在 Dota 2 中打开奇特交换界面，DotaHelper 仅需约 2 ms 即可自动读取全部 64 个节点（支持 **16:9 / 16:10 / 21:9**，无视鼠标悬停弹窗），通过 WebSocket 同步至桌面端与手机端；若误点了前期陷阱分支会自动给出**免费洗点建议**，并基于 87,600+ 局大数据（NGA、`esport.vision`、`r/DotA2`）提供分阶段最优加点路线。
- **手机秒变第二副屏（仅限本地 Wi-Fi）：** 原生生成二维码（无需 Tailscale 或 VPN），通过 Windows 防火墙 COM API 瞬间检测 `8210` 端口状态，支持一键**「为手机开放 8210 端口」**。
- **原生 Windows 体验：** 多语言安装程序（`DotaHelperSetup.exe`）、桌面快捷方式、系统托盘常驻、可选开机自启、自定义扫描频率（`0.5–3.0 秒`），并通过 WinHTTP **自动检查 GitHub Releases 更新**。
- **可选 `🧠` AI 深度分析按钮：** 将当前游戏画面与完整对局上下文发送给 OpenAI Vision（需自行填写 API Key；不填密钥时全部核心功能依然 100% 本地免费运行）。

---

## 系统资源占用实测

> 实时分析在内存中处理像素。状态变化会写入 JSON，手动扫描还会保存 JPEG。下表为 1280×788 画面的历史 CPU 测量数据，当前版本的游戏 FPS 尚未测量。


- 历史记录 16.4 ms 为窗口构造到首次 DwmFlush 的时间。进程启动和设置加载在计时之前。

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
4. 手机连接同一 Wi-Fi 后，扫描二维码或打开显示的地址，即可直接进入实时 HUD。

> 局域网 HUD 可以使用 HTTP。保持屏幕常亮和 service worker 需要手机浏览器的安全源；设置页会显示可用性。

---

## Windows 画面捕获

实时检测读取可见的游戏区域，手动扫描捕获 Dota 窗口。捕获主显示器须明确选择该模式。AI 密钥在桌面端管理，由 Windows DPAPI 保护。

---

## 从源码编译（C++20）

需要安装 Visual Studio 2022（含 CMake + Ninja）与 [Inno Setup 6](https://jrsoftware.org/isinfo.php)：

完整安装包需要已安装的 Dota 2 Dark Carnival 文件、Python 3.11+、Pillow 和 Microsoft YaHei/JhengHei 字体。打包脚本编译 Release，验证包括四种 OCR 模板在内的完整资源。自动更新只运行具有官方 SHA-256 且 Authenticode 签名与当前程序相符的安装包。未签名版本可通过 Releases 页面更新。

```powershell
python -m pip install -r tools/requirements.txt
pwsh -NoProfile -File packaging/build.ps1
```

签名发布时可用 `-SigningThumbprint` 指定 Windows 代码签名证书。脚本签名并验证程序和安装包。`-TimestampUrl` 可指定 RFC 3161 时间戳服务。

编译产物：`native\build\Release\DotaHelper.exe` · 安装包：`dist\installer\DotaHelperSetup.exe`。
