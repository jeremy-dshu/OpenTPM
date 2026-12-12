#pragma once

#include <cstdint>
#include <string>
#include <windows.h>
#include "CinInputMethod.h"

namespace KeyKeyTSF
{
    struct CinTableFileRevision
    {
        bool present = false;
        uint32_t volumeSerial = 0;
        uint64_t fileIndex = 0;
        uint64_t lastWriteTime = 0;
        uint64_t size = 0;

        bool operator==(const CinTableFileRevision& other) const
        {
            return present == other.present && volumeSerial == other.volumeSerial &&
                fileIndex == other.fileIndex && lastWriteTime == other.lastWriteTime &&
                size == other.size;
        }
    };

    struct CinTableRevision
    {
        bool present = false;
        CinTableFileRevision key;
        CinTableFileRevision container;

        bool operator==(const CinTableRevision& other) const
        {
            return present == other.present && key == other.key &&
                container == other.container;
        }

        bool operator!=(const CinTableRevision& other) const
        {
            return !(*this == other);
        }
    };

    enum class CinTableImportError
    {
        None,
        InvalidSource,
        WrongAccount,
        StorageUnavailable,
        CleanupIncomplete
    };

    class CinTableStorage final
    {
    public:
        static bool ReadStrictUtf8File(const wchar_t* path, std::wstring* text);
        static bool GetManagedTablePath(std::wstring* tablePath);
        static bool GetManagedKeyPath(std::wstring* keyPath);
        static bool GetManagedTableRevision(CinTableRevision* revision);
        static bool ReadManagedTable(std::wstring* text,
            CinTableRevision* revision = nullptr);
        static bool ImportTable(const wchar_t* sourcePath);
        static bool ImportTable(const wchar_t* sourcePath,
            CinTableImportError* error);
        static bool HasManagedTable();
        static bool RemoveManagedTable();
        static HRESULT ReadManagedInputConfiguration(InputMethodConfiguration* configuration);
        static HRESULT GetManagedInputConfigurationPath(std::wstring* path);
        // A null expected value requires that no shared binding exists yet.
        static HRESULT WriteManagedInputConfiguration(const InputMethodConfiguration& configuration,
            const InputMethodConfiguration* expected);
        static bool GetManagedTablePath(InputMethod method, const std::wstring& version,
            std::wstring* tablePath);
        static bool GetManagedKeyPath(InputMethod method, const std::wstring& version,
            std::wstring* keyPath);
        static bool GetManagedTableRevision(InputMethod method, const std::wstring& version,
            CinTableRevision* revision);
        static bool ReadManagedTable(InputMethod method, const std::wstring& version,
            std::wstring* text, CinTableRevision* revision = nullptr);
        static bool ImportTable(InputMethod method, const std::wstring& version,
            const wchar_t* sourcePath, CinTableImportError* error = nullptr);
#if defined(KEYKEY_TSF_STORAGE_TEST)
        static void SetTestManagedDirectory(const std::wstring& directory);
#endif
    };
}
