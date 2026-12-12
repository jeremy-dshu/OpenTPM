#pragma once

#include <windows.h>
#include <sddl.h>
#include <vector>
#include "CinInputMethod.h"
#include "CinTableStorage.h"

namespace KeyKeyTSF
{
    inline bool SameInputConfiguration(const InputMethodConfiguration& left,
        const InputMethodConfiguration& right)
    {
        return left.selected == right.selected && left.versions[0] == right.versions[0] &&
            left.versions[1] == right.versions[1] && left.versions[2] == right.versions[2];
    }

    inline HRESULT ReadInputConfigurationValue(HKEY key, InputMethodConfiguration* configuration)
    {
        if (!configuration) return E_INVALIDARG;
        *configuration = {};
        wchar_t text[128] = {};
        DWORD size = sizeof(text);
        const LSTATUS status = RegGetValueW(key, nullptr, L"InputMethods", RRF_RT_REG_SZ,
            nullptr, text, &size);
        if (status == ERROR_FILE_NOT_FOUND) return S_OK;
        if (status != ERROR_SUCCESS) return HRESULT_FROM_WIN32(status);
        if (size != (wcslen(text) + 1) * sizeof(wchar_t))
            return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
        return ParseInputConfiguration(text, configuration) ? S_OK :
            HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    }

    inline HRESULT ReadInputConfiguration(const wchar_t* settingsKey,
        InputMethodConfiguration* configuration)
    {
        if (!settingsKey || !*settingsKey || !configuration) return E_INVALIDARG;
        const HRESULT shared = CinTableStorage::ReadManagedInputConfiguration(configuration);
        if (shared != S_FALSE) return shared;
#if defined(OPENTPM_STANDARD_INSTALL)
        // The new per-user layout must not bind versions from the old StoreTest root.
        return S_OK;
#else

        // Migrate on the next successful update. An existing shared binding is
        // authoritative even when the host has an older private registry value.
        *configuration = {};
        HKEY key = nullptr;
        const LSTATUS opened = RegOpenKeyExW(HKEY_CURRENT_USER, settingsKey, 0,
            KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key);
        if (opened == ERROR_FILE_NOT_FOUND) return S_OK;
        if (opened != ERROR_SUCCESS) return HRESULT_FROM_WIN32(opened);
        const HRESULT result = ReadInputConfigurationValue(key, configuration);
        RegCloseKey(key);
        return result;
#endif
    }

    class InputConfigurationWriteGuard final
    {
    public:
        ~InputConfigurationWriteGuard()
        {
            if (m_owned) ReleaseMutex(m_mutex);
            if (m_mutex) CloseHandle(m_mutex);
        }

        HRESULT Acquire()
        {
            HANDLE token = nullptr;
            if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
                return HRESULT_FROM_WIN32(GetLastError());
            DWORD size = 0;
            GetTokenInformation(token, TokenUser, nullptr, 0, &size);
            if (!size || size > 4096) { CloseHandle(token); return E_FAIL; }
            std::vector<BYTE> data(size);
            const BOOL read = GetTokenInformation(token, TokenUser, data.data(), size, &size);
            const DWORD error = read ? ERROR_SUCCESS : GetLastError();
            CloseHandle(token);
            if (!read) return HRESULT_FROM_WIN32(error);
            wchar_t* sid = nullptr;
            if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid,
                &sid)) return HRESULT_FROM_WIN32(GetLastError());
            const std::wstring name = L"Local\\OpenTPM.InputMethods." + std::wstring(sid);
            // Medium integrity allows the same user's elevated importer and
            // ordinary desktop TSF hosts to cooperate; no global ACL is changed.
            const std::wstring sddl = L"D:P(A;;GA;;;" + std::wstring(sid) +
                L")(A;;GA;;;SY)S:(ML;;NW;;;ME)";
            LocalFree(sid);
            PSECURITY_DESCRIPTOR descriptor = nullptr;
            if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),
                SDDL_REVISION_1, &descriptor, nullptr)) return HRESULT_FROM_WIN32(GetLastError());
            SECURITY_ATTRIBUTES attributes = { sizeof(attributes), descriptor, FALSE };
            m_mutex = CreateMutexW(&attributes, FALSE, name.c_str());
            const DWORD created = m_mutex ? ERROR_SUCCESS : GetLastError();
            LocalFree(descriptor);
            if (!m_mutex) return HRESULT_FROM_WIN32(created);
            const DWORD waited = WaitForSingleObject(m_mutex, 5000);
            m_owned = waited == WAIT_OBJECT_0 || waited == WAIT_ABANDONED;
            return m_owned ? S_OK : HRESULT_FROM_WIN32(waited == WAIT_TIMEOUT ?
                ERROR_BUSY : GetLastError());
        }

    private:
        HANDLE m_mutex = nullptr;
        bool m_owned = false;
    };

    inline HRESULT WriteInputConfiguration(const wchar_t* settingsKey,
        const InputMethodConfiguration& configuration,
        const InputMethodConfiguration* expected = nullptr)
    {
        std::wstring text;
        if (!settingsKey || !*settingsKey || !FormatInputConfiguration(configuration, &text))
            return E_INVALIDARG;
        InputConfigurationWriteGuard guard;
        HRESULT result = guard.Acquire();
        if (FAILED(result)) return result;
        InputMethodConfiguration current;
        const HRESULT shared = CinTableStorage::ReadManagedInputConfiguration(&current);
        if (FAILED(shared)) return shared;
        if (shared == S_FALSE) {
            result = ReadInputConfiguration(settingsKey, &current);
            if (FAILED(result)) return result;
        }
        if (expected && !SameInputConfiguration(current, *expected))
            return HRESULT_FROM_WIN32(ERROR_RETRY);
        return CinTableStorage::WriteManagedInputConfiguration(configuration,
            shared == S_FALSE ? nullptr : &current);
    }
}
