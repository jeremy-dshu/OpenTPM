# OpenTPM 第三方元件與授權聲明

文件整理日期：2026-12-13。

本文件彙整 OpenTPM 專案及相關詞庫目前已核對的來源、著作權與授權資訊。各元件維持其原有著作權及授權條件；本文件提供文件索引，並在附錄保留部分原始聲明。

各項目是否隨特定版本提供，應以該版本實際收錄的程式碼、詞庫及素材為準。新增或更新第三方檔案時，應同步核對來源、授權及必要聲明，並更新本文件。

## 一、OpenTPM 自行開發的程式碼

OpenTPM 自行開發且有權以 BSD-3-Clause 提供的程式碼，依下列文件授權：

- [OpenTPM 授權條款（中英對照）](LICENSE/OpenTPM_License-%E4%B8%AD%E8%8B%B1%E5%B0%8D%E7%85%A7.txt)
- 著作權聲明：Copyright (c) 2026 Jeremy Dshu. All rights reserved.

這份主授權的適用範圍與語言效力依該文件記載。第三方程式碼、詞庫及素材仍依各自授權處理。

## 二、第三方程式碼與轉換資料

| 項目 | 原著作權及來源 | 適用授權與文件 |
| --- | --- | --- |
| Yahoo! KeyKey 中依 BSD-3-Clause 提供的程式碼 | Copyright (c) 2012, Yahoo! Inc. All rights reserved. | [YahooKeyKey 授權條款（中英對照）](LICENSE/YahooKeyKey_license_TC%26Eng.txt)；其他檔案另依其檔頭及原始 `COPYING` 說明處理 |
| OpenVanilla 的 `OVUTF8Helper.h`、`OpenVanilla.h`、`OVFrameworkInfo.cpp` 等具有相同原始授權聲明的檔案 | Copyright (c) 2007-2010 Lukhnos D. Liu | MIT；[原始聲明與中文參考譯文](LICENSE/OpenVanilla-MIT_License_TC%26Eng.txt) |
| OpenVanilla 的 `OVKey.h` | Copyright (c) 2007-2010 Lukhnos D. Liu and Weizhong Yang | MIT；[完整原始聲明與中文參考譯文](LICENSE/OpenVanilla-OVKey-MIT_TC%26Eng.txt) |
| `VXHCTC2SCTable.c` 繁體轉簡體資料表 | Copyright (c) 2004-2007 The OpenVanilla Project；檔頭另註明資料衍生自 Perl 的 Encode::HanConvert 0.31，Copyright (c) 2002-2004 by Autrijus Tang | [完整 BSD 條款、來源聲明與中文參考譯文](LICENSE/OpenVanilla-VXHCTC2SCTable-BSD-3-Clause_TC%26Eng.txt) |

以上檔案在原始來源中的位置包括：

- `Source/Frameworks/OpenVanilla/Headers/OVUTF8Helper.h`
- `Source/Frameworks/OpenVanilla/Headers/OpenVanilla.h`
- `Source/Frameworks/OpenVanilla/Headers/OVKey.h`
- `Source/Frameworks/OpenVanilla/Source/OVFrameworkInfo.cpp`
- `Source/ModulePackages/OVOFHanConvert/VXHCTC2SCTable.c`

不同檔案的原作者及著作權聲明應分別保留。OpenVanilla 的 MIT 聲明與繁簡轉換資料表的 BSD 聲明，適用於各自對應的檔案。

YahooKeyKey 原始 `COPYING` 要求依各原始檔案的檔頭處理，並記載部分歷史程式碼與 Yahoo! Taiwan、Lithoglyph Inc. 的關係；該文件原文保留於文末附錄，其適用對象為原始
YahooKeyKey 中的對應部分。

## 三、詞庫與輸入法表格

本節於對應詞庫或表格實際隨版本提供時適用。

