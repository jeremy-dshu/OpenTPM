#include <vcclr.h>

#include <string>
#include <windows.h>
#include <objbase.h>

#include "CinTableStorage.h"
#include "CinLocalUpdate.h"
#include "CininputStartup.h"

using namespace System;
using namespace System::Drawing;
using namespace System::IO;
using namespace System::Windows::Forms;

HINSTANCE g_moduleInstance = nullptr;

namespace
{
    bool IsCinFile(String^ sourcePath)
    {
        return !String::IsNullOrWhiteSpace(sourcePath) &&
            String::Equals(Path::GetExtension(sourcePath), L".cin",
                StringComparison::OrdinalIgnoreCase);
    }

    bool ImportCinFile(String^ sourcePath,
        KeyKeyTSF::CinTableImportError* error = nullptr,
        KeyKeyTSF::InputMethod method = KeyKeyTSF::InputMethod::Easy,
        const std::wstring& version = L"")
    {
        if (!IsCinFile(sourcePath)) {
            if (error)
                *error = KeyKeyTSF::CinTableImportError::InvalidSource;
            return false;
        }
        pin_ptr<const wchar_t> nativePath = PtrToStringChars(sourcePath);
        return KeyKeyTSF::CinTableStorage::ImportTable(method, version, nativePath,
            error);
    }

    bool MethodFromArgument(String^ argument, KeyKeyTSF::InputMethod* method)
    {
        if (String::Equals(argument, L"easy", StringComparison::OrdinalIgnoreCase))
            *method = KeyKeyTSF::InputMethod::Easy;
        else if (String::Equals(argument, L"cangjie", StringComparison::OrdinalIgnoreCase))
            *method = KeyKeyTSF::InputMethod::Cangjie;
        else if (String::Equals(argument, L"generic", StringComparison::OrdinalIgnoreCase))
            *method = KeyKeyTSF::InputMethod::Generic;
        else return false;
        return true;
    }

    int ChooseMethodTable(KeyKeyTSF::InputMethod method, const std::wstring& version)
    {
        Application::EnableVisualStyles();
        OpenFileDialog^ dialog = gcnew OpenFileDialog();
        dialog->Filter = L".cin (*.cin)|*.cin";
        dialog->InitialDirectory = Environment::GetFolderPath(
            Environment::SpecialFolder::DesktopDirectory);
        dialog->CheckFileExists = true;
        dialog->Multiselect = false;
        dialog->RestoreDirectory = true;
        dialog->Title = L"OpenTPM - 選擇輸入法表格";
        if (dialog->ShowDialog() != System::Windows::Forms::DialogResult::OK) return 3;
        KeyKeyTSF::CinTableImportError error = KeyKeyTSF::CinTableImportError::None;
        if (ImportCinFile(dialog->FileName, &error, method, version)) return 0;
        MessageBox::Show(error == KeyKeyTSF::CinTableImportError::WrongAccount ?
            L"請使用目前登入的 Windows 帳號提升權限，不能改用其他管理員帳號。原本的輸入表與選擇未變更。" :
            L"無法匯入這份 UTF-8 .cin。原本的輸入表與選擇未變更。",
            L"OpenTPM", MessageBoxButtons::OK, MessageBoxIcon::Warning);
        return 2;
    }

    bool VerifyManagedTable()
    {
        std::wstring table;
        const bool verified = KeyKeyTSF::CinTableStorage::ReadManagedTable(&table);
        volatile wchar_t* characters = table.data();
        for (size_t index = 0; index < table.size(); ++index)
            characters[index] = L'\0';
        table.clear();
        return verified;
    }

