#include "CinLocalUpdate.h"

#include "CinInputConfiguration.h"
#include <objbase.h>
#include <filesystem>

namespace
{
    const wchar_t kSettings[] = L"Software\\OpenTPM\\StoreTest";
#if defined(KEYKEY_CIN_LOCAL_UPDATE_TEST)
    std::wstring g_testSettings;
    void (*g_beforePublish)() = nullptr;
    void (*g_beforeCommit)() = nullptr;
#endif

    const wchar_t* SettingsKey()
    {
#if defined(KEYKEY_CIN_LOCAL_UPDATE_TEST)
        return g_testSettings.empty() ? nullptr : g_testSettings.c_str();
#else
        return kSettings;
#endif
    }

    HRESULT ReadCurrentConfiguration(KeyKeyTSF::InputMethodConfiguration* configuration)
    {
        if (!SettingsKey()) return E_ACCESSDENIED;
        return KeyKeyTSF::ReadInputConfiguration(SettingsKey(), configuration);
    }

    HRESULT Available(const KeyKeyTSF::InputMethodConfiguration& configuration,
        KeyKeyTSF::InputMethod method)
    {
        KeyKeyTSF::CinTableRevision revision;
        if (!KeyKeyTSF::CinTableStorage::GetManagedTableRevision(method,
            configuration.versions[static_cast<unsigned>(method)], &revision)) return E_FAIL;
        return revision.present ? S_OK : HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    }

    struct UnpublishedTable
    {
        KeyKeyTSF::InputMethod method;
        std::wstring version;
        bool published = false;

        ~UnpublishedTable()
        {
            if (published || version.empty()) return;
            std::wstring table, key;
            if (!KeyKeyTSF::CinTableStorage::GetManagedTablePath(method, version, &table) ||
                !KeyKeyTSF::CinTableStorage::GetManagedKeyPath(method, version, &key)) return;
            // Only the fresh, unpublished GUID directory belongs to this attempt.
            for (const auto& file : { table, key }) {
                DeleteFileW((file + L".tmp").c_str());
                DeleteFileW((file + L".bak").c_str());
                DeleteFileW(file.c_str());
            }
            const auto directory = std::filesystem::path(table).parent_path();
            DeleteFileW((directory / L"active.lock").c_str());
            RemoveDirectoryW(directory.c_str());
        }
    };

    HRESULT Publish(const KeyKeyTSF::InputMethodConfiguration& before,
        KeyKeyTSF::InputMethod method, const std::wstring& version)
    {
        KeyKeyTSF::InputMethodConfiguration latest;
        const HRESULT result = ReadCurrentConfiguration(&latest);
        if (FAILED(result)) return result;
        const auto index = static_cast<unsigned>(method);
        if (latest.versions[index] != before.versions[index])
            return HRESULT_FROM_WIN32(ERROR_RETRY);
        auto desired = latest;
        desired.versions[index] = version;
#if defined(KEYKEY_CIN_LOCAL_UPDATE_TEST)
        if (g_beforeCommit) g_beforeCommit();
#endif
        return KeyKeyTSF::WriteInputConfiguration(SettingsKey(), desired, &latest);
    }
}

namespace KeyKeyTSF
{
    bool SupportsLocalCinUpdate(InputMethod method)
    {
        return method == InputMethod::Easy || method == InputMethod::Cangjie;
    }

    HRESULT GetLocalCinUpdateAvailability(InputMethod method)
    {
        if (!SupportsLocalCinUpdate(method)) return E_INVALIDARG;
        InputMethodConfiguration configuration;
        const HRESULT result = ReadCurrentConfiguration(&configuration);
        return SUCCEEDED(result) ? Available(configuration, method) : result;
    }

    HRESULT UpdateLocalCin(InputMethod method, const wchar_t* sourcePath,
        CinTableImportError* importError)
    {
        if (importError) *importError = CinTableImportError::None;
        if (!SupportsLocalCinUpdate(method) || !sourcePath || !*sourcePath) return E_INVALIDARG;
        const auto extension = std::filesystem::path(sourcePath).extension().wstring();
        if (_wcsicmp(extension.c_str(), L".cin")) {
            if (importError) *importError = CinTableImportError::InvalidSource;
            return E_INVALIDARG;
        }
        InputMethodConfiguration before;
        HRESULT result = ReadCurrentConfiguration(&before);
        if (FAILED(result)) return result;
        result = Available(before, method);
        if (FAILED(result)) return result;
        GUID identifier;
        result = CoCreateGuid(&identifier);
        if (FAILED(result)) return result;
        wchar_t text[40] = {};
        if (!StringFromGUID2(identifier, text, ARRAYSIZE(text))) return E_FAIL;
        UnpublishedTable replacement{ method };
        for (wchar_t character : text)
            if ((character >= L'0' && character <= L'9') ||
                (character >= L'A' && character <= L'F')) replacement.version += character;
        if (!ValidTableVersion(replacement.version) || replacement.version.empty()) return E_FAIL;
        if (!CinTableStorage::ImportTable(method, replacement.version, sourcePath, importError))
            return E_FAIL;
#if defined(KEYKEY_CIN_LOCAL_UPDATE_TEST)
        if (g_beforePublish) g_beforePublish();
#endif
        result = Publish(before, method, replacement.version);
        replacement.published = SUCCEEDED(result);
        return result;
    }

#if defined(KEYKEY_CIN_LOCAL_UPDATE_TEST)
    void SetLocalCinUpdateTestSettings(const std::wstring& key) { g_testSettings = key; }
    void SetLocalCinUpdateTestBeforePublish(void (*callback)()) { g_beforePublish = callback; }
    void SetLocalCinUpdateTestBeforeCommit(void (*callback)()) { g_beforeCommit = callback; }
#endif
}
