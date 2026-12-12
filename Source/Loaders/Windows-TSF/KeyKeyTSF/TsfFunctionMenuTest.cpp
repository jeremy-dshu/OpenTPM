// Isolated resources/COM/dialog tests. Never activate/register the installed TIP.
#include "TsfFunctionMenu.h"
#include "TsfTextService.h"
#include "KeyKeyTSFResources.h"
#include "OpenTPMVersion.h"
#include "TsfErrorSound.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <vector>

#if !defined(KEYKEY_TSF_FUNCTION_MENU_TEST)
#error Mail-launch interception is required for the isolated menu test.
#endif

HINSTANCE g_moduleInstance = nullptr;
volatile LONG g_moduleReferenceCount = 0;

struct KeyKeyTextServiceTestAccess
{
    static KeyKeyTextService* Create() { return new KeyKeyTextService(); }
    static void SecureActivation(KeyKeyTextService* service, bool secure)
    { service->m_secureActivation = secure; }
    static void Scope(KeyKeyTextService* service, KeyKeyTSF::InputScopePolicy policy)
    { service->m_inputScopePolicy = policy; }
    static void Active(KeyKeyTextService* service, bool active)
    { service->m_isActive = active; }
    static bool EngineUnavailable(KeyKeyTextService* service)
    { return service->m_activeEngine == KeyKeyTextService::ActiveEngine::None && !service->m_cinEngine.IsLoaded(); }
};

namespace
{
    unsigned int mailCalls = 0;
    INT_PTR mailResult = 33;
    HWND mailOwner = nullptr;
    std::wstring mailOperation;
    std::wstring mailUri;
    bool mailHasParameters = false;
    bool mailHasDirectory = false;
    int mailShow = 0;
    bool reportCheck = false;
    unsigned int reportDialogs = 0;
}

HINSTANCE WINAPI OpenTPMTestShellExecuteW(HWND owner, LPCWSTR operation,
    LPCWSTR uri, LPCWSTR parameters, LPCWSTR directory, INT show)
{
    ++mailCalls;
    mailOwner = owner;
    mailOperation = operation ? operation : L"";
    mailUri = uri ? uri : L"";
    mailHasParameters = parameters != nullptr;
    mailHasDirectory = directory != nullptr;
    mailShow = show;
    return reinterpret_cast<HINSTANCE>(mailResult);
}

namespace
{
    unsigned int cases = 0;
    unsigned int failures = 0;
    const wchar_t kTestSettingsPrefix[] = L"Software\\OpenTPM\\Tests\\MenuLanguage-";

    void Check(bool passed, const char* name)
    {
        ++cases;
        if (!passed)
            ++failures;
        std::printf("case=%s passed=%d\n", name, passed);
    }

    bool TestSettingsKey(const std::wstring& key)
    {
        const std::wstring prefix(kTestSettingsPrefix);
        const std::wstring suffix = key.substr(0, prefix.size()) == prefix ?
            key.substr(prefix.size()) : L"";
        return !suffix.empty() && suffix.size() < 80 &&
            suffix.find(L'-') != std::wstring::npos &&
            suffix.find_first_not_of(L"0123456789-") == std::wstring::npos;
    }

