# Open TPM

**[下載 OpenTPM 安裝檔（Windows，v1.5.29.2）](https://github.com/jeremy-dshu/OpenTPM/releases/download/v1.5.29.2/OpenTPM-Setup-1.5.29.2.exe)**

Open Typing Machine (OpenTPM)依照字面意義，這就是一個開放的輸入法平台，由 OpenTPM 官方免費提供使用。
首先要感謝OpenAI公司及輕鬆資訊企業社，如果沒有他們的協助，就不會有今天的OpenTPM平台。
因為高衡緒及蕭易玄先生公開了輕鬆輸入法的.cin檔案，才有後來網路上許多先進持續為輕鬆輸入法延續生命，並且不斷地調整詞庫內容。
可是整個過程還是在Windows 10的問世遇上了麻煩，因為新的輸入法TSF架構，導致沒有輸入法平台能完整支援。
還好Open AI公司推出了AI，幫我解決了不少困難的問題，所以才會有今天的OpenTPM輸入法平台完成。

既然是一個開放性的輸入法平台，只要能符合.cin的字碼表，都能使用這個輸入法平台進行文字輸入。

OpenTPM 在 `%keyname`、`%direct`、`%chardef` 的 section 內，禁止使用 `#` 註解。這三個區段內的半形 `#` 是一般字元，會依所在區段的格式解析為資料；請將 `#` 註解放在這三個區段之外。
例如在 `%chardef` 內，`# #` 表示以半形 `#` 為字碼、以半形 `#` 為候選字；`# ＃` 則表示以半形 `#` 為字碼、以全形 `＃` 為候選字。
舊詞庫若在這三個區段內使用 `#` 註解，請先將註解移至區段外，避免被當成資料列，或因格式不符而匯入失敗。

目前本平台已經依照「輕鬆」及「倉頡」的公開授權約定，完成這2種輸入法的.cin檔案重新編輯，而且可以在直接下載安裝。
至於「輕鬆」及「倉頡」的公開授權約定，請參考OpenTPM_Easyphrase及OpenTPM_CNSCJ專案的LICENSE資料夾。

因為作者最常使用的作業系統是Windows，所以這個平台目前是只有開發符合Windows 10以後的輸入法TSF架構。
所以OpenTPM是可以在Windows 10以後TSF架構版本使用。
在package下載的時候，會同時下載這個平台同時發佈的最新「輕鬆詞庫」及「全字庫倉頡」輸入.cin檔案

這個平台的程式碼是使用Visual Studio C++語言編碼完成，但仍有使用第3方的程式碼，例如：Yahoo keykey及Open Vanilla。
Yahoo keykey、Open Vanilla及其他第3方的授權約定請參考LICENSE資料夾。
另外在OpenTPM的原始碼中，也有各第3方的版權宣告。
OpenTPM 自研且有權自行授權的原創程式碼採 BSD-3-Clause 授權，允許依條款使用、修改及再散布，包括商業使用與收費散布。第三方程式碼與詞庫仍依各自原有授權辦理。

這個平台的下一個目標是完成簡體的輕鬆輸入字碼表，次目標是優化輕鬆和倉頡輸入法，小目標是持續更新OpenTPM原始碼，達成全自主開發的里程碑。
2026.10.27 Jeremy Dshu

## OpenTPM 1.5.29.2 原始碼

本版原始碼位於 [Source](https://github.com/jeremy-dshu/OpenTPM/tree/v1.5.29.2/Source)，包含 TSF 主程式、設定工具、安裝器、測試與必要資源。建置環境及打包指令請見 [BUILDING.md](https://github.com/jeremy-dshu/OpenTPM/blob/0e3a44b8526e544753cc5625388625e5d19fb673/BUILDING.md)，版本變更與驗證範圍請見 [RELEASE-NOTES.md](https://github.com/jeremy-dshu/OpenTPM/blob/0e3a44b8526e544753cc5625388625e5d19fb673/RELEASE-NOTES.md)。

[Inputs](https://github.com/jeremy-dshu/OpenTPM/tree/v1.5.29.2/Inputs) 保存本版離線建置所使用的輕鬆及全字庫倉頡 `.cin`、對應授權、修改紀錄與 SHA-256 資訊。詞庫後續仍由各自的 repository 維護。安裝檔使用 GitHub Releases 發布，不放入 Git 原始碼歷史。

## OpenTPM 1.4.26.1 原始碼

本版原始碼位於 [Source](https://github.com/jeremy-dshu/OpenTPM/tree/v1.4.26.1/Source)，包含 TSF 主程式、設定工具、安裝器、測試與必要資源。建置環境及打包指令請見 [BUILDING.md](https://github.com/jeremy-dshu/OpenTPM/blob/v1.4.26.1/BUILDING.md)，版本變更與驗證範圍請見 [RELEASE-NOTES.md](https://github.com/jeremy-dshu/OpenTPM/blob/v1.4.26.1/RELEASE-NOTES.md)。

[Inputs](https://github.com/jeremy-dshu/OpenTPM/tree/v1.4.26.1/Inputs) 保存本版離線建置所使用的輕鬆及全字庫倉頡 `.cin`、對應授權、修改紀錄與 SHA-256 資訊。詞庫後續仍由各自的 repository 維護。安裝檔使用 GitHub Releases 發布，不放入 Git 原始碼歷史。

## 版本變更紀錄

v1.5.29.2這次版本的更新有相當多的問題被修復，更詳細的修正方式，可以參考change.md。

新增功能：覆蓋式更新，使用者無須移除舊程式，即可以安裝方式更新程式。

2026.12.31 Jeremy Dshu

```markdown
### 核心問題：選字框會跳動

在開啟onedrive後，游標會無法定位位址，導致候選字框會持續跳動；未開啟ondrive的使用者，則會因為修正onedrive後，造成影響。

### 解決方式

請參考change.md

### 核心問題：TSF安全性增加
```
