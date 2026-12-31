# OpenTPM 1.5.29.2 安裝器

本文件對應發行根目錄的 `Build`、`Package`、`Setup`、`Source` 與 `Verification`。
正式安裝包為 `Setup/OpenTPM-Setup-1.5.29.2.exe`，檔案身分以 `Setup/manifest.json` 為準。
本目錄的歷史預覽程式與舊 StoreTest 流程不是現行安裝入口。

## 三個精靈與後端

| 來源／程式 | 責任 |
|---|---|
| `OpenTPM-Setup.iss` → `OpenTPM-Setup-1.5.29.2.exe` | 新安裝或覆蓋升級、檔案、捷徑及安裝交易。 |
| `OpenTPM-InputMethods.iss` → `OpenTPM-InputMethods.exe` | 目前登入帳號的輸入法新增／移除及通用 CIN 選檔；保留詞庫與設定。 |
| `OpenTPM-Remove.iss` → `OpenTPM-Uninstall.exe` | 解除安裝確認、個人資料選項、移除結果與未完成回報。 |
| `OpenTPM-Wizard-Logo.iss`／`PaintWizardLogo` | 三個正式精靈共用的背景繪製；呼叫端提供像素位置與大小，保留各自 DPI 換算。 |
| `OpenTPM-Setup-Transaction.iss` | 使用者／管理員操作、兩架構 TSF 註冊及失敗回復。 |
| `OpenTPM-Upgrade.iss`／`OpenTPMUpgrade.h` | 升級預檢、完整程式備份、相同檔案略過、提交與失敗還原。後者位於 TSF 來源目錄。 |
| `OpenTPM-Uninstall-Route.iss`、`OpenTPM-Uninstall-Events.iss` | Windows 解除安裝入口及 Inno 原生移除事件。 |
| `Loaders/Windows-TSF/KeyKeyTSF/OpenTPMUserSetup.cpp` | 各精靈呼叫的原生 helper；該路徑相對於 `Source`。 |

完整原生來源入口見 [TSF 說明](../../Loaders/Windows-TSF/KeyKeyTSF/README.md)。

## 安裝與路徑

預設程式區為 `C:/Program Files/o_tpm`；可選擇受支援的受保護安裝目錄。
安裝器放入 x86／x64 TSF DLL、Cininput、helper、兩個管理工具、內建詞庫與授權檔。
內建輕鬆及倉頡詞庫為 `easy/default.cin`、`cnscj/default.cin`。
可用時，預設音效由 Windows 複製至程式區 `effect`。

個人資料位於每個帳號的 `%LOCALAPPDATA%/o_tpm`，包含 `user`、`effect`、
`easy`、`cnscj`、`generic`。先前 `%LOCALAPPDATA%/OpenTPM` 的資料可透過受保護的
`.otpm-mig` 暫存流程遷移；舊來源及外部 .cin 保留。中斷與鎖檔須依 helper 的恢復結果處理。

安裝元件決定目前帳號啟用輕鬆、倉頡、通用輸入中的哪些項目。
內建詞庫共用資產仍保留，方便日後加回。選擇通用輸入時須提供 UTF-8 .cin。
正式產品 AppId 維持 `{A6036370-61BE-46CB-ACCA-F69C252AE823}`。
安裝器發現同一產品時，保留原安裝位置及開始功能表群組，改走覆蓋升級流程。
僅允許數字版本較新的套件；同版及降版不會覆蓋。舊 RC 1.15.1 的數字版本仍高於本版，不能直接覆蓋。

`OpenTPM-Setup-Transaction.iss` 先預檢，再建立使用者交易、保存偏好、註冊兩架構 DLL、
啟用本帳號 profile，最後設定捷徑與解除安裝入口。失敗時執行參與者回復。
個人資料操作使用原桌面帳號；程式區寫入與機器註冊使用管理員權限。

## 直接覆蓋升級

若既有安裝符合下列預檢要求，可執行新版 EXE 開始升級；這是手動執行的安裝包，沒有網路自動更新。
升級保留所有帳號的詞庫、加密詞庫與金鑰配對、個人設定、音效、啟用清單及外部 .cin，
也不重新匯入通用詞庫或重設目前選用的輸入法。`installation.ini` 的舊 `Methods` 原值保留。

升級適用於符合 Layout=1、MethodManager=1、AvailableMethods=7 的標準安裝。新版可更換兩架構 TSF DLL。
安裝器略過內容相同的程式檔，並在提交時驗證與切換兩支引擎。既有 TSF 註冊及安裝目錄沿用。

