# OpenTPM 註冊失敗回滾修正

日期：2026-10-21。範圍限於 TSF DLL 的註冊／解除註冊錯誤處理及其測試；不部署、不執行真實註冊／解除安裝，不修改詞庫或設定。

## 修正內容

- COM 初始化移到任何登錄寫入之前。初始化失敗時，不留下 COM 殘件。
- 寫入前，以記憶體保存本程式 CLSID 專屬的四個登錄子樹：HKLM／HKCU 的 `Software\Classes\CLSID\{OpenTPM CLSID}` 及 `Software\Microsoft\CTF\TIP\{OpenTPM CLSID}`。保存原始值型別、內容及子鍵；不產生磁碟備份。
- 預先列舉原有服務、Profile 與分類。任何預檢失敗均停止，不嘗試註冊。
- COM、Profile 或分類登錄中途失敗時，停止後續步驟；將本次嘗試新增的分類反向撤銷，包括「API 寫入部分資料才回傳錯誤」的分類。
- 既有服務不會整個 `Unregister`。只移除本次新增的 Profile，再原位復原註冊前的 COM、Profile 名稱／圖示、使用者啟用值、其他 Profile 等資料。原有分類不重寫；既有 Profile 即使未被列舉，亦由原始登錄快照保護。
- 復原後重新讀取四個登錄子樹，並透過 TSF 重新列舉服務／Profile／分類。任一復原或核對失敗均回傳 `HRESULT_FROM_WIN32(ERROR_CAN_NOT_COMPLETE)`（`0x800703EB`），並以 `OutputDebugStringW` 記錄原始及回滾錯誤碼；不記錄輸入內容。
- 完整復原時保留原始註冊失敗 HRESULT，不將失敗偽裝成成功。
- 解除註冊會繼續嘗試其他清理步驟，但保留 COM 初始化、分類、Profile 或 COM 刪除的錯誤，不再以最後一次刪除成功掩蓋前面的失敗。
- 模組路徑讀取失敗／被截斷時拒絕註冊，不登錄不完整 DLL 路徑。

