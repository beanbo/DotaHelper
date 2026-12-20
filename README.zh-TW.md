<div align="center">
  <img src="assets/dota_helper_512.png" alt="DotaHelper" width="128" height="128" />
  <h1>DotaHelper v2.7 — 瘋狂遊樂園即時助手</h1>
  <p>
    <a href="README.md">English</a> &nbsp;|&nbsp;
    <a href="README.ru.md">Русский</a> &nbsp;|&nbsp;
    <a href="README.zh-CN.md">简体中文</a> &nbsp;|&nbsp;
    <strong>繁體中文</strong>
  </p>
  <p>
    <strong>專為 Dota 2 PvE 模式「瘋狂遊樂園」打造的超輕量原生 C++20 即時攻略助手</strong><br/>
    毫秒級啟動 Win32 桌面程式（DirectWrite → GDI，約 2.4 MiB）+ 區域網路手機端即時 HUD
  </p>
  <p>
    <a href="https://github.com/beanbo/DotaHelper/releases/latest">
      <img src="https://img.shields.io/badge/下載安裝檔-DotaHelperSetup.exe-d4a54a?style=for-the-badge&logo=windows" alt="下載安裝程式" />
    </a>
    <img src="https://img.shields.io/badge/C%2B%2B20-Win32%20%2B%20DirectWrite-1b263b?style=for-the-badge" alt="C++20 原生" />
    <img src="https://img.shields.io/badge/支援語言-EN%20%7C%20RU%20%7C%20%E7%AE%80%20%7C%20%E7%B9%81-6366f1?style=for-the-badge" alt="四語言支援" />
    <img src="https://img.shields.io/badge/啟動速度-16%20ms-10b981?style=for-the-badge" alt="16ms 啟動" />
  </p>
</div>

---

## v2.7 更新重點

- **全 31 英雄挑戰追蹤（難度 5+）：** 在「奇異交換」中自動讀取 Valve 31 英雄成就懸浮視窗（跨語言與解析度），自動記錄難度 5+ 通關進度，並在**英雄選擇畫面**懸浮層與手機端 Live HUD 直覺標示尚未通關的英雄（進度 `X/31`）。
- **高行卷軸與商店 OCR 全面強化（4 場完整實戰覆盤）：** 動態掃描 8 行高卷軸（`Whirling Axes`）與多行稀有卷軸，沿底部金邊精準截斷以擷取完整價格與下移的第 2 個限時優惠（LTO #2）；修復深綠折扣箭頭 `▼`（`Vladmir's Offering`）、區分紅色不足價與漲價 `▲`、辨識亮色 `已擁有` 標籤（`Talisman of Evasion`）、過濾覆蓋 LTO 的深色提示框及聊天黃字誤判傳說強化，並支援 `.DualAbility` 分裂圖示與詛咒紅眼辨識。
- **冷卻物品與隊友檢視防誤檢升級：** 穩定辨識細筆畫冷卻數字（`Phase Boots`、`Slippers of the Abyss`、`Admiral's Cutlass`）、斜向反光（`Ballista`）、切智假腿／護腕及 88×64 `Frostburn Skull` 紀念品；精準攔截陣亡隊友與不朽飾品神諭者（`Oracle`）介面、徹底消除競技場地面幽靈紀念品，並在陣亡時穩定讀取低飽和度生命紅心與技能等級。
- **釘選列與事件建議優化：** 已釘選的過渡合成與可合成列不再誤報 `取消釘選`，走私者單卡及戰鬥樹林／提示框不再誤觸發事件選擇懸浮層。

### 原生 C++20 效能對比（v2.x vs Python v1.0）

後端服務、電腦視覺辨識、網路通訊與桌面介面皆以**純 C++20** 重寫，完全不依賴 Python、OpenCV、Electron、WebView2 或任何外部 DLL（採用 `DirectWrite → GDI DIB` 渲染、靜態 CRT `/MT`、零 GPU 上下文）：

| 效能指標 | v1.0（Python + PyInstaller + WebView2） | **v2.x（原生 C++20）** |
|---|---:|---:|
| **主程式體積** | 220 MB（資料夾） | **約 2.4 MiB**（單一 `.exe`，0 個外部 DLL） |
| **安裝檔體積** | 75.1 MB | **約 15 MB**（其中 13 MB 為官方 Dota 圖示） |
| **視窗首幀繪製時間** | 約 4,300 ms（+450 ms WebView2） | **16.4 ms**（點擊到顯示僅約 `50 ms`） |
| **記憶體用量（待機與遊戲中）** | 130–190 MB | **約 48 MB**（含全部視覺模板） |
| **待機 CPU（Dota 2 未開啟）** | 0.1% | **0.0%** |
| **戰鬥畫面分析耗時** | 約 156 ms | **約 29 ms**（AVX2+FMA SIMD 加速） |
| **靜止畫面跳過（影格差異檢測）** | 約 156 ms | **< 0.5 ms**（瞬間跳過） |

