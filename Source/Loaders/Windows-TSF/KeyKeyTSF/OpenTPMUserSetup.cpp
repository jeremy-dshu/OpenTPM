#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "CinTableStorage.h"
#include "CinTableCrypto.h"
#include "CinTableValidation.h"
#include "OpenTPMInstallLayout.h"
#include "OpenTPMVersion.h"
#include <msctf.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <vector>

HINSTANCE g_moduleInstance = nullptr;

namespace
{
    namespace fs = std::filesystem;
    using namespace KeyKeyTSF;
    const wchar_t* const kDirectories[] = { L"", L"user", L"effect", L"easy", L"cnscj", L"generic" };
    const wchar_t kUserTip[] = L"Software\\Microsoft\\CTF\\TIP\\{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}";
    const CLSID kService = { 0x6fecf2a5, 0x8d2d, 0x41c1, { 0x9a, 0xb4, 0xf6, 0xa4, 0x6d, 0xee, 0x54, 0xd7 } };
    bool g_adminBackup = false;
    void RequirePlainRegistryTree(HKEY hive, const std::wstring& path, unsigned depth = 0);
#if defined(OPENTPM_USER_SETUP_TEST)
    fs::path g_testRoot;
    HKEY g_testHive = nullptr;
    int g_testDirectoryFailureAt = -1;
    bool g_testJournalWriteFailure = false;
    int g_testProfileFailureAfter = -1;
    bool g_testProfilePartialFailure = false;
    unsigned g_testProfileWriteCount = 0;
#endif