    bool ProbeLanguage(const std::wstring& key, KeyKeyTSF::FunctionMenu::Language language)
    {
        if (!TestSettingsKey(key)) return false;
        std::wstring executable(32768, L'\0');
        const DWORD length = GetModuleFileNameW(nullptr, &executable[0],
            static_cast<DWORD>(executable.size()));
        if (!length || length >= executable.size()) return false;
        executable.resize(length);
        std::wstring command = L"\"" + executable + L"\" --language-probe \"" + key +
            L"\" " + (language == KeyKeyTSF::FunctionMenu::Language::TraditionalChinese ? L"1" : L"2") +
            L" " + std::to_wstring(static_cast<unsigned>(KeyKeyTSF::FunctionMenu::ErrorPolicy()));
        STARTUPINFOW startup = { sizeof(startup) };
        PROCESS_INFORMATION process = {};
        if (!CreateProcessW(executable.c_str(), &command[0], nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) return false;
        CloseHandle(process.hThread);
        const DWORD waited = WaitForSingleObject(process.hProcess, 5000);
        DWORD exitCode = 1;
        if (waited == WAIT_OBJECT_0)
            GetExitCodeProcess(process.hProcess, &exitCode);
        else {
            // Only terminate the isolated child created by this test.
            TerminateProcess(process.hProcess, 2);
            WaitForSingleObject(process.hProcess, 1000);
        }
        CloseHandle(process.hProcess);
        return waited == WAIT_OBJECT_0 && exitCode == 0;
    }

    std::string ReadBytes(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file), {});
    }

    std::wstring Utf8(const std::string& bytes)
    {
        const int size = static_cast<int>(bytes.size());
        const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
            bytes.data(), size, nullptr, 0);
        if (!count)
            return {};
        std::wstring result(count, L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
            bytes.data(), size, &result[0], count);
        return result;
    }

    std::vector<std::wstring> MenuLabels(const std::filesystem::path& path)
    {
        std::wistringstream lines(Utf8(ReadBytes(path)));
        std::vector<std::wstring> labels;
        std::wstring line;
        while (std::getline(lines, line)) {
            const size_t first = line.find_first_not_of(L"│├└┌ \t\r");
            const size_t last = line.find_last_not_of(L" \t\r");
            if (first != std::wstring::npos)
                labels.push_back(line.substr(first, last - first + 1));
        }
        return labels;
    }

    struct NativeItem { UINT id; UINT state; UINT type; int depth; std::wstring label; };

    void ReadMenu(HMENU menu, int depth, std::vector<NativeItem>& result)
    {
        for (int index = 0; index < GetMenuItemCount(menu); ++index) {
            wchar_t label[128] = {};
            MENUITEMINFOW item = { sizeof(item) };
            item.fMask = MIIM_ID | MIIM_STATE | MIIM_FTYPE | MIIM_STRING | MIIM_SUBMENU;
            item.dwTypeData = label;
            item.cch = ARRAYSIZE(label);
            if (!GetMenuItemInfoW(menu, index, TRUE, &item))
                continue;
            result.push_back({ item.wID, item.fState, item.fType, depth, label });
            if (item.hSubMenu)
                ReadMenu(item.hSubMenu, depth + 1, result);
        }
    }

    class FakeMenu final : public ITfMenu
    {
    public:
        struct Item { UINT id; DWORD flags; std::wstring label; FakeMenu* child; };
        std::vector<Item> items;
        bool fail = false;

        STDMETHODIMP QueryInterface(REFIID iid, void** result) override
        {
            if (!result) return E_INVALIDARG;
            *result = nullptr;
            if (iid != IID_IUnknown && iid != IID_ITfMenu) return E_NOINTERFACE;
            *result = static_cast<ITfMenu*>(this);
            AddRef();
            return S_OK;
        }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override
        {
            const ULONG remaining = --references;
            if (!remaining) delete this;
            return remaining;
        }
        STDMETHODIMP AddMenuItem(UINT id, DWORD flags, HBITMAP, HBITMAP,
            const WCHAR* text, ULONG length, ITfMenu** submenu) override
        {
            if (fail) return E_FAIL;
            const bool child = (flags & TF_LBMENUF_SUBMENU) != 0;
            if (child != (submenu != nullptr) || (submenu && *submenu))
                return E_INVALIDARG;
            FakeMenu* created = child ? new FakeMenu() : nullptr;
            items.push_back({ id, flags, std::wstring(text, length), created });
            if (submenu) {
                created->AddRef();
                *submenu = created;
            }
            return S_OK;
        }
        bool Matches(HMENU menu) const
        {
            if (GetMenuItemCount(menu) != static_cast<int>(items.size())) return false;
            for (size_t index = 0; index < items.size(); ++index) {
                wchar_t label[128] = {};
                MENUITEMINFOW native = { sizeof(native) };
                native.fMask = MIIM_ID | MIIM_STATE | MIIM_FTYPE | MIIM_STRING | MIIM_SUBMENU;
                native.dwTypeData = label;
                native.cch = ARRAYSIZE(label);
                if (!GetMenuItemInfoW(menu, static_cast<UINT>(index), TRUE, &native))
                    return false;
                const Item& item = items[index];
                const DWORD expected = ((native.fType & MFT_SEPARATOR) ? TF_LBMENUF_SEPARATOR : 0) |
                    (native.hSubMenu ? TF_LBMENUF_SUBMENU : 0) |
                    ((native.fState & MFS_DISABLED) ? TF_LBMENUF_GRAYED : 0);
                if (item.id != native.wID || item.flags != expected || item.label != label ||
                    (native.hSubMenu && (!item.child || !item.child->Matches(native.hSubMenu))))
                    return false;
            }
            return true;
        }
    private:
        ~FakeMenu() { for (const auto& item : items) if (item.child) item.child->Release(); }
        ULONG references = 1;
    };

    bool MenuMatches(KeyKeyTSF::LangBarItem* item,
        KeyKeyTSF::FunctionMenu::Language language, bool simplifiedOutput = false)
    {
        HMENU root = KeyKeyTSF::FunctionMenu::Load(language, simplifiedOutput);
        if (!root) return false;
        FakeMenu* menu = new FakeMenu();
        const bool matched = item->InitMenu(menu) == S_OK &&
            menu->Matches(GetSubMenu(root, 0));
        menu->Release();
        DestroyMenu(root);
        return matched;
    }

    bool OutputLabels(const std::vector<NativeItem>& items,
        KeyKeyTSF::FunctionMenu::Language language, bool simplifiedOutput)
    {
        unsigned int marks = 0;
        unsigned int outputs = 0;
        for (const auto& item : items) {
            if (item.id != IDM_SIMPLIFIED_OUTPUT && item.id != IDM_TRADITIONAL_OUTPUT)
                continue;
            for (wchar_t character : item.label)
                if (character == L'\xff0a') ++marks;
            const bool simplified = item.id == IDM_SIMPLIFIED_OUTPUT;
            std::wstring expected = language == KeyKeyTSF::FunctionMenu::Language::TraditionalChinese ?
                (simplified ? L"简体输出" : L"繁體輸出") :
                (simplified ? L"Simplified Chinese Output" : L"Traditional Chinese Output");
            if (simplified == simplifiedOutput) expected += L"\xff0a";
            if (item.label != expected || (item.state & MFS_DISABLED)) return false;
            ++outputs;
        }
        return outputs == 2 && marks == 1;
    }

    bool ErrorLabels(const std::vector<NativeItem>& items,
        KeyKeyTSF::FunctionMenu::Language language, KeyKeyTSF::CompositionErrorPolicy policy)
    {
        unsigned found = 0, marks = 0;
        const UINT ids[] = { IDM_LEAVE_RADICALS, IDM_DELETE_INVALID_RADICALS, IDM_CLEAR_RADICALS };
        const wchar_t* chinese[] = { L"維持原樣", L"刪除無效字根", L"刪除全部字根" };
        const wchar_t* english[] = { L"Leave it", L"Delete invalid radicals", L"Clear all" };
        for (const auto& item : items) {
            for (unsigned index = 0; index < ARRAYSIZE(ids); ++index) {
                if (item.id != ids[index]) continue;
                std::wstring expected = language == KeyKeyTSF::FunctionMenu::Language::TraditionalChinese ?
                    chinese[index] : english[index];
                if (index == static_cast<unsigned>(policy)) expected += L"\xff0a";
                if (item.label != expected || (item.state & MFS_DISABLED)) return false;
                for (wchar_t character : item.label) if (character == L'\xff0a') ++marks;
                ++found;
            }
        }
        return found == 3 && marks == 1;
    }

    bool SoundLabels(const std::vector<NativeItem>& items,
        KeyKeyTSF::FunctionMenu::Language language, bool enabled, bool custom, bool hasFiles = true)
    {
        unsigned found = 0, marks = 0;
        for (const auto& item : items) {
            const bool chinese = language == KeyKeyTSF::FunctionMenu::Language::TraditionalChinese;
            if (item.id == IDM_ERROR_SOUND_ENABLE) {
                std::wstring expected = chinese ? L"啟用" : L"enable";
                if (enabled) expected += L"\xff0a";
                if (item.label != expected || (item.state & MFS_DISABLED)) return false;
            }
            else if (item.id == IDM_CUSTOM_SOUND) {
                std::wstring expected = chinese ? L"自訂音效" : L"Custom sound";
                if (custom) expected += L"\xff0a";
                if (item.label != expected || item.depth != 2 || (item.state & MFS_DISABLED)) return false;
                for (wchar_t character : item.label) if (character == L'\xff0a') ++marks;
            }
            else if (item.id == IDM_DEFAULT_SOUND) {
                std::wstring expected = chinese ? L"使用預設" : L"Use default";
                if (!custom) expected += L"\xff0a";
                if (item.label != expected || (item.state & MFS_DISABLED)) return false;
                for (wchar_t character : item.label) if (character == L'\xff0a') ++marks;
            }
            else if (item.id == IDM_ADD_SOUND) {
                if (item.label != (chinese ? L"新增音效檔" : L"Add Sound File") ||
                    item.depth != 3 || (item.state & MFS_DISABLED)) return false;
            }
            else if (item.id == IDM_SELECT_SOUND) {
                if (item.label != (chinese ? L"選擇音效檔" : L"Select Sound File") ||
                    item.depth != 3 || ((item.state & MFS_DISABLED) != 0) == hasFiles) return false;
            }
            else continue;
            ++found;
        }
        return found == 5 && marks == 1;
    }

    HRESULT CancelSoundPicker(IFileOpenDialog*)
    { return HRESULT_FROM_WIN32(ERROR_CANCELLED); }

    std::wstring WindowText(HWND window)
    {
        std::wstring text(static_cast<size_t>(GetWindowTextLengthW(window)) + 1, L'\0');
        const int copied = GetWindowTextW(window, &text[0], static_cast<int>(text.size()));
        text.resize(copied);
        return text;
    }

    struct DialogCheck
    {
        std::wstring text;
        bool chinese;
        int closeMode;
        bool observed = false;
        bool matched = false;
    };
    DialogCheck* dialogCheck = nullptr;

    LRESULT CALLBACK DialogHook(int code, WPARAM wParam, LPARAM lParam)
    {
        if (code == HCBT_ACTIVATE && reportCheck) {
            ++reportDialogs;
            PostMessageW(reinterpret_cast<HWND>(wParam), WM_COMMAND, IDYES, 0);
        }
        if (code == HCBT_ACTIVATE && dialogCheck && !dialogCheck->observed) {
            HWND window = reinterpret_cast<HWND>(wParam);
            HWND edit = GetDlgItem(window, IDC_ABOUT_TEXT);
            if (edit) {
                dialogCheck->observed = true;
                const LONG_PTR style = GetWindowLongPtrW(edit, GWL_STYLE);
                dialogCheck->matched = WindowText(edit) == dialogCheck->text &&
                    WindowText(window) == (dialogCheck->chinese ? L"OpenTPM - 關於" : L"OpenTPM - About") &&
                    WindowText(GetDlgItem(window, IDOK)) == (dialogCheck->chinese ? L"關閉" : L"Close") &&
                    (style & ES_READONLY) && (style & ES_MULTILINE) && (style & WS_VSCROLL) &&
                    !(style & ES_AUTOHSCROLL) && g_moduleReferenceCount > 0;
                if (dialogCheck->closeMode == 0)
                    PostMessageW(window, WM_COMMAND, IDOK, 0);
                else if (dialogCheck->closeMode == 1)
                    PostMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0);
                else
                    PostMessageW(window, WM_CLOSE, 0, 0);
            }
        }
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }

    void CALLBACK DialogTimeout(HWND, UINT, UINT_PTR, DWORD)
    {
        // A broken dialog must fail this isolated test instead of hanging the host.
        PostQuitMessage(1);
    }

    bool CheckReport(KeyKeyTSF::LangBarItem* item)
    {
        HHOOK hook = SetWindowsHookExW(WH_CBT, DialogHook, nullptr, GetCurrentThreadId());
        if (!hook) return false;
        const UINT_PTR timeout = SetTimer(nullptr, 0, 5000, DialogTimeout);
        if (!timeout) { UnhookWindowsHookEx(hook); return false; }
        reportCheck = true;
        reportDialogs = 0;
        mailCalls = 0;
        mailUri.clear();
        const HRESULT hr = item->OnMenuSelect(IDM_ERROR_REPORT);
        reportCheck = false;
        KillTimer(nullptr, timeout);
        UnhookWindowsHookEx(hook);
        return hr == S_OK && reportDialogs == 0;
    }

    bool popupEntered = false;
    bool popupOwnerFound = false;
    UINT popupSelection = 0;
    bool popupSelectionPosted = false;
    int popupSelectionStep = 0;
    bool popupTimedOut = false;

    void PopupKey(HWND owner, UINT key)
    {
        const LPARAM flags = 1 | (MapVirtualKeyW(key, MAPVK_VK_TO_VSC) << 16) |
            (key == VK_DOWN ? (1 << 24) : 0);
        PostMessageW(owner, WM_KEYDOWN, key, flags);
        PostMessageW(owner, WM_KEYUP, key, flags | static_cast<LPARAM>(0xc0000000U));
    }

    BOOL CALLBACK FindPopupOwner(HWND window, LPARAM)
    {
        wchar_t className[32] = {};
        GetClassNameW(window, className, ARRAYSIZE(className));
        if (!_wcsicmp(className, L"STATIC") && WindowText(window) == L"OpenTPM") {
            popupOwnerFound = true;
            if (popupSelection && !popupSelectionPosted) {
                // Messages target only the popup owner in this isolated test's
                // thread; never inject keyboard input into the user's desktop.
                const int position = popupSelection == IDM_SIMPLIFIED_OUTPUT ? 2 : 3;
                if (popupSelectionStep++ <= position)
                    PopupKey(window, VK_DOWN);
                else {
                    PopupKey(window, VK_RETURN);
                    popupSelectionPosted = true;
                }
                popupEntered = true;
            }
        }
        return TRUE;
    }

    void CALLBACK ClosePopup(HWND, UINT, UINT_PTR, DWORD)
    {
        EnumThreadWindows(GetCurrentThreadId(), FindPopupOwner, 0);
        if (!popupSelection)
            popupEntered = EndMenu() != FALSE || popupEntered;
    }

    void CALLBACK PopupTimeout(HWND, UINT, UINT_PTR, DWORD)
    {
        popupTimedOut = true;
        EndMenu();
    }

    bool CheckPopup(KeyKeyTSF::LangBarItem* item, UINT selection = 0)
    {
        popupEntered = false;
        popupOwnerFound = false;
        popupSelection = selection;
        popupSelectionPosted = false;
        popupSelectionStep = 0;
        popupTimedOut = false;
        const UINT_PTR timeout = SetTimer(nullptr, 0, 5000, PopupTimeout);
        const UINT_PTR cancel = SetTimer(nullptr, 0, selection ? 100 : 30, ClosePopup);
        if (!timeout || !cancel) {
            if (timeout) KillTimer(nullptr, timeout);
            if (cancel) KillTimer(nullptr, cancel);
            return false;
        }
        // Keep the physical pointer outside this test menu so hover state does
        // not change the deterministic keyboard-navigation sequence.
        const POINT point = { 0, 0 };
        const HRESULT hr = item->OnClick(TF_LBI_CLK_RIGHT, point, nullptr);
        KillTimer(nullptr, cancel);
        KillTimer(nullptr, timeout);
        popupSelection = 0;
        return hr == S_OK && popupEntered && popupOwnerFound && !popupTimedOut &&
            (!selection || popupSelectionPosted);
    }

    bool CheckDialog(KeyKeyTSF::FunctionMenu::Language language,
        const std::wstring& text, int closeMode, KeyKeyTSF::LangBarItem* item = nullptr)
    {
        DialogCheck expected = { text,
            language == KeyKeyTSF::FunctionMenu::Language::TraditionalChinese, closeMode };
        const LONG references = g_moduleReferenceCount;
        HHOOK hook = SetWindowsHookExW(WH_CBT, DialogHook, nullptr, GetCurrentThreadId());
        if (!hook) return false;
        const UINT_PTR timeout = SetTimer(nullptr, 0, 5000, DialogTimeout);
        if (!timeout) { UnhookWindowsHookEx(hook); return false; }
        dialogCheck = &expected;
        const HRESULT hr = item ? item->OnMenuSelect(IDM_ABOUT) :
            KeyKeyTSF::FunctionMenu::ShowAbout(language);
        dialogCheck = nullptr;
        KillTimer(nullptr, timeout);
        UnhookWindowsHookEx(hook);
        return hr == S_OK && expected.observed && expected.matched &&
            references == g_moduleReferenceCount;
    }
}

