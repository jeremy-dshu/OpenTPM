# 新增／移除輸入法介面預覽

這是獨立的介面預覽，未接上安裝、移除、TSF 註冊、Cininput 或開始功能表捷徑。
既有安裝器與解除安裝程式的原始碼不變。

流程：歡迎及選擇輸入法 → 開放原始碼與第三方聲明 → 通用輸入選檔（按需）→ 確認變更 → 完成頁預覽。

選擇清單以「已安裝輕鬆詞庫」作為明確標示的示範狀態，並非偵測本機結果。
勾選代表預期保留或新增；取消已安裝項目的勾選代表移除。
確認頁分列新增、移除及維持的項目。移除時保留詞庫與個人設定，為已確認的後續正式功能需求。
通用輸入的選檔只檢查副檔名及檔案存在，不讀取、匯入或修改來源內容。

## 外觀

依 `ins_method.pptx` 的標題、歡迎頁選擇清單與確認頁需求製作。
依後續指示採 Tiffany 綠主色，以 Vercel Geist 的中性色、清楚層次與克制留白原則適配原生 Windows 控制項。
保留原生按鈕、鍵盤焦點及檔案選擇對話框，未另外套用網頁控制項。

色彩集中在 `OpenTPM-InputMethods-Preview.iss`：

- `AccentColor`：`#81D8D0`，Tiffany 綠側欄。
- `SurfaceColor`：`#FAFAFA`，淺灰白主區域。
- `PrimaryText`／`SecondaryText`：`#171717`／`#4D4D4D`。
- `ActiveColor`：`#145C56`，目前步驟的直條；另以粗體文字辨識。

圖示為原始 `add_logo.ico` 的位元組相同副本：`Assets\OpenTPM-InputMethods.ico`。
透過 `SetupIconFile` 嵌入 EXE。共 16、20、24、32、40、48、64、256 像素八種尺寸。
背景 Logo 沿用既有 PNG 與約 15% 不透明度，不修改圖檔。

## 建置與檢查

使用既有 Inno Setup 編譯器，輸出與測試目錄均須為新目錄：

```powershell
.\Build-InputMethods-Preview.ps1 -Compiler 'C:\path\to\ISCC.exe' -OutputDirectory 'C:\path\to\new-preview'
.\Test-InputMethods-Preview.ps1 -Preview 'C:\path\to\new-preview\OpenTPM-InputMethods-Preview.exe' -EvidenceDirectory 'C:\path\to\new-evidence'
```

測試涵蓋八種選擇組合、四類變更摘要、條件式 .cin 頁、路徑驗證、返回後的摘要版面與保留資料說明。
測試在安裝步驟之前中止；`RealInstall` 與 `RealUninstall` 定義均會令編譯失敗。
預覽無安裝、移除或捷徑動作區段。

實際功能確認後，正式版捷徑預定為「開始 → OpenTPM → 新增／移除輸入法」。