    void Require(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    HKEY UserHive()
    {
#if defined(OPENTPM_USER_SETUP_TEST)
        Require(g_testHive != nullptr, "Test registry hive was not isolated");
        return g_testHive;
#else
        return HKEY_CURRENT_USER;
#endif
    }

    fs::path PersonalRoot()
    {
#if defined(OPENTPM_USER_SETUP_TEST)
        Require(!g_testRoot.empty(), "Test directory was not isolated");
        return g_testRoot;
#else
        return InstallLayout::PersonalRoot();
#endif
    }

    fs::path LegacyPersonalRoot()
    {
        const fs::path root = PersonalRoot();
        return root.empty() ? fs::path() : root.parent_path() / L"OpenTPM";
    }

    void RequireUnelevated()
    {
#if !defined(OPENTPM_USER_SETUP_TEST)
        HANDLE token = nullptr;
        Require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) != FALSE, "Cannot read user identity");
        TOKEN_ELEVATION elevation = {};
        DWORD size = 0;
        const BOOL read = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
        CloseHandle(token);
        Require(read && !elevation.TokenIsElevated,
            "Personal data setup must run as the original, non-elevated desktop user");
#endif
    }

    fs::path TransactionPath(const std::wstring& transaction)
    {
        Require(transaction.size() == 32 && ValidTableVersion(transaction), "Invalid setup transaction identifier");
        const fs::path root = PersonalRoot();
        Require(!root.empty() && InstallLayout::SafeDirectory(root, true), "Unsafe personal data directory");
        return root / L"user" / (L".setup-" + transaction + L".txn");
    }

    bool Missing(const fs::path& path)
    {
        const DWORD attributes = GetFileAttributesW(InstallLayout::NativePath(path).c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES) return false;
        const DWORD error = GetLastError();
        Require(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND, "Cannot inspect setup path");
        return true;
    }

    std::vector<BYTE> ReadBytes(const fs::path& path, DWORD maximum)
    {
        Require(InstallLayout::SafeDirectory(path.parent_path()), "Unsafe parent directory");
        HANDLE file = CreateFileW(InstallLayout::NativePath(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        Require(file != INVALID_HANDLE_VALUE, "Cannot read transaction data");
        BY_HANDLE_FILE_INFORMATION information = {};
        LARGE_INTEGER size = {};
        bool safe = GetFileInformationByHandle(file, &information) &&
            !(information.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
            GetFileSizeEx(file, &size) && size.QuadPart >= 0 && size.QuadPart <= maximum;
        std::vector<BYTE> bytes(safe ? static_cast<size_t>(size.QuadPart) : 0);
        DWORD read = 0;
        if (safe && !bytes.empty()) safe = ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) && read == bytes.size();
        CloseHandle(file);
        Require(safe, "Invalid or unsafe transaction data");
        return bytes;
    }

    void WriteNew(const fs::path& path, const std::vector<BYTE>& bytes)
    {
        Require(InstallLayout::SafeDirectory(path.parent_path()), "Unsafe destination directory");
        HANDLE file = CreateFileW(InstallLayout::NativePath(path).c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        Require(file != INVALID_HANDLE_VALUE, "Cannot create transaction file");
        DWORD written = 0;
        bool saved = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
            written == bytes.size() && FlushFileBuffers(file);
#if defined(OPENTPM_USER_SETUP_TEST)
        if (g_testJournalWriteFailure && path.extension() == L".txn") saved = false;
#endif
        if (!saved) {
            // Delete only this CREATE_NEW file, while its exclusive handle still
            // proves ownership. Never delete a colliding path after closing it.
            FILE_DISPOSITION_INFO discard = { TRUE };
            (void)SetFileInformationByHandle(file, FileDispositionInfo, &discard, sizeof(discard));
        }
        CloseHandle(file);
        Require(saved, "Cannot persist transaction file");
    }

    void RemoveFile(const fs::path& path)
    {
        if (Missing(path)) return;
        Require(InstallLayout::SafeDirectory(path.parent_path()), "Unsafe deletion parent");
        const DWORD attributes = GetFileAttributesW(InstallLayout::NativePath(path).c_str());
        Require(!(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)), "Unsafe deletion target");
        Require(DeleteFileW(InstallLayout::NativePath(path).c_str()) != FALSE, "Cannot remove setup-owned file");
    }

    std::wstring BackupKey(const std::wstring& transaction)
    {
        (void)TransactionPath(transaction);
        return std::wstring(g_adminBackup ? L"Software\\OpenTPM\\SetupMachineRollback\\" :
            L"Software\\OpenTPM\\SetupRollback\\") + transaction;
    }

    void SaveTip(const std::wstring& transaction)
    {
        RequirePlainRegistryTree(UserHive(), kUserTip);
        RequirePlainRegistryTree(UserHive(), g_adminBackup ? L"Software\\OpenTPM\\SetupMachineRollback" :
            L"Software\\OpenTPM\\SetupRollback");
        HKEY backup = nullptr;
        DWORD disposition = 0;
        Require(RegCreateKeyExW(UserHive(), BackupKey(transaction).c_str(), 0, nullptr, 0,
            KEY_ALL_ACCESS, nullptr, &backup, &disposition) == ERROR_SUCCESS, "Cannot create profile backup");
        if (disposition != REG_CREATED_NEW_KEY) { RegCloseKey(backup); throw std::runtime_error("Profile backup already exists"); }
        HKEY original = nullptr;
        const LSTATUS opened = RegOpenKeyExW(UserHive(), kUserTip, 0, KEY_READ, &original);
        DWORD existed = opened == ERROR_SUCCESS;
        LSTATUS result = opened;
        if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND) result = ERROR_SUCCESS;
        if (existed) {
            HKEY copy = nullptr;
            result = RegCreateKeyExW(backup, L"Tip", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &copy, nullptr);
            if (result == ERROR_SUCCESS) {
                result = RegCopyTreeW(original, nullptr, copy);
                RegCloseKey(copy);
            }
            RegCloseKey(original);
        }
        if (result == ERROR_SUCCESS) result = RegSetValueExW(backup, L"Existed", 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&existed), sizeof(existed));
        DWORD ready = 1;
        if (result == ERROR_SUCCESS) result = RegSetValueExW(backup, L"Ready", 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&ready), sizeof(ready));
        if (result == ERROR_SUCCESS) result = RegFlushKey(backup);
        RegCloseKey(backup);
        Require(result == ERROR_SUCCESS, "Cannot snapshot personal TSF preferences");
    }

    void RestoreTip(const std::wstring& transaction)
    {
        RequirePlainRegistryTree(UserHive(), BackupKey(transaction));
        RequirePlainRegistryTree(UserHive(), kUserTip);
        HKEY backup = nullptr;
        const LSTATUS opened = RegOpenKeyExW(UserHive(), BackupKey(transaction).c_str(), 0, KEY_READ, &backup);
        if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND) return;
        Require(opened == ERROR_SUCCESS, "Cannot open personal profile backup");
        DWORD ready = 0, existed = 0, size = sizeof(DWORD);
        const bool complete = RegGetValueW(backup, nullptr, L"Ready", RRF_RT_REG_DWORD,
            nullptr, &ready, &size) == ERROR_SUCCESS && ready == 1;
        if (!complete) { RegCloseKey(backup); return; } // No profile writes precede a complete backup.
        size = sizeof(DWORD);
        const LSTATUS read = RegGetValueW(backup, nullptr, L"Existed", RRF_RT_REG_DWORD,
            nullptr, &existed, &size);
        if (read != ERROR_SUCCESS || existed > 1) { RegCloseKey(backup); throw std::runtime_error("Invalid profile backup"); }
        LSTATUS result = RegDeleteTreeW(UserHive(), kUserTip);
        if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) result = ERROR_SUCCESS;
        if (result == ERROR_SUCCESS && existed) {
            HKEY restored = nullptr;
            result = RegCreateKeyExW(UserHive(), kUserTip, 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &restored, nullptr);
            if (result == ERROR_SUCCESS) {
                result = RegCopyTreeW(backup, L"Tip", restored);
                RegCloseKey(restored);
            }
        }
        RegCloseKey(backup);
        Require(result == ERROR_SUCCESS, "Cannot restore personal TSF preferences");
    }

    struct Journal
    {
        DWORD createdDirectories = 0;
        DWORD createdLock = 0;
        DWORD generic = 0;
        bool hadConfiguration = false;
        std::vector<BYTE> oldConfiguration;
        std::vector<BYTE> newConfiguration;
    };

    std::vector<BYTE> ConfigurationBytes(const InputMethodConfiguration& configuration)
    {
        std::wstring text;
        Require(FormatInputConfiguration(configuration, &text), "Invalid input method configuration");
        const auto begin = reinterpret_cast<const BYTE*>(text.c_str());
        return { begin, begin + (text.size() + 1) * sizeof(wchar_t) };
    }

    void SaveJournal(const fs::path& path, const Journal& journal)
    {
        const DWORD header[] = { 0x4F54504D, 1, journal.createdDirectories, journal.createdLock,
            journal.generic, journal.hadConfiguration ? 1u : 0u,
            static_cast<DWORD>(journal.oldConfiguration.size()), static_cast<DWORD>(journal.newConfiguration.size()) };
        std::vector<BYTE> bytes(reinterpret_cast<const BYTE*>(header),
            reinterpret_cast<const BYTE*>(header) + sizeof(header));
        bytes.insert(bytes.end(), journal.oldConfiguration.begin(), journal.oldConfiguration.end());
        bytes.insert(bytes.end(), journal.newConfiguration.begin(), journal.newConfiguration.end());
        WriteNew(path, bytes);
    }

    Journal LoadJournal(const fs::path& path)
    {
        const auto bytes = ReadBytes(path, 1024);
        DWORD header[8] = {};
        Require(bytes.size() >= sizeof(header), "Truncated setup journal");
        memcpy(header, bytes.data(), sizeof(header));
        Require(header[0] == 0x4F54504D && header[1] == 1 && header[2] < 64 &&
            header[3] <= 1 && header[4] <= 1 && header[5] <= 1 && header[6] <= 256 &&
            header[7] >= 2 && header[7] <= 256 && !(header[6] % 2) && !(header[7] % 2) &&
            bytes.size() == sizeof(header) + header[6] + header[7], "Invalid setup journal");
        Journal result;
        result.createdDirectories = header[2]; result.createdLock = header[3];
        result.generic = header[4]; result.hadConfiguration = header[5] != 0;
        result.oldConfiguration.assign(bytes.begin() + sizeof(header), bytes.begin() + sizeof(header) + header[6]);
        result.newConfiguration.assign(bytes.begin() + sizeof(header) + header[6], bytes.end());
        return result;
    }

    fs::path ConfigurationPath()
    {
        std::wstring result;
        Require(SUCCEEDED(CinTableStorage::GetManagedInputConfigurationPath(&result)), "Cannot resolve personal configuration");
        return result;
    }

    class ConfigurationLock final
    {
    public:
        explicit ConfigurationLock(const fs::path& configuration)
        {
            Require(InstallLayout::SafeDirectory(configuration.parent_path()), "Unsafe configuration lock directory");
            m_file = CreateFileW((configuration.wstring() + L".lock").c_str(), GENERIC_READ | GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            Require(m_file != INVALID_HANDLE_VALUE, "Cannot open shared configuration lock");
            BY_HANDLE_FILE_INFORMATION information = {};
            const bool safe = GetFileInformationByHandle(m_file, &information) &&
                !(information.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
            if (!safe || !LockFileEx(m_file, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
                0, 1, 0, &m_overlap)) {
                CloseHandle(m_file);
                m_file = INVALID_HANDLE_VALUE;
                throw std::runtime_error("Personal settings are in use; rollback was preserved for recovery");
            }
        }

        ~ConfigurationLock()
        {
            UnlockFileEx(m_file, 0, 1, 0, &m_overlap);
            CloseHandle(m_file);
        }
        ConfigurationLock(const ConfigurationLock&) = delete;
        ConfigurationLock& operator=(const ConfigurationLock&) = delete;
    private:
        HANDLE m_file = INVALID_HANDLE_VALUE;
        OVERLAPPED m_overlap = {};
    };

    bool RemoveUnusedConfigurationLock(const fs::path& configuration)
    {
        const fs::path path = configuration.wstring() + L".lock";
        Require(InstallLayout::SafeDirectory(path.parent_path()), "Unsafe configuration lock cleanup");
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | DELETE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        // A writer may already hold or be opening this lock. Retaining an unused
        // zero-byte lock is harmless; unlinking a live lock would split writers.
        if (file == INVALID_HANDLE_VALUE) return false;
        BY_HANDLE_FILE_INFORMATION information = {};
        FILE_DISPOSITION_INFO discard = { TRUE };
        const bool removed = GetFileInformationByHandle(file, &information) &&
            !(information.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
            SetFileInformationByHandle(file, FileDispositionInfo, &discard, sizeof(discard));
        CloseHandle(file);
        return removed;
    }

    void RemoveCreatedDirectories(DWORD createdDirectories)
    {
        for (int index = 5; index >= 0; --index) {
            if (!(createdDirectories & (1u << index))) continue;
            const fs::path directory = *kDirectories[index] ? PersonalRoot() / kDirectories[index] : PersonalRoot();
            Require(InstallLayout::SafeDirectory(directory, true), "Unsafe directory cleanup");
            if (!Missing(directory) && !RemoveDirectoryW(directory.c_str()))
                Require(GetLastError() == ERROR_DIR_NOT_EMPTY, "Cannot remove empty setup directory");
        }
    }

    void CreatePersonalDirectories(Journal* journal)
    {
        for (unsigned index = 0; index < ARRAYSIZE(kDirectories); ++index) {
            const fs::path directory = *kDirectories[index] ? PersonalRoot() / kDirectories[index] : PersonalRoot();
            Require(InstallLayout::SafeDirectory(directory, true), "Unsafe personal data directory");
#if defined(OPENTPM_USER_SETUP_TEST)
            if (g_testDirectoryFailureAt == static_cast<int>(index))
                throw std::runtime_error("Injected personal directory creation failure");
#endif
            if (CreateDirectoryW(directory.c_str(), nullptr)) journal->createdDirectories |= 1u << index;
            else Require(GetLastError() == ERROR_ALREADY_EXISTS, "Cannot create personal data directory");
            Require(InstallLayout::SafeDirectory(directory), "Unsafe personal data directory");
        }
    }

    void RemoveBackupKey(const std::wstring& transaction)
    {
        RequirePlainRegistryTree(UserHive(), BackupKey(transaction));
        const LSTATUS result = RegDeleteTreeW(UserHive(), BackupKey(transaction).c_str());
        Require(result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND,
            "Cannot remove profile backup");
    }

    void RecoverUnpublishedMigration();

    void Rollback(const std::wstring& transaction)
    {
        RequireUnelevated();
        const fs::path path = TransactionPath(transaction);
        if (Missing(path)) {
            // Migration precedes the ordinary setup journal. A killed helper
            // may still have a private copy even though no journal was written.
            RecoverUnpublishedMigration();
            return;
        }
        const Journal journal = LoadJournal(path);
        const fs::path configuration = ConfigurationPath();
        {
            // Same file identity and byte range as WriteManagedInputConfiguration.
            // Keep it held until the unreferenced new table and journal are removed.
            ConfigurationLock lock(configuration);
            const bool absent = Missing(configuration);
            const auto current = absent ? std::vector<BYTE>() : ReadBytes(configuration, 256);
            if (current == journal.newConfiguration) {
                if (journal.hadConfiguration) {
                    const fs::path temporary = configuration.wstring() + L".setup-rollback";
                    RemoveFile(temporary);
                    WriteNew(temporary, journal.oldConfiguration);
                    Require(MoveFileExW(temporary.c_str(), configuration.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE, "Cannot restore input method selection");
                }
                else RemoveFile(configuration);
            }
            else Require((journal.hadConfiguration && current == journal.oldConfiguration) ||
                (!journal.hadConfiguration && absent), "Personal settings changed during setup; rollback was preserved for recovery");
            RestoreTip(transaction);
            if (journal.generic) {
                const fs::path version = PersonalRoot() / L"generic" / transaction;
                Require(InstallLayout::SafeDirectory(version, true), "Unsafe imported-table rollback path");
                for (const wchar_t* name : { L"active.key.dpapi", L"active.key.dpapi.tmp", L"active.key.dpapi.bak",
                    L"active.cin.enc", L"active.cin.enc.tmp", L"active.cin.enc.bak", L"active.lock" }) RemoveFile(version / name);
                if (!Missing(version)) Require(RemoveDirectoryW(version.c_str()) != FALSE, "Cannot remove new table version");
            }
            RemoveBackupKey(transaction);
            RemoveFile(path);
        }
        if (journal.createdLock) (void)RemoveUnusedConfigurationLock(configuration);
        RemoveCreatedDirectories(journal.createdDirectories);
    }

    void MigratePersonalData(const std::wstring& transaction);

    void Prepare(const std::wstring& transaction, unsigned methods, const std::wstring& source,
        bool importGeneric = true, bool preserveSelection = false)
    {
        RequireUnelevated();
        const fs::path path = TransactionPath(transaction);
        Require(methods <= 7 && Missing(path), "Setup transaction already exists");
        MigratePersonalData(transaction);
        Journal journal;
        InputMethodConfiguration oldConfiguration;
        const HRESULT read = CinTableStorage::ReadManagedInputConfiguration(&oldConfiguration);
        Require(read == S_OK || read == S_FALSE, "Cannot read original input method selection");
        journal.hadConfiguration = read == S_OK;
        const fs::path configuration = ConfigurationPath();
        if (journal.hadConfiguration) journal.oldConfiguration = ReadBytes(configuration, 256);
        journal.createdLock = Missing(configuration.wstring() + L".lock");
        InputMethodConfiguration next = oldConfiguration;
        if (!preserveSelection && methods && !(methods & (1u << static_cast<unsigned>(next.selected)))) {
            for (unsigned index = 0; index != 3; ++index)
                if (methods & (1u << index)) { next.selected = static_cast<InputMethod>(index); break; }
        }
        journal.generic = importGeneric && (methods & 4) != 0;
        if (journal.generic) {
            Require(source != L"-" && !_wcsicmp(fs::path(source).extension().c_str(), L".cin"), "Select a CIN source");
            next.versions[2] = transaction;
        }
        journal.newConfiguration = ConfigurationBytes(next);
        bool journalReady = false;
        try {
            CreatePersonalDirectories(&journal);
            SaveJournal(path, journal);
            journalReady = true;
            SaveTip(transaction);
            if (journal.generic) Require(CinTableStorage::ImportTable(InputMethod::Generic, transaction, source.c_str()),
                "Cannot import the selected UTF-8 CIN source");
            Require(SUCCEEDED(CinTableStorage::WriteManagedInputConfiguration(next,
                journal.hadConfiguration ? &oldConfiguration : nullptr)), "Cannot publish input method selection");
        }
        catch (...) {
            if (journalReady) Rollback(transaction);
            else RemoveCreatedDirectories(journal.createdDirectories);
            throw;
        }
    }

    void Commit(const std::wstring& transaction)
    {
        RequireUnelevated();
        const fs::path path = TransactionPath(transaction);
        if (Missing(path)) return;
        (void)LoadJournal(path);
        RemoveBackupKey(transaction);
        RemoveFile(path);
    }

    class MethodProfiles final
    {
    public:
        MethodProfiles()
        {
#if !defined(OPENTPM_USER_SETUP_TEST)
            Require(SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                IID_ITfInputProcessorProfiles, reinterpret_cast<void**>(&m_profiles))), "Cannot access user input methods");
#endif
        }

        ~MethodProfiles()
        {
#if !defined(OPENTPM_USER_SETUP_TEST)
            if (m_profiles) m_profiles->Release();
#endif
        }
        MethodProfiles(const MethodProfiles&) = delete;
        MethodProfiles& operator=(const MethodProfiles&) = delete;

        unsigned Read()
        {
#if defined(OPENTPM_USER_SETUP_TEST)
            DWORD mask = 0, size = sizeof(mask);
            const LSTATUS result = RegGetValueW(UserHive(), kUserTip, L"ManagerEnabledMask", RRF_RT_REG_DWORD,
                nullptr, &mask, &size);
            Require(result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND,
                "Cannot read fake profile state");
            Require(mask <= 7, "Invalid fake profile state");
            return mask;
#else
            unsigned mask = 0;
            for (unsigned index = 0; index < 3; ++index) {
                BOOL enabled = FALSE;
                Require(SUCCEEDED(m_profiles->IsEnabledLanguageProfile(kService,
                    MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL), kInputMethodProfiles[index], &enabled)),
                    "Cannot read enabled input methods");
                if (enabled) mask |= 1u << index;
            }
            return mask;
#endif
        }

        void Set(unsigned index, bool enabled)
        {
            Require(index < 3, "Invalid input method index");
#if defined(OPENTPM_USER_SETUP_TEST)
            ++g_testProfileWriteCount;
            const bool fail = g_testProfileFailureAfter == 0;
            if (g_testProfileFailureAfter >= 0) --g_testProfileFailureAfter;
            if (fail && !g_testProfilePartialFailure) throw std::runtime_error("Injected profile API failure");
            DWORD mask = Read();
            mask = enabled ? mask | (1u << index) : mask & ~(1u << index);
            HKEY key = nullptr;
            Require(RegCreateKeyExW(UserHive(), kUserTip, 0, nullptr, 0, KEY_ALL_ACCESS,
                nullptr, &key, nullptr) == ERROR_SUCCESS, "Cannot create fake profile state");
            const LSTATUS result = RegSetValueExW(key, L"ManagerEnabledMask", 0, REG_DWORD,
                reinterpret_cast<const BYTE*>(&mask), sizeof(mask));
            RegCloseKey(key);
            Require(result == ERROR_SUCCESS, "Cannot set fake profile state");
            if (fail) throw std::runtime_error("Injected partially-written profile API failure");
#else
            Require(SUCCEEDED(m_profiles->EnableLanguageProfile(kService,
                MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL), kInputMethodProfiles[index], enabled ? TRUE : FALSE)),
                "Cannot change the user input method state");
#endif
        }
    private:
#if !defined(OPENTPM_USER_SETUP_TEST)
        ITfInputProcessorProfiles* m_profiles = nullptr;
#endif
    };

    unsigned EnabledMethods()
    {
        RequireUnelevated();
        MethodProfiles profiles;
        return profiles.Read();
    }

    void ActivateProfiles(const std::wstring& transaction, unsigned methods, const fs::path& installation = {})
    {
        RequireUnelevated();
        (void)LoadJournal(TransactionPath(transaction));
        Require(methods <= 7, "Invalid input method mask");
        const fs::path root = installation.empty() ? InstallLayout::ProgramRoot(g_moduleInstance) : installation;
        const bool managed = !root.empty() && GetPrivateProfileIntW(L"OpenTPM", L"MethodManager", 0,
            (root / L"installation.ini").c_str()) == 1 && GetPrivateProfileIntW(L"OpenTPM", L"AvailableMethods", 0,
                (root / L"installation.ini").c_str()) == 7;
        MethodProfiles profiles;
        for (unsigned index = 0; index < 3; ++index) {
            if (managed || (methods & (1u << index))) profiles.Set(index, (methods & (1u << index)) != 0);
        }
        if (managed) Require(profiles.Read() == methods, "User profile activation did not match the selected methods");
    }
}