    ref class LocalCinUpdateForm sealed : public Form
    {
    public:
        LocalCinUpdateForm()
        {
            Text = L"OpenTPM - 由檔案更新.cin";
            Icon = System::Drawing::Icon::ExtractAssociatedIcon(Application::ExecutablePath);
            ClientSize = Drawing::Size(560, 232);
            AutoScaleMode = Windows::Forms::AutoScaleMode::Dpi;
            FormBorderStyle = Windows::Forms::FormBorderStyle::FixedDialog;
            MaximizeBox = false;
            MinimizeBox = false;
            StartPosition = FormStartPosition::CenterScreen;
            BackColor = SystemColors::Control;
            ForeColor = SystemColors::ControlText;

            Label^ label = gcnew Label();
            label->Text = L"要更新的詞庫：";
            label->SetBounds(20, 24, 128, 24);
            _method = gcnew ComboBox();
            _method->DropDownStyle = ComboBoxStyle::DropDownList;
            _method->SetBounds(152, 20, 384, 28);
            _method->Items->Add(L"輕鬆詞庫");
            _method->Items->Add(L"全字庫倉頡");
            _method->AccessibleName = L"要更新的詞庫";
            _method->SelectedIndexChanged += gcnew EventHandler(this,
                &LocalCinUpdateForm::OnMethodChanged);
            _status = gcnew Label();
            _status->SetBounds(20, 68, 516, 40);
            Label^ note = gcnew Label();
            note->Text = L"將整份替換所選詞庫，不合併內容。只接受 UTF-8 .cin；原始檔、其他詞庫與個人設定保持不變。不更新通用輸入。";
            note->SetBounds(20, 112, 516, 52);
            _update = gcnew Button();
            _update->Text = L"選擇 .cin 並更新...";
            _update->SetBounds(224, 184, 184, 32);
            _update->Click += gcnew EventHandler(this, &LocalCinUpdateForm::OnUpdate);
            Button^ close = gcnew Button();
            close->Text = L"關閉";
            close->SetBounds(420, 184, 116, 32);
            close->DialogResult = System::Windows::Forms::DialogResult::Cancel;
            close->Click += gcnew EventHandler(this, &LocalCinUpdateForm::OnClose);
            CancelButton = close;
            AcceptButton = _update;
            Controls->Add(label);
            Controls->Add(_method);
            Controls->Add(_status);
            Controls->Add(note);
            Controls->Add(_update);
            Controls->Add(close);
            _method->SelectedIndex = 0;
        }

    private:
        ComboBox^ _method;
        Label^ _status;
        Button^ _update;

        void OnClose(Object^, EventArgs^)
        {
            Close();
        }

        KeyKeyTSF::InputMethod SelectedMethod()
        {
            return _method->SelectedIndex == 1 ? KeyKeyTSF::InputMethod::Cangjie :
                KeyKeyTSF::InputMethod::Easy;
        }

        void OnMethodChanged(Object^, EventArgs^)
        {
            const HRESULT result = KeyKeyTSF::GetLocalCinUpdateAvailability(SelectedMethod());
            _update->Enabled = result == S_OK;
            _status->Text = result == S_OK ? L"請選取新版 .cin 檔案，更新所選詞庫。" :
                result == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) ?
                L"尚未安裝這套詞庫；請先完成安裝，再使用此更新功能。" :
                L"無法讀取目前的詞庫或設定，請稍後重試；不會變更既有資料。";
        }