1.4.26.1 的離線建置輸入與完整授權同時保存在本專案的 `Inputs/`：輕鬆詞庫的聲明見 [Inputs/easy/NOTICE.md](Inputs/easy/NOTICE.md)，完整原授權見 [ezphrase.txt](Inputs/easy/LICENSES/ezphrase.txt) 與 [GPL-2.0.txt](Inputs/easy/LICENSES/GPL-2.0.txt)；全字庫倉頡的完整授權見 [OGDL-Taiwan-1.0.txt](Inputs/cnscj/LICENSES/OGDL-Taiwan-1.0.txt)。

### 1. 輕鬆輸入法大詞庫

依隨附公眾授權書保留的著作權資訊：

> 版權所有(C) Mar 1,1999 輕鬆資訊企業社 統一編號：70942237 負責人：高衡緒

該公眾授權書說明可依 GNU GPL 第 2 版，或選擇任何更新版本，修改與重新發布其所定義的詞庫。授權標的範圍及來源認定，仍以該公眾授權書的定義為準。

- 相關專案：[OpenTPM_Easyphrase](https://github.com/jeremy-dshu/OpenTPM_Easyphrase)
- [詞庫來源與授權聲明](https://github.com/jeremy-dshu/OpenTPM_Easyphrase/blob/main/NOTICE.md)
- [《輕鬆資訊「輕鬆輸入法大詞庫」公眾授權書》](https://github.com/jeremy-dshu/OpenTPM_Easyphrase/blob/main/LICENSES/ezphrase.txt)
- [GNU GPL 第 2 版全文](https://github.com/jeremy-dshu/OpenTPM_Easyphrase/blob/main/LICENSES/gpl.txt)

散布該詞庫或其修改版本時，應保留原著作權及授權文件，並依適用授權提供對應來源；修改過的檔案應標明修改內容與日期。

### 2. CNS11643 全字庫倉頡資料

資料提供機關：數位發展部。

編碼資料來源：[CNS11643 中文標準交換碼全字庫網站](https://www.cns11643.gov.tw)。使用資料為[全字庫屬性資料集對照表](https://data.gov.tw/dataset/5961)。

來源碼表所載時間為 2026-01-11 20:49，作為來源版本線索，並非 OpenTPM 的發布日期。

此開放資料依政府資料開放授權條款 (Open Government Data License) 進行公眾釋出，使用者於遵守本條款各項規定之前提下，得利用之。

- 授權版本：政府資料開放授權條款第 1 版（OGDL-Taiwan-1.0）。
- [官方授權條款](https://data.gov.tw/license)
- 相關專案：[OpenTPM_CNSCJ](https://github.com/jeremy-dshu/OpenTPM_CNSCJ)
- [資料來源、顯名及修改紀錄](https://github.com/jeremy-dshu/OpenTPM_CNSCJ/blob/main/NOTICE.md)
- [隨附完整授權條款](https://github.com/jeremy-dshu/OpenTPM_CNSCJ/blob/main/LICENSES/OGDL-Taiwan-1.0.txt)

使用或散布此資料及其衍生物時，應保留資料提供機關所要求的顯名資訊，並依適用條款處理。

## 四、文件、名稱與免責

GitHub 連結供查閱來源及文件使用。散布程式碼、程式或詞庫時，仍應依各元件的授權條件提供完整授權文件、必要聲明及對應來源。

各授權文件的適用範圍及語言效力分別依其原文或明文約定處理。OpenTPM 自有授權的中文優先約定，不變更第三方原有授權文件的效力。

Yahoo／KeyKey、OpenVanilla、輕鬆輸入法、CNS11643 及資料提供機關等名稱，在此用於說明來源。相關名稱、標誌及圖示的商標權不因本文件而授予；
其使用依適用法律及相關權利人的授權處理。

各元件的無擔保及責任限制，依其各自授權條款與適用法律辦理。

## 附錄：YahooKeyKey 原始 COPYING

```text
Refer to individual source code header for copyright notices.

The project is based on the OpenVanilla Framework and its modules.

Projects under PreferenceApplications/ and Utilities/, if unspecified, are developed by Lithoglyph Inc. for Yahoo! Taiwan. Copyright (c) 2007-2010 Yahoo! Taiwan.
```