#include "OpenTPMSetupChecks.h"
#include "OpenTPMUserInputRemoval.h"
#include "OpenTPMPersonalCleanup.h"
#include "OpenTPMMigration.h"
#include "OpenTPMMethodManager.h"
#include "OpenTPMRemovalLaunch.h"
#include "OpenTPMUpgrade.h"

#if !defined(OPENTPM_USER_SETUP_TEST)
int wmain(int count, wchar_t* arguments[])
{
    g_moduleInstance = GetModuleHandleW(nullptr);
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized)) return 1603;
    int result = 0;
    fs::path remainingItem;
    try {
        const std::wstring command = count > 1 ? arguments[1] : L"";
        g_adminBackup = command == L"/prepare-admin" || command == L"/rollback-admin" || command == L"/commit-admin";
        if (RunUpgradeCommand(count, arguments, result)) {}
        else if (command == L"/prepare-admin" && count == 3) SaveTip(arguments[2]);
        else if (command == L"/rollback-admin" && count == 3) {
            RestoreTip(arguments[2]); RemoveBackupKey(arguments[2]);
        }
        else if (command == L"/commit-admin" && count == 3) RemoveBackupKey(arguments[2]);
        else if (command == L"/preflight" && count == 3) {
            CheckFreshRegistration();
            result = FreshInstallStatus(ProgramPath(arguments[2], true), PendingFileOperations(), remainingItem);
        }
        else if (command == L"/preflight-user" && count == 2) {
            CheckOriginalUser();
            if (LegacyMigrationReviewNeeded()) result = kLegacyMigrationReview;
        }
        else if (command == L"/preflight-user-removal" && count == 2) PreflightUserRemoval();
        else if (command == L"/check-menu" && count == 3) CheckStartMenu(arguments[2]);
        else if (command == L"/validate-removal" && count == 3) ValidateRemovalRoot(arguments[2]);
        else if (command == L"/launch-user-removal" && count == 3) LaunchUserRemoval(arguments[2]);
        else if (command == L"/verify-registration" && count == 4) {
            Require(wcslen(arguments[3]) == 1 && arguments[3][0] >= L'0' && arguments[3][0] <= L'7', "Invalid selection");
            CheckRegistration(ProgramPath(arguments[2], false), arguments[3][0] - L'0');
        }
        else if (command == L"/verify-absent" && count == 2) CheckFreshRegistration();
        else if (command == L"/preflight-uninstall" && count == 3) CheckUninstall(ProgramPath(arguments[2], false));
        else if (command == L"/removal-status" && count == 4) result = RemovalStatus(arguments[2], arguments[3], remainingItem);
        else if (command == L"/prepare-personal" && count == 2) result = PreparePersonalCleanup();
        else if (command == L"/remove-personal" && count == 2) result = RunPersonalCleanup(L"Run");
        else if (command == L"/cancel-personal" && count == 2) result = RunPersonalCleanup(L"Cancel");
        else if (command == L"/purge-personal" && count == 2) {
            // A crash after preparation must not purge a still-registered IME.
            CheckFreshRegistration();
            RemoveUserInput();
            const auto cleanup = RemovePersonalData();
            result = cleanup.Code();
            std::printf("PERSONAL_CLEANUP keys=%u remaining=%u unsafe=%u\n",
                cleanup.remainingKeys, cleanup.remainingItems, cleanup.unsafe ? 1 : 0);
        }
        else if (command == L"/remove-user-input" && count == 2) RemoveUserInput();
        else if (command == L"/methods-status" && count == 3) {
            CheckMethodRoot(arguments[2]);
            std::printf("%u\n", EnabledMethods());
        }
        else if (command == L"/methods-prepare" && count == 7) {
            Require(wcslen(arguments[4]) == 1 && arguments[4][0] >= L'0' && arguments[4][0] <= L'7' &&
                wcslen(arguments[5]) == 1 && arguments[5][0] >= L'0' && arguments[5][0] <= L'7', "Invalid selection");
            PrepareMethods(arguments[2], arguments[3], arguments[4][0] - L'0', arguments[5][0] - L'0', arguments[6]);
        }
        else if (command == L"/methods-apply" && count == 4) ApplyMethods(arguments[2], arguments[3]);
        else if (command == L"/methods-rollback" && count == 4) RollbackMethods(arguments[2], arguments[3]);
        else if (command == L"/methods-commit" && count == 4) CommitMethods(arguments[2], arguments[3]);
        else if (command == L"/prepare" && count == 5) {
            Require(wcslen(arguments[3]) == 1 && arguments[3][0] >= L'0' && arguments[3][0] <= L'7', "Invalid selection");
            Prepare(arguments[2], arguments[3][0] - L'0', arguments[4]);
        }
        else if (command == L"/activate" && (count == 4 || count == 5)) {
            Require(wcslen(arguments[3]) == 1 && arguments[3][0] >= L'0' && arguments[3][0] <= L'7', "Invalid selection");
            if (count == 5) ValidateMethodManagerRoot(arguments[4]);
            ActivateProfiles(arguments[2], arguments[3][0] - L'0', count == 5 ? fs::path(arguments[4]) : fs::path());
        }
        else if (command == L"/rollback" && count == 3) Rollback(arguments[2]);
        else if (command == L"/commit" && count == 3) Commit(arguments[2]);
        else if (command == L"/validate-cin" && count == 3) {
            std::wstring table;
            Require(!_wcsicmp(fs::path(arguments[2]).extension().c_str(), L".cin"), "Select a .cin file");
            const bool readable = CinTableStorage::ReadStrictUtf8File(arguments[2], &table);
            const bool valid = readable && ValidateCinTable(table);
            if (!table.empty()) SecureZeroMemory(table.data(), table.size() * sizeof(wchar_t));
            Require(readable, "Cannot safely read a regular, bounded UTF-8 CIN source");
            Require(valid, "The CIN content did not pass table validation");
        }
        else result = 64;
    }
    catch (const UpgradeFailure& error) {
        std::fprintf(stderr, "OpenTPM upgrade: %s\n", error.what());
        result = static_cast<int>(error.code);
    }
    catch (const ExistingRegistration& error) {
        std::fprintf(stderr, "OpenTPM setup: %s\n", error.what());
        result = ERROR_PRODUCT_VERSION;
    }
    catch (const std::exception& error) { std::fprintf(stderr, "OpenTPM setup: %s\n", error.what()); result = 1603; }
    if (!remainingItem.empty()) std::printf("%s\n", remainingItem.u8string().c_str());
    CoUninitialize();
    return result;
}
#endif