        void OnUpdate(Object^, EventArgs^)
        {
            OpenFileDialog^ dialog = gcnew OpenFileDialog();
            dialog->Title = L"選取要更新「" + _method->Text + L"」的 .cin";
            dialog->Filter = L"CIN 詞庫 (*.cin)|*.cin";
            dialog->CheckFileExists = true;
            dialog->Multiselect = false;
            dialog->RestoreDirectory = true;
            if (dialog->ShowDialog(this) != System::Windows::Forms::DialogResult::OK) return;
            KeyKeyTSF::CinTableImportError error = KeyKeyTSF::CinTableImportError::None;
            pin_ptr<const wchar_t> source = PtrToStringChars(dialog->FileName);
            _update->Enabled = false;
            UseWaitCursor = true;
            const HRESULT result = KeyKeyTSF::UpdateLocalCin(SelectedMethod(), source, &error);
            UseWaitCursor = false;
            OnMethodChanged(nullptr, nullptr);
            if (SUCCEEDED(result)) {
                MessageBox::Show(this, L"已更新「" + _method->Text +
                    L"」。\r\n若輸入視窗仍顯示舊內容，請先結束組字，再切換輸入法。",
                    Text, MessageBoxButtons::OK, MessageBoxIcon::Information);
                return;
            }
            String^ reason = L"請稍後重試；若其他視窗正在變更輸入法設定，請先完成該操作。";
            if (error == KeyKeyTSF::CinTableImportError::InvalidSource)
                reason = L"請選擇有效的 UTF-8 .cin，檔案上限 16 MB、單行上限 64 KB；不接受符號連結。";
            else if (error == KeyKeyTSF::CinTableImportError::WrongAccount)
                reason = L"請使用目前登入的 Windows 帳號提升權限，不能改用其他管理員帳號。";
            MessageBox::Show(this, L"新版詞庫未啟用，原有詞庫未被替換。\r\n" + reason,
                Text, MessageBoxButtons::OK, MessageBoxIcon::Warning);
        }
    };

    ref class CininputForm sealed : public Form
    {
    public:
        CininputForm()
        {
            Text = L"Cininput - KeyKey TSF .cin 管理工具";
            Icon = System::Drawing::Icon::ExtractAssociatedIcon(Application::ExecutablePath);
            ClientSize = Drawing::Size(640, 190);
            FormBorderStyle = Windows::Forms::FormBorderStyle::FixedDialog;
            MaximizeBox = false;
            MinimizeBox = false;
            StartPosition = FormStartPosition::CenterScreen;

            _status = gcnew Label();
            _status->Location = Point(18, 18);
            _status->Size = Drawing::Size(604, 58);
            _status->AutoEllipsis = true;

            _addButton = gcnew Button();
            _addButton->Text = L"新增 .cin...";
            _addButton->Location = Point(18, 92);
            _addButton->Size = Drawing::Size(132, 32);
            _addButton->Click += gcnew EventHandler(this, &CininputForm::OnAdd);

            _removeButton = gcnew Button();
            _removeButton->Text = L"移除目前 .cin";
            _removeButton->Location = Point(162, 92);
            _removeButton->Size = Drawing::Size(132, 32);
            _removeButton->Click += gcnew EventHandler(this, &CininputForm::OnRemove);

            Label^ note = gcnew Label();
            note->Location = Point(18, 140);
            note->Size = Drawing::Size(604, 36);
            note->Text = L"只接受 UTF-8（可有或沒有 BOM）的 .cin。新增或移除只影響 TSF 管理副本，原始檔不會被刪除。";

            Controls->Add(_status);
            Controls->Add(_addButton);
            Controls->Add(_removeButton);
            Controls->Add(note);
            RefreshStatus();
        }

    private:
        Label^ _status;
        Button^ _addButton;
        Button^ _removeButton;

        void RefreshStatus()
        {
            std::wstring managedPath;
            if (!KeyKeyTSF::CinTableStorage::GetManagedTablePath(&managedPath)) {
                _status->Text = L"無法取得 TSF 管理副本的位置。";
                _removeButton->Enabled = false;
                return;
            }

            String^ displayPath = gcnew String(managedPath.c_str());
            KeyKeyTSF::CinTableRevision revision;
            if (!KeyKeyTSF::CinTableStorage::GetManagedTableRevision(&revision)) {
                _status->Text = L"表格正在更新或狀態不完整；請稍後重試。\r\n管理位置：" + displayPath;
                _removeButton->Enabled = false;
                return;
            }
            _status->Text = revision.present
                ? L"目前受管表格：\r\n" + displayPath
                : L"尚未匯入受管表格。\r\n管理位置：" + displayPath;
            _removeButton->Enabled = revision.present;
        }

        void OnAdd(Object^, EventArgs^)
        {
            OpenFileDialog^ dialog = gcnew OpenFileDialog();
            dialog->Filter = L".cin 表格檔 (*.cin)|*.cin|所有檔案 (*.*)|*.*";
            dialog->CheckFileExists = true;
            dialog->Multiselect = false;
            dialog->Title = L"選擇要新增到 KeyKey TSF 的 .cin";
            if (dialog->ShowDialog(this) != System::Windows::Forms::DialogResult::OK)
                return;

            KeyKeyTSF::CinTableImportError importError =
                KeyKeyTSF::CinTableImportError::None;
            if (!ImportCinFile(dialog->FileName, &importError)) {
                String^ message = L"匯入未完成，請稍後重試。";
                if (importError == KeyKeyTSF::CinTableImportError::InvalidSource)
                    message = L"檔案不是有效的 UTF-8 .cin 表格，或超過 16 MB／單行 64 KB 的限制。";
                else if (importError == KeyKeyTSF::CinTableImportError::WrongAccount)
                    message = L"請以目前登入的 Windows 帳號提升系統管理員權限；不能改用另一個管理員帳號匯入。";
                else if (importError == KeyKeyTSF::CinTableImportError::CleanupIncomplete)
                    message = L"匯入後的暫時檔尚未清理完畢，請稍後重試。";
                RefreshStatus();
                MessageBox::Show(this, message,
                    Text, MessageBoxButtons::OK, MessageBoxIcon::Error);
                return;
            }

            RefreshStatus();
            MessageBox::Show(this,
                L"已新增 TSF 管理副本。外部原始 .cin 檔案未變更。",
                Text, MessageBoxButtons::OK, MessageBoxIcon::Information);
        }

        void OnRemove(Object^, EventArgs^)
        {
            if (!_removeButton->Enabled)
                return;
            if (MessageBox::Show(this,
                L"要移除 TSF 管理的 .cin 副本嗎？原始 .cin 檔案不會被刪除。",
                Text, MessageBoxButtons::YesNo, MessageBoxIcon::Warning) !=
                System::Windows::Forms::DialogResult::Yes)
                return;

            if (!KeyKeyTSF::CinTableStorage::RemoveManagedTable()) {
                RefreshStatus();
                MessageBox::Show(this,
                    L"移除未完成。請確認以目前登入帳號提升權限，並稍後重試。", Text,
                    MessageBoxButtons::OK, MessageBoxIcon::Error);
                return;
            }

            RefreshStatus();
            MessageBox::Show(this,
                L"已移除 TSF 管理副本。原始 .cin 檔案未變更。",
                Text, MessageBoxButtons::OK, MessageBoxIcon::Information);
        }
    };
}

