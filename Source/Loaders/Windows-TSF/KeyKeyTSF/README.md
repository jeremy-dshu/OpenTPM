# OpenTPM 1.5.29.2 TSF 入口

本文件對應本發行目錄的標準安裝組態 `OPENTPM_STANDARD_INSTALL`。
發行根目錄的 `Setup/manifest.json` 記錄套件身分；
`RELEASE-NOTES.md` 與 `Verification` 記錄該包的變更及驗證範圍。

## 入口與責任

| 來源 | 責任 |
|---|---|
| `DllMain.cpp`、`ClassFactory.cpp` | COM 載入、建立文字服務及 TSF 註冊。 |
| `TsfTextService.cpp` | TSF 生命週期、焦點、鍵盤回呼、組字及送字 edit session。 |
| `TsfEngineSelector.cpp` | 輸入方式綁定、詞庫載入與切換完成。 |
| `CinTableEngine.cpp`、`CinTableValidation.h` | CIN 語法、組字、候選、選字與 `%direct` 行為。 |
| `CinTableStorage.cpp`、`CinTableCrypto.cpp` | 管理詞庫、版本發布與恢復；AES-256-GCM 及本帳號 DPAPI 金鑰。 |
| `CandidateWindow.cpp`、`CandidateListUIElement.cpp`、`CompositionHintWindow.cpp` | 候選、TSF UI element 與組字提示；位置由 `TsfPopupAnchor.cpp` 協調。 |
| `TsfLangBar.cpp`、`TsfFunctionMenu.cpp` | 工作列狀態、功能選單與相關設定操作。 |
| `OpenTPMUserSetup.cpp` 及其 `OpenTPM*.h` | 安裝交易、每帳號輸入法啟用、舊個人資料遷移與移除輔助命令。 |
| `OpenTPMUpgrade.h` | 程式區升級預檢、受保護備份、提交與還原；不改寫個人詞庫或輸入法啟用清單。 |

輸入路徑為：TSF 鍵盤回呼 → CIN 引擎 → `EngineState` → edit session → 文件。
繁簡轉換只套用於送出的中文；候選仍來自所選 .cin。
此路徑不需要 KeyKeyServer 或舊 RPC 用戶端。

## 組字框與候選窗定位

`TsfPopupAnchor::Resolve` 依序檢查 TSF 插入點、焦點視窗的系統游標、能確認為同一插入點的快取。這三種結果均為 `Reliable`。
送字完成後，原插入點不再作為確切座標。若仍在相同文件檢視，視窗、焦點、文件範圍、螢幕及 DPI 都吻合，才允許以最近的可靠位置暫時顯示（`Compensating`）。
沒有安全可用的位置時，採用第四順位（`Fallback`），優先放在文件可視區域左下方。

`TsfTextService.cpp` 以第一次無法可靠定位為起點，目標在第 80 和第 160 毫秒提出唯讀查詢。從字根切換到候選窗共用同一起點與次數上限。
第 160 毫秒結束主動重查。舊位置仍符合條件時，組字框或候選窗可在本次組字中留在原位。後續 TSF 排版通知仍可更新位置。補償位置不會寫入可靠快取，也不會帶到下一次組字。
方向鍵、Tab、滑鼠點擊、滾輪及焦點變更會使舊位置失效。滑鼠觀測僅限目前 UI 執行緒，不保存點擊內容。若無法觀測，停用暫時補償並保留四個定位順位。

## 輸入方式與狀態

同一 TSF COM 服務提供 `CinInputMethod.h` 定義的三個 Windows profile：
OpenTPM 輕鬆詞庫、OpenTPM 全字庫倉頡、OpenTPM 通用輸入。
安裝器及輸入法管理工具控制目前登入帳號啟用哪些項目。
`CinInputConfiguration.h` 保存各輸入方式的詞庫綁定。

- 左 Shift 輕按切換中／英；Shift＋Space 切換全／半形。
- Ctrl＋Alt＋Shift＋`[` 指定簡體輸出；Ctrl＋Alt＋Shift＋`]` 指定繁體輸出。
- 候選框為十列直式，支援鍵盤與滑鼠選字。
- Password、NumericPassword、Private、Numeric PIN、Alphanumeric PIN 與 Alphanumeric PIN Set 使用安全輸入政策。多個標記同時出現時，安全政策優先於 Digits 的一般數字直出。
  這些路徑取消未確認組字，讓控制項處理原生輸入。已辨識為安全欄位時，讀取失敗、空值及空清單都會維持保護，直到確認其他用途或焦點切換到新環境。