需要更換的檔案若被占用，可在精靈同意重啟後續辦。當下保留整套舊版，並將內嵌續辦安裝程式核對 SHA-256 後暫存於受保護的程式目錄旁。重新啟動後，由系統管理員帳號登入以開啟續辦精靈。續辦會檢查原版本、檔案占用與升級結果。若檔案仍被占用，可關閉相關程式再執行新版安裝程式。
安裝器會讓使用者自行決定何時關閉應用程式或重新啟動。需要以靜默方式要求續辦的管理環境可明確加入 `/DeferUpgrade=1`。安裝器回傳 8 時表示仍待重啟續辦。

升級先將整個程式目錄（含原生解除安裝 EXE/DAT）及產品登錄值備份到同層受保護的
`<安裝目錄名>.upgrade-<交易識別碼>`，核對雜湊後才開始覆蓋。
失敗時恢復舊程式與解除安裝入口；成功提交後清除備份。
提交後若備份清理被阻擋，新版保留並回報 4104，不回退已提交的版本。
若突然斷電或強制終止留下交易備份，下次開始升級時會先依既有交易恢復舊版，或清理已完成升級的備份。若仍有檔案占用，精靈會保留備份並提示重試。

## 開始功能表與解除安裝

目前正式安裝建立兩個開始功能表捷徑，預設群組名稱為 `OpenTPM`：

- `由檔案更新.cin` → `Cininput.exe /update`，更新本地輕鬆或倉頡詞庫。
- `新增／移除輸入法` → `OpenTPM-InputMethods.exe`，只變更目前登入帳號的輸入法啟用。

正式解除安裝入口在 Windows「設定 → 應用程式 → 已安裝的應用程式」。
現行來源不建立解除安裝捷徑。

解除安裝呼叫鏈：

    Windows 設定
      → OpenTPMUserSetup.exe /launch-user-removal "<安裝目錄>"
      → 一般桌面帳號的 OpenTPM-Uninstall.exe（OpenTPM-Remove.iss）
      → 使用者確認後提權執行 unins000.exe /OpenTPMWrapper=1
      → 原帳號輸入法清單與選定的個人資料清理

helper 驗證安裝目錄與工具後才從桌面 Shell 開啟介面。
入口不宣告靜默移除；原生解除安裝受參數與精靈 mutex 護欄保護。
預設保留詞庫、音效及個人設定。明確勾選清理個資時，先準備並驗證原帳號重試工作，
再移除程式並執行清理；其他帳號及外部原始 .cin 保留。
鎖定檔案、未完成清理及需要重開機的結果須顯示實際狀態，不自動重新啟動。

## 建置與驗證

從原始碼打包時，執行本目錄的 `Build-Setup.ps1`。指定 `-ArtifactRoot`、`-DictionaryManifest` 和 `-DevelopmentDirectory`，
其中 `-ArtifactRoot` 須位於 `Source/artifacts/OpenTPM/` 下。
建置需要完整來源樹的 `Source/COPYING`、開發目錄中的授權檔案、Visual Studio C++ 工具和 Inno Setup。
若編譯器位於自訂路徑，以 `-InnoCompiler` 指定。腳本會重編原生元件、執行 helper 回歸測試，
並在產物目錄中寫入安裝包、SHA-256 升級清單及 manifest。

| 發行根目錄腳本 | 驗證內容 |
|---|---|
| `Build/Test-Package.ps1` | 隔離安裝、失敗回復及三個精靈的版本資訊。 |
| `Build/Test-Upgrade.ps1` | 從 1.5.28.1 更換引擎、升級失敗還原、占用時暫存、模擬重啟後續辦與升級後移除。 |
| `Build/Test-Removal.ps1` | 原生入口護欄、移除流程與修復。 |
| `Build/Test-Manager.ps1` | 每帳號輸入法管理介面及狀態轉換矩陣。 |
| `Build/Verify-EmbeddedPayload.py` | 核對安裝包內嵌內容。此檢查會用到舊版封存中的淘汰詞庫。 |

測試以獨立目錄及測試登錄項目執行，不代表已完成正式 Windows 安裝／移除、
重新啟動、登入後清理或宿主輸入驗收。具體結果與限制以 `RELEASE-NOTES.md` 及
`Verification/release-verification.json` 為準。

## 歷史內容與授權

`OpenTPM-Uninstall.iss`、`OpenTPMUninstallCoordinator` 及 `*Preview*` 屬歷史流程，
不由此包的正式建置腳本呼叫。輸入法管理預覽另見
[README-InputMethods-Preview.md](README-InputMethods-Preview.md)。
Logo、圖示、使用者指定文案與第三方聲明不因本次整理改寫。
`ReleaseNotices` 與 `Package/licenses` 的個別聲明仍須隨實際內容保留；
安裝器摘要不能取代完整授權條款或詞庫發布權利的確認。
