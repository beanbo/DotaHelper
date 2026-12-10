<div align="center">
  <img src="assets/dota_helper_512.png" alt="DotaHelper" width="128" height="128" />
  <h1>DotaHelper v2.3 — 瘋狂遊樂園即時助手</h1>
  <p>
    <a href="README.md">English</a> &nbsp;|&nbsp;
    <a href="README.ru.md">Русский</a> &nbsp;|&nbsp;
    <a href="README.zh-CN.md">简体中文</a> &nbsp;|&nbsp;
    <strong>繁體中文</strong>
  </p>
  <p>
    <strong>專為 Dota 2 PvE 模式「瘋狂遊樂園」打造的超輕量原生 C++20 即時攻略助手</strong><br/>
    毫秒級啟動 Win32 桌面程式（DirectWrite → GDI，約 1.6 MB，0% GPU）+ 區域網路手機端即時 HUD
  </p>
  <p>
    <a href="https://github.com/beanbo/DotaHelper/releases/latest">
      <img src="https://img.shields.io/badge/下載安裝檔-DotaHelperSetup.exe-d4a54a?style=for-the-badge&logo=windows" alt="下載安裝程式" />
    </a>
    <img src="https://img.shields.io/badge/C%2B%2B20-Win32%20%2B%20DirectWrite-1b263b?style=for-the-badge" alt="C++20 原生" />
    <img src="https://img.shields.io/badge/支援語言-EN%20%7C%20RU%20%7C%20%E7%AE%80%20%7C%20%E7%B9%81-6366f1?style=for-the-badge" alt="四語言支援" />
    <img src="https://img.shields.io/badge/啟動速度-16%20ms-10b981?style=for-the-badge" alt="16ms 啟動" />
    <img src="https://img.shields.io/badge/VAC-100%25%20安全-10b981?style=for-the-badge" alt="VAC 安全" />
  </p>
</div>

---

## v2.3 更新重點（完整四語言支援 + 純原生 C++20 引擎）

- **完整四語言在地化（`English`、`Русский`、`简体中文`、`繁體中文`）：** 直接從 Dota 2 官方 VPK 提取全部 **31 位英雄**、**25 件古董**、**239 件物品**、**186 個紀念品**、**22 張塔羅牌**與 **64 個奇異交換天賦節點**的官方繁體譯名——完整涵蓋 Windows 桌面端（DirectWrite 微軟正黑體渲染）、手機即時 HUD、版本主流出裝攻略、AI 視覺提示詞與 Inno Setup 多語言安裝精靈。
- **自動偵測系統語言 + 一鍵雙端即時同步：** 首次啟動自動依據 Windows 系統地區選擇語言；在電腦或手機切換語言時，雙方介面會透過 WebSocket 立即同步更新。

### 原生 C++20 效能對比（v2.x vs Python v1.0）

後端服務、電腦視覺辨識、網路通訊與桌面介面皆以**純 C++20** 重寫，完全不依賴 Python、OpenCV、Electron、WebView2 或任何外部 DLL（採用 `DirectWrite → GDI DIB` 渲染、靜態 CRT `/MT`、零 GPU 上下文）：

| 效能指標 | v1.0（Python + PyInstaller + WebView2） | **v2.x（原生 C++20）** |
|---|---:|---:|
| **主程式體積** | 220 MB（資料夾） | **約 1.6 MB**（單一 `.exe`，0 個外部 DLL） |
| **安裝檔體積** | 75.1 MB | **約 15 MB**（其中 13 MB 為官方 Dota 圖示） |
| **視窗首幀繪製時間** | 約 4,300 ms（+450 ms WebView2） | **16.4 ms**（點擊到顯示僅約 `50 ms`） |
| **記憶體用量（待機與遊戲中）** | 130–190 MB | **約 48 MB**（含全部視覺模板） |
| **待機 CPU（Dota 2 未開啟）** | 0.1% | **0.0%** |
| **戰鬥畫面分析耗時** | 約 156 ms | **約 29 ms**（AVX2+FMA SIMD 加速） |
| **靜止畫面跳過（影格差異檢測）** | 約 156 ms | **< 0.5 ms**（瞬間跳過） |

---

## 核心功能

