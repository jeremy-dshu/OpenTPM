#include "TsfFunctionMenu.h"
#include "CinInputConfiguration.h"

#include <vector>
#include <filesystem>
#include <shellapi.h>

#include "KeyKeyTSFResources.h"
#include "OpenTPMVersion.h"
#include "TsfErrorSound.h"
#include "TsfTextService.h"
#if defined(OPENTPM_STANDARD_INSTALL)
#include "OpenTPMInstallLayout.h"
#endif

namespace
{
    const wchar_t kSettings[] = L"Software\\OpenTPM\\StoreTest";
#if defined(KEYKEY_TSF_FUNCTION_MENU_TEST)
    std::wstring g_testSettingsKey;
    HRESULT (*g_testCinPicker)(KeyKeyTSF::InputMethod, std::wstring*) = nullptr;
#endif

    const wchar_t* SettingsKey()
    {
#if defined(KEYKEY_TSF_FUNCTION_MENU_TEST)
        if (!g_testSettingsKey.empty()) return g_testSettingsKey.c_str();
#endif
        return kSettings;
    }

    HRESULT WriteSetting(const wchar_t* name, DWORD type, const void* value, DWORD size)
    {
        HKEY key = nullptr;
        LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, SettingsKey(), 0, nullptr,
            0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &key, nullptr);
        if (status != ERROR_SUCCESS) return HRESULT_FROM_WIN32(status);
        status = RegSetValueExW(key, name, 0, type,
            static_cast<const BYTE*>(value), size);
        RegCloseKey(key);
        return HRESULT_FROM_WIN32(status);
    }

    struct AboutParameters
    {
        KeyKeyTSF::FunctionMenu::Language language;
        const wchar_t* text;
    };

    INT_PTR CALLBACK AboutDialogProc(HWND window, UINT message,
        WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_INITDIALOG) {
            const auto parameters = reinterpret_cast<const AboutParameters*>(lParam);
            const bool chinese = parameters->language ==
                KeyKeyTSF::FunctionMenu::Language::TraditionalChinese;
            SetWindowTextW(window, chinese ? L"OpenTPM - \x95dc\x65bc" : L"OpenTPM - About");
            SetDlgItemTextW(window, IDC_ABOUT_TEXT, parameters->text);
            SetDlgItemTextW(window, IDOK, chinese ? L"\x95dc\x9589" : L"Close");

            MONITORINFO monitor = { sizeof(monitor) };
            RECT bounds = {};
            if (GetWindowRect(window, &bounds) && GetMonitorInfoW(
                MonitorFromWindow(GetWindow(window, GW_OWNER), MONITOR_DEFAULTTONEAREST),
                &monitor)) {
                const int width = bounds.right - bounds.left;
                const int height = bounds.bottom - bounds.top;
                SetWindowPos(window, nullptr,
                    monitor.rcWork.left + (monitor.rcWork.right - monitor.rcWork.left - width) / 2,
                    monitor.rcWork.top + (monitor.rcWork.bottom - monitor.rcWork.top - height) / 2,
                    0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            SendDlgItemMessageW(window, IDC_ABOUT_TEXT, EM_SETSEL, 0, 0);
            SetFocus(GetDlgItem(window, IDC_ABOUT_TEXT));
            return FALSE;
        }
        if (message == WM_CLOSE || (message == WM_COMMAND &&
            (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL))) {
            EndDialog(window, message == WM_CLOSE ? IDCANCEL : LOWORD(wParam));
            return TRUE;
        }
        return FALSE;
    }
}

namespace KeyKeyTSF
{
    namespace FunctionMenu
    {
        Language LanguageForLocale(const wchar_t* locale)
        {
            // Use the display language, never the active keyboard/input profile.
            const bool traditional = locale &&
                (!_wcsicmp(locale, L"zh-TW") || !_wcsicmp(locale, L"zh-HK") ||
                    !_wcsicmp(locale, L"zh-MO") || !_wcsicmp(locale, L"zh-Hant") ||
                    !_wcsnicmp(locale, L"zh-Hant-", 8));
            return traditional ? Language::TraditionalChinese : Language::English;
        }