int wmain(int argc, wchar_t** argv)
{
    using namespace KeyKeyTSF;
    using FunctionMenu::Language;
    if (argc == 5 && !wcscmp(argv[1], L"--language-probe")) {
        const std::wstring key(argv[2]);
        if (!TestSettingsKey(key) || (wcscmp(argv[3], L"1") && wcscmp(argv[3], L"2")))
            return 2;
        FunctionMenu::SetTestSettingsKey(key);
        const Language expected = !wcscmp(argv[3], L"1") ?
            Language::TraditionalChinese : Language::English;
        return FunctionMenu::UserLanguage() == expected &&
            static_cast<unsigned>(FunctionMenu::ErrorPolicy()) == wcstoul(argv[4], nullptr, 10) ? 0 : 1;
    }
    if (argc != 2) return 2;
    g_moduleInstance = GetModuleHandleW(nullptr);
    const std::filesystem::path inputs(argv[1]);
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) return 2;
    const std::wstring settingsKey = std::wstring(kTestSettingsPrefix) +
        std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    FunctionMenu::SetTestSettingsKey(settingsKey);
    HKEY settings = nullptr;
    const LSTATUS exists = RegOpenKeyExW(HKEY_CURRENT_USER, settingsKey.c_str(), 0,
        KEY_QUERY_VALUE | KEY_WOW64_64KEY, &settings);
    if (exists != ERROR_FILE_NOT_FOUND) {
        if (settings) RegCloseKey(settings);
        CoUninitialize();
        return 2;
    }
    const Language windowsLanguage = FunctionMenu::UserLanguage();
    DWORD disposition = 0;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, settingsKey.c_str(), 0, nullptr, 0,
        KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_ENUMERATE_SUB_KEYS | DELETE | READ_CONTROL | WRITE_DAC |
        KEY_WOW64_64KEY, nullptr, &settings,
        &disposition) != ERROR_SUCCESS || disposition != REG_CREATED_NEW_KEY) {
        if (settings) RegCloseKey(settings);
        CoUninitialize();
        return 2;
    }
    wchar_t soundTemp[MAX_PATH] = {}, soundWindows[MAX_PATH] = {};
    if (!GetTempPathW(MAX_PATH, soundTemp) || !GetWindowsDirectoryW(soundWindows, MAX_PATH)) return 2;
    const std::filesystem::path soundDirectory = std::filesystem::path(soundTemp) /
        (L"OpenTPM-MenuSoundTest-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
            std::to_wstring(GetTickCount64()));
    if (!std::filesystem::create_directory(soundDirectory)) return 2;
    const auto tableDirectory = soundDirectory / L"Tables";
    if (!std::filesystem::create_directory(tableDirectory)) return 2;
    CinTableStorage::SetTestManagedDirectory(tableDirectory.wstring());
    const auto defaultSound = soundDirectory / L"Windows Critical Stop.wav";
    const auto customSound = soundDirectory / L"custom.wav";
    std::filesystem::copy_file(std::filesystem::path(soundWindows) / L"Media\\Windows Critical Stop.wav", defaultSound);
    std::filesystem::copy_file(defaultSound, customSound);
    ErrorSound::SetTestStorage(soundDirectory.wstring(), settingsKey);
    Check(FunctionMenu::UserLanguage() == windowsLanguage, "missing_menu_language_uses_windows_default");
    Check(FunctionMenu::SetLanguage(Language::TraditionalChinese) == S_OK &&
        FunctionMenu::UserLanguage() == Language::TraditionalChinese,
        "traditional_menu_language_overrides_windows_default");
    Check(ProbeLanguage(settingsKey, Language::TraditionalChinese),
        "traditional_menu_language_persists_in_new_process");
    Check(FunctionMenu::SetLanguage(Language::English) == S_OK &&
        FunctionMenu::UserLanguage() == Language::English,
        "english_menu_language_overrides_windows_default");
    Check(ProbeLanguage(settingsKey, Language::English),
        "english_menu_language_persists_in_new_process");
    const DWORD invalidValues[] = { 0, 3, MAXDWORD };
    for (DWORD invalid : invalidValues) {
        Check(RegSetValueExW(settings, L"MenuLanguage", 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&invalid), sizeof(invalid)) == ERROR_SUCCESS &&
            FunctionMenu::UserLanguage() == windowsLanguage,
            "invalid_menu_language_dword_uses_windows_default");
    }
    const wchar_t wrongType[] = L"1";
    Check(RegSetValueExW(settings, L"MenuLanguage", 0, REG_SZ,
        reinterpret_cast<const BYTE*>(wrongType), sizeof(wrongType)) == ERROR_SUCCESS &&
        FunctionMenu::UserLanguage() == windowsLanguage,
        "menu_language_string_uses_windows_default");
    Check(RegDeleteValueW(settings, L"MenuLanguage") == ERROR_SUCCESS &&
        FunctionMenu::UserLanguage() == windowsLanguage,
        "deleted_menu_language_restores_windows_default");

    for (const auto locale : { L"zh-TW", L"zh-HK", L"zh-MO", L"zh-Hant", L"zh-Hant-TW", L"ZH-tw" })
        Check(FunctionMenu::LanguageForLocale(locale) == Language::TraditionalChinese, "traditional_ui_language");
    for (const auto locale : { L"en-US", L"en-GB", L"en", L"zh-CN", L"zh-Hans-TW", L"ja-JP", L"fr-FR", L"", static_cast<const wchar_t*>(nullptr) })
        Check(FunctionMenu::LanguageForLocale(locale) == Language::English, "english_or_unsupported_ui_language");

    Check(FunctionMenu::ErrorPolicy() == CompositionErrorPolicy::Keep,
        "missing_error_policy_defaults_to_keep");
    DWORD invalidPolicy = 3;
    Check(RegSetValueExW(settings, L"CompositionErrorPolicy", 0, REG_DWORD,
        reinterpret_cast<const BYTE*>(&invalidPolicy), sizeof(invalidPolicy)) == ERROR_SUCCESS &&
        FunctionMenu::ErrorPolicy() == CompositionErrorPolicy::Keep, "invalid_error_policy_defaults_to_keep");
    Check(RegSetValueExW(settings, L"CompositionErrorPolicy", 0, REG_SZ,
        reinterpret_cast<const BYTE*>(L"1"), 2 * sizeof(wchar_t)) == ERROR_SUCCESS &&
        FunctionMenu::ErrorPolicy() == CompositionErrorPolicy::Keep, "wrong_type_error_policy_defaults_to_keep");
    Check(RegDeleteValueW(settings, L"CompositionErrorPolicy") == ERROR_SUCCESS &&
        FunctionMenu::SetErrorPolicy(static_cast<CompositionErrorPolicy>(3)) == E_INVALIDARG,
        "invalid_policy_write_is_rejected");
    const int expectedDepth[] = { 0,0,0,0,0,0,0,1,2,2,2,3,3,1,2,2,2,0 };
    std::wstring about[2];
    for (int index = 0; index < 2; ++index) {
        const Language language = index == 0 ? Language::TraditionalChinese : Language::English;
        HMENU root = FunctionMenu::Load(language);
        HMENU popup = root ? GetSubMenu(root, 0) : nullptr;
        Check(root && popup && GetMenuItemCount(popup) == 8, "native_menu_eight_top_level_items_without_method_selector");
        std::vector<NativeItem> items;
        if (popup) ReadMenu(popup, 0, items);
        auto expectedLabels = MenuLabels(inputs / (index == 0 ? L"功能表.txt" : L"功能表_Eng.txt"));
        if (expectedLabels.size() == 21) {
            expectedLabels[12] = index == 0 ? L"简体输出" : L"Simplified Chinese Output";
            expectedLabels.insert(expectedLabels.begin() + 13, index == 0 ?
                L"繁體輸出\xff0a" : L"Traditional Chinese Output\xff0a");
            expectedLabels.insert(expectedLabels.begin() + 12, L"");
            expectedLabels.insert(expectedLabels.begin() + 15, L"");
            expectedLabels[18] += L"\xff0a";
            expectedLabels.insert(expectedLabels.begin() + 20, index == 0 ?
                L"使用預設音效" : L"Use default sound");
            expectedLabels[22] = index == 0 ? L"維持原樣\xff0a" : L"Leave it\xff0a";
            expectedLabels.insert(expectedLabels.begin() + 23, index == 0 ?
                L"刪除無效字根" : L"Delete invalid radicals");
            for (unsigned removed : { 11U, 10U, 8U, 7U, 4U })
                expectedLabels.erase(expectedLabels.begin() + removed);
            expectedLabels[3] += L"\xff0a";
            expectedLabels[14] = index == 0 ? L"使用預設\xff0a" : L"Use default\xff0a";
            expectedLabels[15] = index == 0 ? L"自訂音效" : L"Custom sound";
            expectedLabels.insert(expectedLabels.begin() + 16, index == 0 ? L"新增音效檔" : L"Add Sound File");
            expectedLabels.insert(expectedLabels.begin() + 17, index == 0 ? L"選擇音效檔" : L"Select Sound File");
            expectedLabels.erase(expectedLabels.begin() + 2, expectedLabels.begin() + 7);
        }
        bool labelsMatch = expectedLabels.size() == 18 && items.size() == 18;
        bool depthsMatch = labelsMatch;
        bool availability = labelsMatch;
        bool separatorsMatch = labelsMatch;
        unsigned separators = 0;
        std::set<UINT> identifiers;
        for (size_t position = 0; position < items.size(); ++position) {
            const auto& item = items[position];
            identifiers.insert(item.id);
            if (position < expectedLabels.size()) labelsMatch &= item.label == expectedLabels[position];
            if (position < ARRAYSIZE(expectedDepth)) depthsMatch &= item.depth == expectedDepth[position];
            const bool separator = (item.type & MFT_SEPARATOR) != 0;
            if (separator) ++separators;
            separatorsMatch &= separator == (position == 2 || position == 5);
            if (!separator)
                availability &= (item.state & MFS_DISABLED) == 0;
        }
        Check(labelsMatch, "menu_labels_preserve_remaining_features_without_method_selector");
        Check(depthsMatch && identifiers.size() == 17, "all_menu_levels_ids_and_separators");
        Check(separatorsMatch && separators == 2, "output_items_are_bounded_by_two_separators");
        Check(availability, "about_language_outputs_report_and_submenu_parents_enabled");
        Check(OutputLabels(items, language, false), "default_traditional_output_has_only_active_fullwidth_mark");
        Check(SoundLabels(items, language, true, false), "default_and_enable_marks_are_independent");
        Check(ErrorLabels(items, language, CompositionErrorPolicy::Keep), "three_error_options_enabled_keep_has_only_mark");
        FakeMenu* tsf = new FakeMenu();
        Check(FunctionMenu::CopyToTsf(popup, tsf) == S_OK && tsf->Matches(popup), "native_and_tsf_menus_identical");
        tsf->Release();
        FakeMenu* failed = new FakeMenu();
        failed->fail = true;
        Check(FunctionMenu::CopyToTsf(popup, failed) == E_FAIL, "tsf_menu_failure_is_propagated");
        failed->Release();
        Check(FunctionMenu::CopyToTsf(nullptr, nullptr) == E_INVALIDARG, "invalid_menu_rejected");
        if (root) DestroyMenu(root);
        root = FunctionMenu::Load(language, true);
        popup = root ? GetSubMenu(root, 0) : nullptr;
        items.clear();
        if (popup) ReadMenu(popup, 0, items);
        Check(root && OutputLabels(items, language, true), "simplified_output_has_only_active_fullwidth_mark");
        tsf = new FakeMenu();
        Check(FunctionMenu::CopyToTsf(popup, tsf) == S_OK && tsf->Matches(popup),
            "simplified_native_and_tsf_labels_and_enabled_states_identical");
        tsf->Release();
        if (root) DestroyMenu(root);

        for (const auto policy : { CompositionErrorPolicy::Keep, CompositionErrorPolicy::DeleteInvalid,
            CompositionErrorPolicy::DeleteAll }) {
            Check(FunctionMenu::SetErrorPolicy(policy) == S_OK && FunctionMenu::ErrorPolicy() == policy,
                "error_policy_persists_in_native64_registry");
            root = FunctionMenu::Load(language);
            popup = root ? GetSubMenu(root, 0) : nullptr;
            items.clear();
            if (popup) ReadMenu(popup, 0, items);
            tsf = new FakeMenu();
            Check(root && ErrorLabels(items, language, policy) &&
                FunctionMenu::CopyToTsf(popup, tsf) == S_OK && tsf->Matches(popup),
                "each_error_policy_has_single_mark_in_native_and_tsf_menus");
            tsf->Release();
            if (root) DestroyMenu(root);
            Check(FunctionMenu::SetLanguage(language) == S_OK && ProbeLanguage(settingsKey, language),
                "fresh_process_reads_saved_error_policy_and_language");
        }
        Check(FunctionMenu::SetErrorPolicy(CompositionErrorPolicy::Keep) == S_OK,
            "restore_test_default_error_policy");

        for (bool enabled : { false, true }) {
            for (bool custom : { false, true }) {
                Check(ErrorSound::SetEnabled(enabled) && ErrorSound::SetFileName(
                    custom ? L"custom.wav" : L"Windows Critical Stop.wav"), "set_isolated_sound_state");
                root = FunctionMenu::Load(language);
                popup = root ? GetSubMenu(root, 0) : nullptr;
                items.clear();
                if (popup) ReadMenu(popup, 0, items);
                Check(root && SoundLabels(items, language, enabled, custom) &&
                    ErrorSound::Enabled() == enabled, "sound_menu_labels_and_availability_follow_independent_states");
                tsf = new FakeMenu();
                Check(FunctionMenu::CopyToTsf(popup, tsf) == S_OK && tsf->Matches(popup),
                    "sound_native_and_tsf_states_identical");
                tsf->Release();
                if (root) DestroyMenu(root);
            }
        }
        ErrorSound::UseDefault();
        ErrorSound::SetEnabled(true);

        const auto hiddenCustom = soundDirectory / L"custom.tmp";
        std::filesystem::rename(customSound, hiddenCustom);
        root = FunctionMenu::Load(language);
        popup = root ? GetSubMenu(root, 0) : nullptr;
        items.clear();
        if (popup) ReadMenu(popup, 0, items);
        tsf = new FakeMenu();
        Check(root && SoundLabels(items, language, true, false, false) &&
            FunctionMenu::CopyToTsf(popup, tsf) == S_OK && tsf->Matches(popup),
            "default_only_library_disables_selection_but_keeps_add_and_source_enabled");
        tsf->Release();
        if (root) DestroyMenu(root);
        std::filesystem::rename(hiddenCustom, customSound);

        const std::string bytes = ReadBytes(inputs / (index == 0 ? L"coyanouce_ch.txt" : L"copyanouce_eng.txt"));
        HRSRC resource = FindResourceW(g_moduleInstance,
            MAKEINTRESOURCEW(index == 0 ? IDR_ABOUT_CH : IDR_ABOUT_EN), RT_RCDATA);
        const auto raw = static_cast<const char*>(LockResource(LoadResource(g_moduleInstance, resource)));
        const DWORD length = SizeofResource(g_moduleInstance, resource);
        Check(raw && !bytes.empty() && length == bytes.size() && !memcmp(raw, bytes.data(), length),
            "embedded_copyright_bytes_match_supplied_file");
        const std::wstring versionLine = index == 0
            ? L"\x7248\x672c\xff1a" OPENTPM_VERSION_WTEXT L"\r\n\r\n"
            : L"Version: " OPENTPM_VERSION_WTEXT L"\r\n\r\n";
        Check(FunctionMenu::LoadAboutText(language, about[index]) == S_OK &&
            about[index] == versionLine + Utf8(bytes),
            "about_displays_release_version_and_preserves_full_copyright_text");
        Check(CheckDialog(language, about[index], index), "readonly_localized_about_dialog_and_close_or_escape");
    }

    KeyKeyTextService* service = KeyKeyTextServiceTestAccess::Create();
    LangBarItem* item = new LangBarItem(service, LangBarItem::Kind::OutputState);
    TF_LANGBARITEMINFO info = {};
    Check(item->GetInfo(&info) == S_OK && info.guidItem == GUID_LBI_INPUTMODE &&
        (info.dwStyle & TF_LBI_STYLE_BTN_BUTTON), "existing_input_mode_item_preserved");
    FakeMenu* tsf = new FakeMenu();
    HMENU root = FunctionMenu::Load(FunctionMenu::UserLanguage());
    Check(item->InitMenu(tsf) == S_OK && tsf->Matches(GetSubMenu(root, 0)), "langbar_uses_windows_display_language");
    tsf->Release();
    DestroyMenu(root);
    const bool chinese = service->IsChineseMode();
    const bool simplified = service->IsSimplifiedOutput();
    const bool fullWidth = service->IsFullWidthMode();
    Check(CheckPopup(item), "right_click_native_popup_opens_and_cancels");
    Check(chinese == service->IsChineseMode() && simplified == service->IsSimplifiedOutput() &&
        fullWidth == service->IsFullWidthMode(), "right_click_cancel_preserves_modes");
    const Language outputMenuLanguage = FunctionMenu::UserLanguage();
    for (const Language outputLanguage : { Language::TraditionalChinese, Language::English }) {
        FunctionMenu::SetLanguage(outputLanguage);
        Check(item->OnMenuSelect(IDM_SIMPLIFIED_OUTPUT) == S_OK && service->IsSimplifiedOutput() &&
            MenuMatches(item, outputLanguage, true), "mouse_select_simplified_updates_actual_state_and_tsf_mark");
        Check(item->OnMenuSelect(IDM_SIMPLIFIED_OUTPUT) == S_OK && service->IsSimplifiedOutput(),
            "repeated_simplified_selection_is_not_toggle");
        Check(item->OnMenuSelect(IDM_TRADITIONAL_OUTPUT) == S_OK && !service->IsSimplifiedOutput() &&
            MenuMatches(item, outputLanguage), "mouse_select_traditional_updates_actual_state_and_tsf_mark");
        Check(item->OnMenuSelect(IDM_TRADITIONAL_OUTPUT) == S_OK && !service->IsSimplifiedOutput(),
            "repeated_traditional_selection_is_not_toggle");
        Check(chinese == service->IsChineseMode() && fullWidth == service->IsFullWidthMode(),
            "output_selection_preserves_chinese_english_and_width_modes");
        Check(CheckPopup(item, IDM_SIMPLIFIED_OUTPUT) && service->IsSimplifiedOutput() &&
            MenuMatches(item, outputLanguage, true), "native_popup_simplified_selection_updates_actual_state_and_mark");
        Check(CheckPopup(item, IDM_TRADITIONAL_OUTPUT) && !service->IsSimplifiedOutput() &&
            MenuMatches(item, outputLanguage), "native_popup_traditional_selection_updates_actual_state_and_mark");
    }
    FunctionMenu::SetLanguage(outputMenuLanguage);
    service->SetSimplifiedOutputFromLangBar(false);
    Check(service->OnSetFocus(FALSE) == S_OK && CheckPopup(item, IDM_SIMPLIFIED_OUTPUT) &&
        service->IsSimplifiedOutput() && MenuMatches(item, outputMenuLanguage, true) &&
        chinese == service->IsChineseMode() && fullWidth == service->IsFullWidthMode(),
        "native_output_selection_after_focus_loss_preserves_other_modes");
    service->SetSimplifiedOutputFromLangBar(simplified);
    const GUID simplifiedKey =
    { 0xe6c1aa52, 0xa112, 0x4f41, { 0x95, 0xd9, 0x46, 0xfb, 0xa0, 0xf2, 0x65, 0xeb } };
    const GUID traditionalKey =
    { 0x02fe5dcd, 0x0193, 0x4572, { 0x8c, 0xe6, 0x85, 0xc8, 0x7d, 0x76, 0x60, 0x76 } };
    KeyKeyTextServiceTestAccess::Active(service, true);
    BOOL eaten = FALSE;
    Check(service->OnPreservedKey(nullptr, simplifiedKey, &eaten) == S_OK && eaten &&
        service->IsSimplifiedOutput() && MenuMatches(item, FunctionMenu::UserLanguage(), true),
        "preserved_simplified_command_updates_menu_mark_without_global_keyboard_input");
    Check(service->OnPreservedKey(nullptr, traditionalKey, &eaten) == S_OK && eaten &&
        !service->IsSimplifiedOutput() && MenuMatches(item, FunctionMenu::UserLanguage()),
        "preserved_traditional_command_updates_menu_mark_without_global_keyboard_input");
    KeyKeyTextServiceTestAccess::Active(service, false);
    for (bool initialSimplified : { false, true }) {
        service->SetSimplifiedOutputFromLangBar(initialSimplified);
        KeyKeyTextServiceTestAccess::SecureActivation(service, true);
        Check(item->OnMenuSelect(IDM_SIMPLIFIED_OUTPUT) == S_FALSE &&
            item->OnMenuSelect(IDM_TRADITIONAL_OUTPUT) == S_FALSE &&
            service->IsSimplifiedOutput() == initialSimplified,
            "secure_activation_blocks_both_output_selections_without_false_mark");
        KeyKeyTextServiceTestAccess::SecureActivation(service, false);
        for (const InputScopePolicy policy : { InputScopePolicy::Secure, InputScopePolicy::NumericDirect }) {
            KeyKeyTextServiceTestAccess::Scope(service, policy);
            Check(item->OnMenuSelect(IDM_SIMPLIFIED_OUTPUT) == S_FALSE &&
                item->OnMenuSelect(IDM_TRADITIONAL_OUTPUT) == S_FALSE &&
                service->IsSimplifiedOutput() == initialSimplified,
                "secure_and_digits_scopes_block_both_output_selections_without_false_mark");
        }
        KeyKeyTextServiceTestAccess::Scope(service, InputScopePolicy::Normal);
        Check(KeyKeyTextServiceTestAccess::EngineUnavailable(service), "missing_table_has_no_input_engine");
        const UINT outputCommand = initialSimplified ? IDM_TRADITIONAL_OUTPUT : IDM_SIMPLIFIED_OUTPUT;
        Check(item->OnMenuSelect(outputCommand) == S_OK &&
            service->IsSimplifiedOutput() == !initialSimplified &&
            MenuMatches(item, FunctionMenu::UserLanguage(), !initialSimplified),
            "missing_table_output_command_changes_state_and_mark");
        Check(item->OnMenuSelect(outputCommand) == S_OK &&
            service->IsSimplifiedOutput() == !initialSimplified &&
            chinese == service->IsChineseMode() && fullWidth == service->IsFullWidthMode() &&
            KeyKeyTextServiceTestAccess::EngineUnavailable(service),
            "missing_table_repeated_output_command_is_not_toggle_and_preserves_modes");
    }
    service->SetSimplifiedOutputFromLangBar(simplified);
    bool noAction = true;
    for (UINT id = 401; id <= IDM_CLEAR_RADICALS; ++id)
        if (id != IDM_SIMPLIFIED_OUTPUT && id != IDM_ERROR_SOUND_ENABLE &&
            id != IDM_LEAVE_RADICALS && id != IDM_CLEAR_RADICALS)
            noAction &= item->OnMenuSelect(id) == S_OK;
    Check(noAction && chinese == service->IsChineseMode() && simplified == service->IsSimplifiedOutput() &&
        fullWidth == service->IsFullWidthMode(), "deferred_menu_ids_do_not_change_engine_modes");
    for (UINT id : { IDM_CLEAR_RADICALS, IDM_DELETE_INVALID_RADICALS, IDM_LEAVE_RADICALS }) {
        const auto policy = id == IDM_CLEAR_RADICALS ? CompositionErrorPolicy::DeleteAll :
            id == IDM_DELETE_INVALID_RADICALS ? CompositionErrorPolicy::DeleteInvalid : CompositionErrorPolicy::Keep;
        Check(item->OnMenuSelect(id) == S_OK && FunctionMenu::ErrorPolicy() == policy &&
            chinese == service->IsChineseMode() && simplified == service->IsSimplifiedOutput() &&
            fullWidth == service->IsFullWidthMode(), "langbar_error_policy_command_persists_without_mode_changes");
    }
    Check(item->OnMenuSelect(IDM_ERROR_SOUND_ENABLE) == S_OK && !ErrorSound::Enabled(),
        "sound_enable_menu_toggles_off");
    ErrorSound::SetTestPicker(CancelSoundPicker);
    Check(item->OnMenuSelect(IDM_CUSTOM_SOUND) == S_OK && !ErrorSound::Enabled() && ErrorSound::IsDefault(),
        "custom_submenu_parent_does_not_change_sound_source_or_enable_state");
    for (UINT id : { IDM_ADD_SOUND, IDM_SELECT_SOUND })
        Check(item->OnMenuSelect(id) == S_OK && !ErrorSound::Enabled() && ErrorSound::IsDefault(),
            "cancel_add_or_select_sound_menu_preserves_disabled_state_and_selection");
    ErrorSound::SetTestPicker(nullptr);
    Check(ErrorSound::SetFileName(L"custom.wav") && item->OnMenuSelect(IDM_DEFAULT_SOUND) == S_OK &&
        ErrorSound::IsDefault() && !ErrorSound::Enabled(), "default_sound_menu_preserves_disabled_state");
    Check(item->OnMenuSelect(IDM_ERROR_SOUND_ENABLE) == S_OK && ErrorSound::Enabled() && ErrorSound::IsDefault(),
        "sound_enable_menu_toggles_on_without_changing_file");
    Check(chinese == service->IsChineseMode() && simplified == service->IsSimplifiedOutput() &&
        fullWidth == service->IsFullWidthMode(), "sound_commands_preserve_input_modes");
    POINT point = {};
    Check(item->OnClick(TF_LBI_CLK_LEFT, point, nullptr) == S_OK &&
        chinese != service->IsChineseMode(), "left_click_still_switches_chinese_english");
    item->OnClick(TF_LBI_CLK_LEFT, point, nullptr);
    const Language language = FunctionMenu::UserLanguage();
    Check(CheckDialog(language, about[language == Language::TraditionalChinese ? 0 : 1], 2, item),
        "langbar_about_matches_displayed_menu_and_x_closes");
    Check(FunctionMenu::SetLanguage(Language::TraditionalChinese) == S_OK &&
        MenuMatches(item, Language::TraditionalChinese) && CheckPopup(item),
        "native_and_tsf_menus_use_traditional_override");
    Check(CheckDialog(Language::TraditionalChinese, about[0], 0, item),
        "traditional_override_about_matches_menu");
    Check(item->OnMenuSelect(IDM_MENU_LANGUAGE) == S_OK &&
        FunctionMenu::UserLanguage() == Language::English,
        "langbar_language_toggles_traditional_to_english");
    Check(CheckDialog(Language::English, about[1], 0, item),
        "language_toggle_updates_about_immediately");
    Check(MenuMatches(item, Language::English) && CheckPopup(item),
        "native_and_tsf_menus_use_english_override");
    LangBarItem* other = new LangBarItem(service, LangBarItem::Kind::OutputState);
    Check(MenuMatches(other, Language::English) &&
        CheckDialog(Language::English, about[1], 0, other),
        "new_langbar_uses_saved_english_language");
    Check(item->OnMenuSelect(IDM_MENU_LANGUAGE) == S_OK &&
        FunctionMenu::UserLanguage() == Language::TraditionalChinese &&
        CheckDialog(Language::TraditionalChinese, about[0], 0, item),
        "langbar_language_toggles_english_to_traditional");
    Check(MenuMatches(other, Language::TraditionalChinese) && CheckPopup(other) &&
        CheckDialog(Language::TraditionalChinese, about[0], 0, other),
        "other_langbar_reopens_with_saved_traditional_language");
    other->Release();
    // Deny new write handles only on the key created by this test; restore via
    // the existing WRITE_DAC handle before checking UI or deleting the key.
    DWORD securitySize = 0;
    RegGetKeySecurity(settings, DACL_SECURITY_INFORMATION, nullptr, &securitySize);
    std::vector<BYTE> savedSecurity(securitySize);
    ACL emptyAcl = {};
    SECURITY_DESCRIPTOR deniedSecurity = {};
    const bool denied = securitySize &&
        RegGetKeySecurity(settings, DACL_SECURITY_INFORMATION,
            savedSecurity.data(), &securitySize) == ERROR_SUCCESS &&
        InitializeAcl(&emptyAcl, sizeof(emptyAcl), ACL_REVISION) &&
        InitializeSecurityDescriptor(&deniedSecurity, SECURITY_DESCRIPTOR_REVISION) &&
        SetSecurityDescriptorDacl(&deniedSecurity, TRUE, &emptyAcl, FALSE) &&
        RegSetKeySecurity(settings, DACL_SECURITY_INFORMATION, &deniedSecurity) == ERROR_SUCCESS;
    const HRESULT directFailure = denied ? FunctionMenu::SetLanguage(Language::English) : E_UNEXPECTED;
    const HRESULT toggleFailure = denied ? item->OnMenuSelect(IDM_MENU_LANGUAGE) : E_UNEXPECTED;
    const HRESULT policyFailure = denied ? item->OnMenuSelect(IDM_CLEAR_RADICALS) : E_UNEXPECTED;
    const bool restored = !denied || RegSetKeySecurity(settings, DACL_SECURITY_INFORMATION,
        savedSecurity.data()) == ERROR_SUCCESS;
    Check(denied && restored && directFailure == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED) &&
        toggleFailure == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED) &&
        FunctionMenu::UserLanguage() == Language::TraditionalChinese &&
        CheckDialog(Language::TraditionalChinese, about[0], 0, item),
        "language_write_failure_preserves_saved_and_displayed_language");
    Check(denied && restored && policyFailure == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED) &&
        FunctionMenu::ErrorPolicy() == CompositionErrorPolicy::Keep,
        "policy_write_failure_preserves_selected_policy");
    Check(chinese == service->IsChineseMode() && simplified == service->IsSimplifiedOutput() &&
        fullWidth == service->IsFullWidthMode(), "menu_language_changes_preserve_input_modes");
    Check(CheckReport(item) && mailCalls == 1,
        "report_direct_mail_without_preview");
    Check(mailUri == L"mailto:richard.chu216@outlook.com?subject=OpenTPM%20error%20report" &&
        mailOperation == L"open" && !mailOwner && !mailHasParameters && !mailHasDirectory &&
        mailShow == SW_SHOWNORMAL, "report_opentpm_subject_and_recipient");
    Check(chinese == service->IsChineseMode() && simplified == service->IsSimplifiedOutput() &&
        fullWidth == service->IsFullWidthMode(), "report_preserves_input_modes");
    for (INT_PTR error : { 0, 31, 5 }) {
        mailResult = error;
        Check(CheckReport(item) && mailCalls == 1,
            "report_launch_failure_has_no_retry_or_custom_dialog");
    }
    mailResult = 33;
    KeyKeyTextServiceTestAccess::SecureActivation(service, true);
    Check(CheckReport(item) && mailCalls == 0, "report_secure_activation_is_blocked");
    KeyKeyTextServiceTestAccess::SecureActivation(service, false);
    KeyKeyTextServiceTestAccess::Scope(service, InputScopePolicy::Secure);
    Check(CheckReport(item) && mailCalls == 0, "report_secure_scope_is_blocked");
    KeyKeyTextServiceTestAccess::Scope(service, InputScopePolicy::Normal);
    Check(CheckReport(item) && mailCalls == 1, "report_normal_scope_reopens_mail");
    item->Release();
    service->Release();
    Check(g_moduleReferenceCount == 0, "no_module_or_service_reference_leak");
    const LSTATUS cleared = RegDeleteTreeW(settings, nullptr);
    RegCloseKey(settings);
    const LSTATUS removed = RegDeleteKeyExW(HKEY_CURRENT_USER, settingsKey.c_str(),
        KEY_WOW64_64KEY, 0);
    Check(cleared == ERROR_SUCCESS && removed == ERROR_SUCCESS,
        "isolated_menu_language_settings_removed");
    ErrorSound::SetTestStorage({}, {});
    CinTableStorage::SetTestManagedDirectory(L"");
    Check(std::filesystem::remove(tableDirectory), "only_owned_empty_menu_table_directory_removed");
    std::filesystem::remove(defaultSound);
    std::filesystem::remove(customSound);
    Check(std::filesystem::remove(soundDirectory), "only_owned_menu_sound_files_removed");
    CoUninitialize();
    std::printf("cases=%u failures=%u\n", cases, failures);
    return failures ? 1 : 0;
}