- **零延遲純本機分析（免 AI 金鑰、完全免費）：** 原生 C++20 AVX2/SIMD 視覺引擎（支援 **1080p 16:9**、2K/4K、16:10 與 21:9 超寬螢幕）自動辨識英雄、隊友、物品欄、金幣、生命值、技能等級、商店商品（含 **22% 折扣**、**詛咒**與**釘選狀態 📌** 及「釘選 / 保持 / 取消釘選」建議）、小皮紀念品三選一、全部 3 種**隨機強化**以及 25+ 種 NPC 事件。
- **同步全球高難度主流攻略（NGA + Reddit + RU）：** 內建全部 **31 位英雄**的高勝率出裝、嚴格符合英雄物品池的 **25 件古董**與 **186 個紀念品**、依據隊友陣容動態調整坦度/輸出定位、優先吃滿 22% 折扣、技能加點建議與點擊展開的視覺化合成樹。
- **「奇異交換」自動讀取（64 個天賦節點 + 22 位可解鎖英雄）：** 只要在 Dota 2 開啟奇異交換畫面，DotaHelper 僅需約 2 ms 即可自動讀取全部 64 個節點（支援 **16:9 / 16:10 / 21:9**，不受滑鼠懸停提示影響），透過 WebSocket 同步到 Windows 與手機；若誤點前期陷阱分支會主動提示**免費洗點建議**，並依據 87,600+ 場對戰數據（`esport.vision`、`r/DotA2`、NGA）提供分階段最佳加點路線。
- **手機化身第二螢幕（僅限本機 Wi-Fi）：** 原生產生 QR 碼（免 Tailscale 或 VPN），透過 Windows 防火牆 COM API 即時檢查 `8210` 連接埠狀態，支援一鍵**「為手機開啟 8210 連接埠」**。
- **原生 Windows 體驗：** 多語言安裝程式（`DotaHelperSetup.exe`）、桌面捷徑、系統匣常駐、可選開機自啟、自訂掃描間隔（`0.5–3.0 秒`）以及基於 WinHTTP 的 **GitHub Releases 一鍵自動更新**。
- **選配 `🧠` AI 深度分析按鈕：** 將目前畫面與完整對戰脈絡傳送給 OpenAI Vision（需填入自己的 API Key；未填金鑰時所有核心功能皆 100% 本機免費運作）。

---

## 系統資源實測

> 所有數據皆為編譯後的 C++20 `DotaHelper.exe` 於真實 Dota 2 實機畫面（`1280×788`）下實測所得。  
> **磁碟讀寫：** `0 MB/s`（所有畫面皆在記憶體內處理）。**顯示卡（GPU）：** `0%`（DirectWrite → GDI DIB，無 Direct2D/D3D、無遊戲覆蓋層）。**對 Dota 2 FPS 影響：** `0%`。

| 模式 / 掃描間隔 | CPU（16 核 32 執行緒，Ryzen 9 7950X） | CPU（估算 6 核 12 執行緒，i5 / R5） | 記憶體 (RAM) | GPU |
|---|---:|---:|---:|---:|
| **待機（Dota 2 未執行）** | **0.0%** | **0.0%** | 約 48 MB | 0% |
| **3.0 秒**（最低負載） | **0.04%** *（峰值 0.14%）* | **約 0.1%** *（峰值 0.35%）* | 約 49 MB | 0% |
| **2.0 秒**（節能） | **0.06%** *（峰值 0.22%）* | **約 0.15%** *（峰值 0.55%）* | 約 49 MB | 0% |
| **1.5 秒**（均衡） | **0.08%** *（峰值 0.29%）* | **約 0.2%** *（峰值 0.7%）* | 約 49 MB | 0% |
| **1.0 秒（推薦）** | **0.12%** *（峰值 0.43%）* | **約 0.3%** *（峰值 1.1%）* | 約 50 MB | 0% |
| **0.5 秒**（極速回應） | **0.24%** *（峰值 0.87%）* | **約 0.6%** *（峰值 2.2%）* | 約 51 MB | 0% |

---

## 安裝與手機連線

1. 下載並執行 **[DotaHelperSetup.exe](https://github.com/beanbo/DotaHelper/releases/latest)**（安裝於 `%LOCALAPPDATA%\Programs\DotaHelper`，無需系統管理員權限；從 v1.0 升級時會自動清除舊版 Python 檔案）。
2. 開啟 **DotaHelper**，於 **「📱 手機與網路」** 分頁即可看到本機 **QR 碼** 與 `8210` 連接埠狀態。
3. 若連接埠未開啟，點擊 **「🛡️ 為手機開啟 8210 連接埠」**（防火牆規則僅限家用／私人網路）。
4. 確認手機與電腦連上同一個 Wi-Fi，掃描 QR 碼並啟動 Dota 2 即可開始使用！

> **小提示：** 在手機瀏覽器點擊 *「加入主畫面」*（PWA 全螢幕模式），並開啟右上角的 `☀️` 按鈕，即可在遊戲期間保持螢幕常亮。

---

## 安全性與 VAC 聲明

**DotaHelper 對 VAC 100% 安全：**
- 本程式**絕不讀取 Dota 2 處理程序記憶體**、不注入 DLL、不修改任何遊戲檔案，也不會在遊戲視窗上方繪製覆蓋層。
- 僅使用 Windows 標準視窗擷取 API `BitBlt`（與 OBS Studio 及 Discord 螢幕分享機制完全相同）。

---

## 從原始碼編譯（C++20）

需安裝 Visual Studio 2022（含 CMake + Ninja）與 [Inno Setup 6](https://jrsoftware.org/isinfo.php)：

```powershell
# 編譯原生 C++20 執行檔（靜態 CRT /MT，LTCG）：
pwsh -NoProfile -File native\build.ps1 -Config Release

# 打包多語言 Windows 安裝程式（EN / RU / 简体中文 / 繁體中文）：
& "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe" packaging\DotaHelper.iss

# （選用）Valve 更新遊戲後，從本機 Dota 2 VPK 重新提取四語言資料庫與圖示：
pip install -r tools\requirements.txt
python -m tools.extract_db
python -m tools.extract_icons
```

編譯產物：`native\build\Release\DotaHelper.exe` · 安裝檔：`dist\installer\DotaHelperSetup.exe`。
