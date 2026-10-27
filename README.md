# Open TPM
Open Typing Machine (OpenTPM)依照字面意義，這就是一個開放的輸入法平台，而且開源給每個人非商業使用。
首先要感謝OpenAI公司及輕鬆資訊企業社，如果沒有他們的協助，就不會有今天的OpenTPM平台。
因為高衡緒及蕭易玄先生公開了輕鬆輸入法的.cin檔案，才有後來網路上許多先進持續為輕鬆輸入法延續生命，並且不斷地調整詞庫內容。
可是整個過程還是在Windows 10的問世遇上了麻煩，因為新的輸入法TSF架構，導致沒有輸入法平台能完整支援。
還好Open AI公司推出了AI，幫我解決了不少困難的問題，所以才會才今天的OpenTPM輸入法平台完成。

既然是一個開放性的輸入法平台，只要能符合.cin的字碼表，都能使用這個輸入法平台進行文字輸入。
目前本平台已經依照「輕鬆」及「倉頡」的公開授權約定，完成這2種輸入法的.cin檔案重新編輯，而且可以在直接下載安裝。
至於「輕鬆」及「倉頡」的公開授權約定，請參考OpenTPM_Easyphrase及OpenTPM_CNSCJ專案的LICENSE資料夾。

因為作者最常使用的作業系統是Windows，所以這個平台目前是只有開發符合Windows 10以後的輸入法TSF架構。
所以OpenTPM是可以在Windows 10以後TSF架構版本使用。

這個平台的程式碼是使用Visual Studio C++語言編碼完成，但仍有使用第3方的程式碼，例如：Yahoo keykey及Open Vanilla。
Yahoo keykey、Open Vanilla及其他第3方的授權約定請參考LICENSE資料夾。
另外在OpenTPM的原始碼中，也有各第3方的版權宣告。
Open TPM自研的程式碼部份是依照Bsd-3-clause授權給大眾使用。

這個平台的下一個目標是完成簡體的輕鬆輸入字碼表，次目標是優化輕鬆和倉頡輸入法，小目標是持續更新OpenTPM原始碼，達成全自主開發的里程碑。
2026.10.27 Jeremy Dshu
