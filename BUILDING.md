# 建置 OpenTPM 1.4.26.1

這份原始碼對應 2026-12-12 的 OpenTPM 1.4.26.1 發布目錄。原有 217 個來源檔案保留原始內容；GitHub 整理另加入詞庫與授權輸入、建置入口及文件。

## 建置環境

- Windows x64。
- Visual Studio 或 Build Tools，含專案指定的 MSVC `v145`、x86/x64 C++ 工具、C++/CLI 支援、Windows SDK 及 .NET Framework 4.8 開發工具。
- Inno Setup 7.1.0。請自行安裝並指定 `ISCC.exe` 的路徑；本專案不包含編譯器與 Visual Studio 安裝檔。
- PowerShell 7。請先確認系統允許執行自己信任的腳本。

## 完整打包

在 PowerShell 7 的 repository 根目錄執行，將範例中的編譯器路徑換成自己的安裝位置：

```powershell
.\Build\Build-Release.ps1 -InnoCompiler 'C:\Tools\InnoSetup\ISCC.exe'
```

若只要核對打包輸入與詞庫雜湊，暫不編譯，可加上 `-PrepareOnly`。

入口會從 `Inputs/` 與 `LICENSE/` 準備原建置腳本所需的檔案，再呼叫 `Source/Distributions/OpenTPMInstaller/Build-Setup.ps1`。產物與產生的本機絕對路徑均寫入 `Source/artifacts/OpenTPM/Release-1.4.26.1/`，不納入 Git。

打包流程會編譯 Win32/x64 TSF DLL、Cininput、安裝輔助程式，執行輔助程式測試與詞庫格式驗證，再編譯安裝、移除與輸入法管理精靈。建置不會啟動正式安裝或移除，也不會自動簽署產物。

`Source/Loaders/Windows-TSF/KeyKeyTSF/Build-Release.cmd` 是另一個歷史建置入口；要產生此版本標準安裝組態，請使用上方的根目錄入口。

## 詞庫與授權

`Inputs/dictionaries.json` 使用相對路徑，固定隨版本提供的兩份可修改 `.cin` 與 SHA-256。它們是此版本的離線建置輸入；後續詞庫維護分別位於 [OpenTPM_Easyphrase](https://github.com/jeremy-dshu/OpenTPM_Easyphrase) 與 [OpenTPM_CNSCJ](https://github.com/jeremy-dshu/OpenTPM_CNSCJ)。

- 輕鬆詞庫：[原公眾授權書](Inputs/easy/LICENSES/ezphrase.txt)、[GPL 第 2 版](Inputs/easy/LICENSES/GPL-2.0.txt)、[來源聲明](Inputs/easy/NOTICE.md) 及 [修改紀錄](Inputs/change.md)。
- CNS 倉頡：[政府資料開放授權條款](Inputs/cnscj/LICENSES/OGDL-Taiwan-1.0.txt)；顯名資訊保留於 `.cin` 檔頭。
- 原創及第三方程式碼：[授權索引](LICENSE/README.md) 與 [NOTICE](NOTICE.md)。

新增的 `Source/InputMethods/CnsCangjie/table/cnscj.cin` 與 `Inputs/otpm_cnscj1.0.0.cin` 內容相同，用於補齊現有 Visual Studio 專案的資源索引。

## 測試與發布界線

原始碼保留現有測試及歷史驗證文件。部分安裝／升級測試需要額外的舊版安裝包或隔離測試環境，不能把它們的歷史紀錄視為新電腦已通過測試。

原 1.4.26.1 發布紀錄沒有執行正式部署或實際宿主試打；安裝包未簽署。重新建置也不等於完成 Windows 安裝、重開機、移除或真實輸入驗收。版本說明見 [RELEASE-NOTES.md](RELEASE-NOTES.md)。