---

## 核心功能

- **零延遲純本機分析（免 AI 金鑰、完全免費）：** 原生 C++20 AVX2/SIMD 視覺引擎（支援 **1080p 16:9**、2K/4K、16:10 與 21:9 超寬螢幕）自動辨識英雄、隊友、物品欄、金幣、生命值、技能等級、商店商品（含 **22% 折扣**、**詛咒**與**釘選狀態 📌** 及「釘選 / 保持 / 取消釘選」建議）、小皮紀念品三選一、全部 3 種**隨機強化**以及 25+ 種 NPC 事件。
- **出裝與商店。** 全部 **31 位英雄**的基礎出裝參考遊戲物品池和截至 2026 年 12 月 14 日的[通關紀錄](https://sweetdotahub.ru/balagan/)。商店建議下方顯示獨立強化和付費紀念品。配件評分考量價格、詛咒、技能及辨識到的屬性。實際數值和可用插槽請在遊戲中確認。目錄包含 25 件古董和 186 筆紀念品紀錄，其中 184 件在英雄池中。
- **「奇異交換」自動讀取（64 個天賦節點 + 22 位可解鎖英雄）：** 只要在 Dota 2 開啟奇異交換畫面，DotaHelper 僅需約 2 ms 即可自動讀取全部 64 個節點（支援 **16:9 / 16:10 / 21:9**，不受滑鼠懸停提示影響），透過 WebSocket 同步到 Windows 與手機；若誤點前期陷阱分支會主動提示**免費洗點建議**，並依據 87,600+ 場對戰數據（`esport.vision`、`r/DotA2`、NGA）提供分階段最佳加點路線。
- **手機化身第二螢幕（僅限本機 Wi-Fi）：** 原生產生 QR 碼（免 Tailscale 或 VPN），透過 Windows 防火牆 COM API 即時檢查 `8210` 連接埠狀態，支援一鍵**「為手機開啟 8210 連接埠」**。
- **原生 Windows 體驗：** 多語言安裝程式（`DotaHelperSetup.exe`）、桌面捷徑、系統匣常駐、可選開機自啟、自訂掃描間隔（`0.5–3.0 秒`），並透過 WinHTTP **自動檢查 GitHub Releases 更新**。
- **選配 `🧠` AI 深度分析按鈕：** 將目前畫面與完整對戰脈絡傳送給 OpenAI Vision（需填入自己的 API Key；未填金鑰時所有核心功能皆 100% 本機免費運作）。

---

## 系統資源實測

> 即時分析在記憶體中處理像素。狀態變更會寫入 JSON，手動掃描也會儲存 JPEG。下表是 1280×788 畫面的歷史 CPU 測量，尚未測量目前版本的遊戲 FPS。


- 歷史紀錄 16.4 ms 是從視窗建構到首次 DwmFlush 的時間。程序啟動及設定載入早於計時。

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
4. 手機連上相同 Wi-Fi 後，掃描 QR 碼或開啟畫面上的位址，即可直接進入即時 HUD。

> 區域網路 HUD 支援 HTTP。保持螢幕常亮與 service worker 需要手機瀏覽器的安全來源；設定頁會顯示可用性。

---

## Windows 畫面擷取

即時偵測擷取可見的遊戲區域，手動掃描擷取 Dota 視窗。擷取主顯示器須明確選取該模式。AI 金鑰由桌面端管理，透過 Windows DPAPI 保護。

---

## 從原始碼編譯（C++20）

需安裝 Visual Studio 2022（含 CMake + Ninja）與 [Inno Setup 6](https://jrsoftware.org/isinfo.php)：

完整安裝包需要已安裝的 Dota 2 Dark Carnival 檔案、Python 3.11+、Pillow 與 Microsoft YaHei/JhengHei 字型。打包指令會編譯 Release 並驗證含四個 OCR 模板庫的完整資源。自動更新只執行具有官方 SHA-256 且 Authenticode 簽章與目前程式相符的安裝包。未簽章版本可透過 Releases 頁面更新。

```powershell
python -m pip install -r tools/requirements.txt
pwsh -NoProfile -File packaging/build.ps1
```

發行簽章版本時可用 `-SigningThumbprint` 指定 Windows 程式碼簽章憑證。指令會簽署並驗證程式及安裝檔。`-TimestampUrl` 可指定 RFC 3161 時間戳記服務。

編譯產物：`native\build\Release\DotaHelper.exe` · 安裝檔：`dist\installer\DotaHelperSetup.exe`。