#if !defined(KEYKEY_CININPUT_UI_TEST)
int __cdecl RunCininput()
{
    cli::array<String^>^ commandLine = Environment::GetCommandLineArgs();
    cli::array<String^>^ arguments = gcnew cli::array<String^>(commandLine->Length - 1);
    Array::Copy(commandLine, 1, arguments, 0, arguments->Length);
    g_moduleInstance = GetModuleHandleW(nullptr);
    if (arguments->Length == 1 &&
        String::Equals(arguments[0], L"/update", StringComparison::OrdinalIgnoreCase)) {
        Application::EnableVisualStyles();
        Application::SetCompatibleTextRenderingDefault(false);
        Application::Run(gcnew LocalCinUpdateForm());
        return 0;
    }
    if (arguments->Length == 3 &&
        String::Equals(arguments[0], L"/choose", StringComparison::OrdinalIgnoreCase)) {
        KeyKeyTSF::InputMethod method;
        if (!MethodFromArgument(arguments[1], &method)) return 2;
        pin_ptr<const wchar_t> nativeVersion = PtrToStringChars(arguments[2]);
        const std::wstring version(nativeVersion);
        if (version.empty() || !KeyKeyTSF::ValidTableVersion(version)) return 2;
        return ChooseMethodTable(method, version);
    }
    // Bootstrap default tables into distinct stores; legacy /add stays Easy Input.
    if (arguments->Length == 3 &&
        String::Equals(arguments[0], L"/add", StringComparison::OrdinalIgnoreCase)) {
        KeyKeyTSF::InputMethod method;
        if (!MethodFromArgument(arguments[1], &method)) return 2;
        return ImportCinFile(arguments[2], nullptr, method) ? 0 : 2;
    }
    if (arguments->Length == 2 &&
        String::Equals(arguments[0], L"/add", StringComparison::OrdinalIgnoreCase))
        return ImportCinFile(arguments[1]) ? 0 : 2;
    if (arguments->Length == 1 &&
        String::Equals(arguments[0], L"/remove", StringComparison::OrdinalIgnoreCase))
        return KeyKeyTSF::CinTableStorage::RemoveManagedTable() ? 0 : 2;
    if (arguments->Length == 1 &&
        String::Equals(arguments[0], L"/verify", StringComparison::OrdinalIgnoreCase))
        return VerifyManagedTable() ? 0 : 2;
    if (arguments->Length != 0)
        return 2;

    Application::EnableVisualStyles();
    Application::SetCompatibleTextRenderingDefault(false);
    Application::Run(gcnew CininputForm());
    return 0;
}

#pragma managed(push, off)
int main()
{
    return StartCininputOnSta(RunCininput);
}
#pragma managed(pop)
#endif