- 焦點或組字生命週期的處理必須保留宿主與非同步 edit session 的檢查。

`%direct` 在字碼後按 Space 才送字，例如：

    %direct begin
    , ，
    %direct end

相同完整字碼不能同時出現在 `%direct` 與 `%chardef`。

在 `%keyname`、`%direct`、`%chardef` 區段內，`#` 是一般字元。例如 `%chardef` 中的 `# #` 會以半形 `#` 作為字碼和候選字。
以 `#` 開頭的註解請放在這三個區段之外。

## 程式與個人資料

| 位置 | 內容 |
|---|---|
| 預設 `C:/Program Files/o_tpm` | x86／x64 DLL、工具、內建詞庫、音效與授權檔。 |
| `%LOCALAPPDATA%/o_tpm/easy`、`cnscj`、`generic` | 本帳號的加密詞庫及其版本。 |
| `%LOCALAPPDATA%/o_tpm/user`、`effect` | 本帳號管理的設定／交易資料及音效。 |
| `%LOCALAPPDATA%/OpenTPM` | 先前 OpenTPM 個人資料的遷移來源，預設保留。 |

`OpenTPMInstallLayout.h` 定義標準安裝路徑；不要用呼叫工具所在的目錄推測詞庫位置。
管理詞庫使用 `active.cin.enc` 與 `active.key.dpapi` 配對；替換版本放在各輸入方式的版本子目錄。
輕鬆與倉頡在尚無個人配對時，可讀取程式區的 `default.cin`。
外部原始 .cin 不會被匯入器改寫或刪除。

`Utilities/Cininput/Windows` 的 `Cininput.exe /update` 提供本地輕鬆／倉頡詞庫更新。
通用輸入的選檔與每帳號輸入法啟用由 `OpenTPM-InputMethods.exe` 的流程處理。
更新使用本帳號權限；程式區安裝與 TSF 註冊才需要管理員權限。

舊個人資料遷移先建立具目錄身分標記的 `.otpm-mig`，驗證配對後才發布。
中斷恢復、鎖檔回報、金鑰清理順序與重試任務均屬有效流程。
這是 OpenTPM 個人資料遷移，不代表支援匯入 Yahoo KeyKey 的舊資料庫。

## 建置與解除安裝

從原始碼打包時，使用 `Source/Distributions/OpenTPMInstaller/Build-Setup.ps1`。它會重編原生元件並執行 helper 回歸測試。
TSF DLL 必須同時提供 Win32、x64，與載入它的宿主位元數一致。
需要重編核心時，對 `KeyKeyTSF.vcxproj` 明確指定 `OpenTPMStandardInstall=true`，並使用獨立輸出目錄。
本目錄的舊 `Build-Release.cmd` 含其他組態及歷史工具，不能直接當成本包的正式重製入口。

現行安裝及移除流程見 [安裝器說明](../../../Distributions/OpenTPMInstaller/README.md)。
Windows「設定」的入口透過 helper `/launch-user-removal`，以一般桌面帳號開啟
`OpenTPM-Remove.iss` 產生的介面；確認移除後才提升權限執行 Inno 原生解除安裝。
`OpenTPMUninstallCoordinator.cpp` 與 `OpenTPM-Uninstall.iss` 屬舊流程，未參與本包的正式打包。

## 驗證與發布範圍

`Build/Test-Package.ps1`、`Build/Test-Upgrade.ps1`、`Build/Test-Removal.ps1`、
`Build/Test-Manager.ps1` 各自產生隔離測試證據。
`Build/Verify-EmbeddedPayload.py` 核對最終套件的內嵌內容。發行驗證結果見 `Verification/release-verification.json`。
測試成功不等於已完成真實安裝、移除、重開機或宿主輸入驗收；以本包驗證紀錄為準。
第三方來源、詞庫及授權聲明須保留；公開發布權利須依實際隨附內容確認。