        Language UserLanguage()
        {
            DWORD value = 0, size = sizeof(value);
            if (RegGetValueW(HKEY_CURRENT_USER, SettingsKey(), L"MenuLanguage",
                RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &value, &size) == ERROR_SUCCESS &&
                (value == 1 || value == 2))
                return value == 1 ? Language::TraditionalChinese : Language::English;
            ULONG count = 0;
            ULONG characters = 0;
            if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, nullptr, &characters)
                && characters) {
                std::vector<wchar_t> languages(characters);
                if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count,
                    languages.data(), &characters) && count)
                    return LanguageForLocale(languages.data());
            }
            wchar_t locale[LOCALE_NAME_MAX_LENGTH] = {};
            LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT),
                locale, ARRAYSIZE(locale), 0);
            return LanguageForLocale(locale);
        }

        HRESULT SetLanguage(Language language)
        {
            const DWORD value = language == Language::TraditionalChinese ? 1 : 2;
            return WriteSetting(L"MenuLanguage", REG_DWORD, &value, sizeof(value));
        }

        CompositionErrorPolicy ErrorPolicy()
        {
            DWORD value = 0, size = sizeof(value);
            if (RegGetValueW(HKEY_CURRENT_USER, SettingsKey(), L"CompositionErrorPolicy",
                RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &value, &size) != ERROR_SUCCESS ||
                value > static_cast<DWORD>(CompositionErrorPolicy::DeleteAll))
                return CompositionErrorPolicy::Keep;
            return static_cast<CompositionErrorPolicy>(value);
        }

        HRESULT SetErrorPolicy(CompositionErrorPolicy policy)
        {
            const DWORD value = static_cast<DWORD>(policy);
            if (value > static_cast<DWORD>(CompositionErrorPolicy::DeleteAll))
                return E_INVALIDARG;
            return WriteSetting(L"CompositionErrorPolicy", REG_DWORD, &value, sizeof(value));
        }

        InputMethodConfiguration InputConfiguration()
        {
            InputMethodConfiguration configuration;
            ReadInputConfiguration(&configuration);
            return configuration;
        }

        HRESULT ReadInputConfiguration(InputMethodConfiguration* configuration)
        {
            if (!configuration) return E_INVALIDARG;
            *configuration = {};
#if defined(KEYKEY_TSF_RELOAD_TEST) && !defined(KEYKEY_TSF_FUNCTION_MENU_TEST)
            // Older scope/reload suites do not configure a method-selector test key.
            return S_OK;
#else
#if defined(KEYKEY_TSF_FUNCTION_MENU_TEST)
            if (g_testSettingsKey.empty()) return E_ACCESSDENIED;
#endif
            return KeyKeyTSF::ReadInputConfiguration(SettingsKey(), configuration);
#endif
        }

        HRESULT SetInputConfiguration(const InputMethodConfiguration& configuration,
            const InputMethodConfiguration* expected)
        {
#if defined(KEYKEY_TSF_RELOAD_TEST) && !defined(KEYKEY_TSF_FUNCTION_MENU_TEST)
            (void)configuration;
            (void)expected;
            return E_ACCESSDENIED;
#else
            return WriteInputConfiguration(SettingsKey(), configuration, expected);
#endif
        }

        HRESULT ChooseCin(HWND owner, InputMethod method, std::wstring* version)
        {
            if (!version || !ValidInputMethod(method)) return E_INVALIDARG;
            version->clear();
#if defined(KEYKEY_TSF_FUNCTION_MENU_TEST)
            (void)owner;
            return g_testCinPicker ? g_testCinPicker(method, version) : S_FALSE;
#else
#if defined(OPENTPM_STANDARD_INSTALL)
            const auto root = InstallLayout::ProgramRoot(g_moduleInstance);
            if (root.empty()) return E_FAIL;
            const auto tool = root / L"Cininput.exe";
#else
            std::wstring legacyPath;
            if (!CinTableStorage::GetManagedTablePath(&legacyPath)) return E_FAIL;
            const auto tool = std::filesystem::path(legacyPath).parent_path().parent_path() /
                L"Cininput.exe";
#endif
            const DWORD attributes = GetFileAttributesW(tool.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES ||
                (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
                return E_FAIL;
            GUID identifier;
            HRESULT hr = CoCreateGuid(&identifier);
            if (FAILED(hr)) return hr;
            wchar_t identifierText[40] = {};
            if (!StringFromGUID2(identifier, identifierText, ARRAYSIZE(identifierText)))
                return E_FAIL;
            for (wchar_t character : identifierText)
                if ((character >= L'0' && character <= L'9') ||
                    (character >= L'A' && character <= L'F')) version->push_back(character);
            if (!ValidTableVersion(*version) || version->empty()) return E_FAIL;
            const wchar_t* name = method == InputMethod::Easy ? L"easy" :
                method == InputMethod::Cangjie ? L"cangjie" : L"generic";
            const std::wstring arguments = L"/choose " + std::wstring(name) + L" " + *version;
            SHELLEXECUTEINFOW execute = { sizeof(execute) };
            execute.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
            execute.hwnd = owner;
#if defined(OPENTPM_STANDARD_INSTALL)
            execute.lpVerb = L"open";
#else
            execute.lpVerb = L"runas";
#endif
            execute.lpFile = tool.c_str();
            execute.lpParameters = arguments.c_str();
            execute.nShow = SW_SHOWNORMAL;
            if (!ShellExecuteExW(&execute)) {
                const DWORD error = GetLastError();
                return error == ERROR_CANCELLED ? S_FALSE : HRESULT_FROM_WIN32(error);
            }
            if (!execute.hProcess) return E_FAIL;
            bool quit = false;
            while (MsgWaitForMultipleObjects(1, &execute.hProcess, FALSE, INFINITE,
                QS_ALLINPUT) == WAIT_OBJECT_0 + 1) {
                MSG message;
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                    if (message.message == WM_QUIT) {
                        PostQuitMessage(static_cast<int>(message.wParam));
                        quit = true;
                        break;
                    }
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
                if (quit) break;
            }
            DWORD exitCode = STILL_ACTIVE;
            const BOOL queried = GetExitCodeProcess(execute.hProcess, &exitCode);
            CloseHandle(execute.hProcess);
            if (quit || (queried && exitCode == 3)) return S_FALSE;
            return queried && exitCode == 0 ? S_OK : E_FAIL;
#endif
        }

#if defined(KEYKEY_TSF_FUNCTION_MENU_TEST)
        void SetTestSettingsKey(const std::wstring& key)
        {
            g_testSettingsKey = key;
        }
        void SetTestCinPicker(HRESULT (*picker)(InputMethod, std::wstring*))
        {
            g_testCinPicker = picker;
        }
#endif

        HMENU Load(Language language, bool simplifiedOutput)
        {
            HMENU root = LoadMenuW(g_moduleInstance, MAKEINTRESOURCEW(
                language == Language::TraditionalChinese ?
                IDR_FUNCTION_MENU_CH : IDR_FUNCTION_MENU_EN));
            if (!root)
                return nullptr;
            wchar_t label[128] = {};
            MENUITEMINFOW item = { sizeof(item) };
            item.fMask = MIIM_STRING;
            item.dwTypeData = label;
            item.cch = ARRAYSIZE(label);
            HMENU popup = GetSubMenu(root, 0);
            const auto errorPolicy = ErrorPolicy();
            const UINT markedIds[] = {
                static_cast<UINT>(simplifiedOutput ? IDM_SIMPLIFIED_OUTPUT : IDM_TRADITIONAL_OUTPUT),
                ErrorSound::Enabled() ? IDM_ERROR_SOUND_ENABLE : 0U,
                static_cast<UINT>(ErrorSound::IsDefault() ? IDM_DEFAULT_SOUND : IDM_CUSTOM_SOUND),
                static_cast<UINT>(errorPolicy == CompositionErrorPolicy::DeleteAll ? IDM_CLEAR_RADICALS :
                    errorPolicy == CompositionErrorPolicy::DeleteInvalid ? IDM_DELETE_INVALID_RADICALS :
                    IDM_LEAVE_RADICALS)
            };
            for (UINT id : markedIds) {
                if (!id) continue;
                item.dwTypeData = label;
                item.cch = ARRAYSIZE(label);
                if (!GetMenuItemInfoW(popup, id, FALSE, &item)) {
                    const DWORD error = GetLastError();
                    DestroyMenu(root);
                    SetLastError(error);
                    return nullptr;
                }
                std::wstring marked = std::wstring(label) + L"\xff0a";
                item.dwTypeData = &marked[0];
                if (!SetMenuItemInfoW(popup, id, FALSE, &item)) {
                    const DWORD error = GetLastError();
                    DestroyMenu(root);
                    SetLastError(error);
                    return nullptr;
                }
            }
            item.fMask = MIIM_STATE;
            item.fState = ErrorSound::HasCustomFiles() ? MFS_ENABLED : MFS_GRAYED;
            if (!SetMenuItemInfoW(popup, IDM_SELECT_SOUND, FALSE, &item)) {
                const DWORD error = GetLastError();
                DestroyMenu(root);
                SetLastError(error);
                return nullptr;
            }
            return root;
        }

        HRESULT CopyToTsf(HMENU popup, ITfMenu* menu)
        {
            if (!popup || !menu)
                return E_INVALIDARG;
            const int count = GetMenuItemCount(popup);
            if (count < 0)
                return E_FAIL;
            for (int index = 0; index < count; ++index) {
                wchar_t label[128] = {};
                MENUITEMINFOW item = { sizeof(item) };
                item.fMask = MIIM_FTYPE | MIIM_STRING | MIIM_ID | MIIM_STATE | MIIM_SUBMENU;
                item.dwTypeData = label;
                item.cch = ARRAYSIZE(label);
                if (!GetMenuItemInfoW(popup, index, TRUE, &item))
                    return HRESULT_FROM_WIN32(GetLastError());
                DWORD flags = (item.fType & MFT_SEPARATOR) ? TF_LBMENUF_SEPARATOR : 0;
                if (item.hSubMenu)
                    flags |= TF_LBMENUF_SUBMENU;
                if (item.fState & MFS_DISABLED)
                    flags |= TF_LBMENUF_GRAYED;
                ITfMenu* submenu = nullptr;
                HRESULT hr = menu->AddMenuItem(item.wID, flags, nullptr, nullptr,
                    label, item.cch, item.hSubMenu ? &submenu : nullptr);
                if (SUCCEEDED(hr) && item.hSubMenu)
                    hr = submenu ? CopyToTsf(item.hSubMenu, submenu) : E_UNEXPECTED;
                if (submenu)
                    submenu->Release();
                if (FAILED(hr))
                    return hr;
            }
            return S_OK;
        }

        HRESULT LoadAboutText(Language language, std::wstring& text)
        {
            text.clear();
            HRSRC resource = FindResourceW(g_moduleInstance, MAKEINTRESOURCEW(
                language == Language::TraditionalChinese ? IDR_ABOUT_CH : IDR_ABOUT_EN),
                RT_RCDATA);
            if (!resource)
                return HRESULT_FROM_WIN32(GetLastError());
            HGLOBAL loaded = LoadResource(g_moduleInstance, resource);
            const auto bytes = static_cast<const char*>(LockResource(loaded));
            const int length = static_cast<int>(SizeofResource(g_moduleInstance, resource));
            if (!bytes || !length)
                return E_FAIL;
            const int characters = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                bytes, length, nullptr, 0);
            if (!characters)
                return HRESULT_FROM_WIN32(GetLastError());
            text.resize(characters);
            if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                bytes, length, &text[0], characters)) {
                text.clear();
                return HRESULT_FROM_WIN32(GetLastError());
            }
            text.insert(0, language == Language::TraditionalChinese
                ? L"\x7248\x672c\xff1a" OPENTPM_VERSION_WTEXT L"\r\n\r\n"
                : L"Version: " OPENTPM_VERSION_WTEXT L"\r\n\r\n");
            return S_OK;
        }

        HRESULT ShowAbout(Language language)
        {
            std::wstring text;
            HRESULT hr = LoadAboutText(language, text);
            if (FAILED(hr))
                return hr;

            HWND owner = GetForegroundWindow();
            bool temporaryOwner = GetWindowThreadProcessId(owner, nullptr) != GetCurrentThreadId();
            if (temporaryOwner) {
                POINT cursor = {};
                GetCursorPos(&cursor);
                owner = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"OpenTPM",
                    WS_POPUP, cursor.x, cursor.y, 0, 0, nullptr, nullptr,
                    g_moduleInstance, nullptr);
                if (!owner)
                    return HRESULT_FROM_WIN32(GetLastError());
            }
            // The native dialog loop supports Tab/Escape even in host applications
            // that do not call IsDialogMessage for an IME's modeless windows.
            InterlockedIncrement(&g_moduleReferenceCount);
            const AboutParameters parameters = { language, text.c_str() };
            const INT_PTR result = DialogBoxParamW(g_moduleInstance,
                MAKEINTRESOURCEW(IDD_ABOUT), owner, AboutDialogProc,
                reinterpret_cast<LPARAM>(&parameters));
            hr = result == -1 ? HRESULT_FROM_WIN32(GetLastError()) : S_OK;
            if (temporaryOwner)
                DestroyWindow(owner);
            InterlockedDecrement(&g_moduleReferenceCount);
            return hr;
        }
    }
}