COM 仍使用目前 DLL 架構的登錄視圖；TSF 的 HKLM `CTF\TIP` 在 Windows 7 以後為共用樹。沒有改成刪除兩種架構的整個註冊。參考 [Microsoft WOW64 登錄表](https://learn.microsoft.com/en-us/windows/win32/winprog64/shared-registry-keys)。分類的登錄與撤銷使用 [ITfCategoryMgr](https://learn.microsoft.com/en-us/windows/win32/api/msctf/nf-msctf-itfcategorymgr-registercategory)；不對原有服務任意執行 [ITfInputProcessorProfiles::Unregister](https://learn.microsoft.com/en-us/windows/win32/api/msctf/nf-msctf-itfinputprocessorprofiles-unregister)。

## 隔離測試

`TsfRegistrationRollbackTest.cpp` 直接包含正式 `DllMain.cpp`，呼叫相同的 `DllRegisterServer`／`DllUnregisterServer` 進入點。

測試版本將所有登錄寫入重導至本次 GUID 命名的 HKCU `Software\OpenTPM\Tests\RegistrationRollback-*` 子樹，並以假的 TSF 管理器注入錯誤；不使用 `RegOverridePredefKey`，不呼叫系統的註冊／解除註冊實作。結束後確認只刪除該次測試樹。

覆蓋：

- 全新安裝與原有安裝更新，COM 寫入選擇機器或使用者位置。
- 五個 COM 寫入點、服務／Profile 登錄，以及五種分類，分別在寫入前／部分寫入後失敗。
- 反向撤銷順序、停止後續註冊、原有二進位值與其他語言 Profile 不被刪除、停用 Profile 原值復原。
- 沒有舊 Profile 的既有服務，以及列舉漏掉原有 Profile 的情況。
- COM 初始化／管理器建立／列舉／快照讀取／DLL 路徑失敗。
- 回滾 API 失敗、登錄還原被拒、API 宣稱寫入成功但讀回不一致、TSF 讀回失敗或仍回傳舊狀態。
- 正常首次註冊、重複註冊、正常及失敗的解除註冊；COM 參考計數與 apartment 初始化平衡。

`Test-CinReload.cmd` 已納入此測試，總計 17 種測試 × 2 種架構 = 34 次測試執行。另有原有加密測試與解除安裝協調器範圍自測；協調器自測不代表實際解除安裝。

## 驗證結果

驗證已完成，未部署。

| 檢查 | Win32 | x64 |
|---|---|---|
| 最後一版 DLL Release 建置 | 通過 | 通過 |
| 隔離註冊／解除註冊交易執行 | 114 次，零失敗 | 114 次，零失敗 |
| 測試檢查數，含 fixture 建立／清理 | 4487，零失敗 | 4487，零失敗 |
| 原有 16 種回歸測試 | 全部通過 | 全部通過 |
| 真實 Windows TSF 唯讀列舉 | 通過 | 通過 |
| 原有加密測試 | 通過 | 通過 |
| 原有解除安裝範圍自測 | 通過 | 通過 |

完整 `Build-Release.cmd` 執行完成，結束碼 0，34 次回歸測試執行與兩次加密測試／兩次協調器範圍自測通過。由於最後補強是在該流程已完成 DLL 階段後加入，隨後另以凍結來源重新建置兩個正式 DLL，再次執行兩種架構的隔離回滾測試及唯讀查詢；結束碼亦為 0。兩個最終 DLL 均晚於最終來源修改時間，含回滾未完成的診斷文字，不含測試模式標記。

唯讀 TSF 查詢在兩種架構都能列舉目前服務的五種分類，以及不存在的 GUID 的空分類清單；`Next` 最終回傳 `S_FALSE`（正常列舉結束）。沒有呼叫真實註冊／解除註冊。

### 最終產物

相對位置均在 `artifacts\OpenTPM\Release` 下。這些產物目前未簽章、未部署。

| 檔案 | PE 架構 | 位元組 | SHA-256 |
|---|---|---:|---|
| `Win32\KeyKeyTSF.dll` | 0x014C | 1239040 | `512161443812199A3B178F13A085A4141184269CC13F4C9FF4997C2449657C03` |
| `x64\KeyKeyTSF.dll` | 0x8664 | 1257984 | `205CDF0EDF235488EA3CB66287094743EDC28687FF7A7D7CD311B211AE30C114` |
| `Cininput\Win32\Cininput.exe` | 0x014C | 411648 | `2FF02E7EB7D06A471CCA824B95BB18FEE6321A514FA2071895970246F5379C79` |
| `Cininput\x64\Cininput.exe` | 0x8664 | 472064 | `D0E68B90B70ED7973A1437FF4A37AE0552467E9DDB7DAF159A30F1B4E0CAFF11` |

### 未部署核對

對 `C:\Program Files\OpenTPM\StoreTest` 的已安裝 x86／x64 DLL 與 `Cininput.exe`，前後檔案 SHA-256 及修改時間完全相同。對 HKLM／HKCU、Registry32／Registry64 的本程式 COM／TIP 子樹共八個邏輯樹，只讀取後計算摘要、不輸出其內容；前後摘要同為：

`400169B88D239E7DEEEE316BB9E9699A4A15B570C3A8904FE2E550F5CACB1A75`

### 最終來源 SHA-256

- `DllMain.cpp`：`0EFAB07A3C6D9884441278C46FD885FBCB0907417EE3D2B2487F40C745BC02EE`
- `TsfRegistrationRollbackTest.cpp`：`CABF1094CE5310EAB1BC8ABAFC35D06E9AC81F42949F4ECF6E2915DD5F141BD7`
- `Test-CinReload.cmd`：`080700895C9FAF88CF73928E0CF308BC07D61DCCBDEF781C31DB2C28D9693191`

`TsfProfileNameTest.cpp` 與 `CinReloadTests.vcxproj` 的 SHA-256 與修改前一致。與基準比較的 `git diff --no-index --check` 通過。

## 保留的驗證邊界

- 本次不在正在使用的電腦上強迫真實 COM／TSF API 註冊失敗。真實 Windows 安裝、權限錯誤、TSF 快取可見性與復原後實際輸入，仍需在 VM／測試機驗收；唯讀查詢成功不等於完成這些測試。
- 回滾針對單次 `DllRegisterServer` 呼叫回傳錯誤的情況，不宣稱跨 x86／x64 安裝步驟具備單一原子交易，也不保證程序被強制終止或斷電時自動復原。
- 安裝／解除安裝協調程序仍須串行執行，不能和另一個註冊／解除註冊程序同時修改相同的 CLSID／TIP 樹。
- 不擴張刪除範圍、不恢復已取消的密碼備份功能、不動外部原始 `.cin`。

## 追溯

- 修改前四個檔案的 SHA-256 核對副本：`artifacts\OpenTPM\RegistrationRollbackBaseline-20261021`。
- 受限環境第一次建置在舊 Profile 名稱測試遇到 LNK1101／PDB 版本問題，未執行新增回滾測試；紀錄為 `RegistrationRollback-Tests-20261021.log`。後續改用主機環境，不修改 Visual Studio。
- 第一輪主機測試紀錄：`RegistrationRollback-Tests-Host-20261021.log`。此輪不同架構曾對應中間修訂，只作開發紀錄，最終驗證以最後一版紀錄為準。
- 完整 Release 流程與 34 次測試：`RegistrationRollback-Release-20261021.log`。
- 凍結來源後的最終 DLL 建置、回滾測試及兩種架構的主機唯讀探測：`RegistrationRollback-Final-20261021.log`。
