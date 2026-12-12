#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <msctf.h>
#include <restartmanager.h>
#include <shlobj.h>
#include <sddl.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    const CLSID kTextServiceClsid =
    { 0x6fecf2a5, 0x8d2d, 0x41c1, { 0x9a, 0xb4, 0xf6, 0xa4, 0x6d, 0xee, 0x54, 0xd7 } };
    const GUID kProfileGuid =
    { 0xf0cb6b4b, 0xf0b7, 0x4b49, { 0xa4, 0x4c, 0x6d, 0xe1, 0xc4, 0x1f, 0xe2, 0x8e } };
    const GUID kTipCapImmersiveSupport =
    { 0x13a016df, 0x560b, 0x46cd, { 0x94, 0x7a, 0x4c, 0x3a, 0xf1, 0xe0, 0xe3, 0x5d } };
    const GUID kTipCapSystraySupport =
    { 0x25504fb4, 0x7bab, 0x4bc1, { 0x9c, 0x69, 0xcf, 0x81, 0x89, 0x0f, 0x0e, 0xf5 } };
    const wchar_t kClsidText[] = L"{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}";
    const LANGID kTraditionalChinese =
        MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL);

    constexpr int kExitFailure = 1603;
    constexpr int kExitRebootRequired = 3010;

    struct ScopedRoot
    {
        fs::path guardBase;
        fs::path path;
        std::wstring label;
    };

    struct Manifest
    {
        fs::path installRoot;
        std::wstring userSid;
        bool complete = true;
        std::vector<ScopedRoot> ownedRoots;
        std::vector<ScopedRoot> legacyTableDirectories;
        std::vector<ScopedRoot> legacyDiagnosticDirectories;
    };

    struct Result
    {
        bool failed = false;
        bool rebootRequired = false;
        std::vector<std::wstring> failures;
        std::vector<fs::path> scheduled;
    };

    std::wstring Lower(std::wstring value)
    {
        std::transform(value.begin(), value.end(), value.begin(), towlower);
        return value;
    }

    void ReplaceToken(std::wstring* value, const wchar_t* token,
        const std::wstring& replacement)
    {
        if (!value || !token)
            return;
        const std::wstring loweredToken = Lower(token);
        for (;;) {
            const std::wstring loweredValue = Lower(*value);
            const size_t position = loweredValue.find(loweredToken);
            if (position == std::wstring::npos)
                break;
            value->replace(position, loweredToken.size(), replacement);
        }
    }

    fs::path KnownFolder(REFKNOWNFOLDERID identifier)
    {
        PWSTR value = nullptr;
        if (FAILED(SHGetKnownFolderPath(identifier, KF_FLAG_DONT_VERIFY,
            nullptr, &value)) || !value) {
            return {};
        }
        const fs::path result(value);
        CoTaskMemFree(value);
        return result;
    }

    fs::path FullPath(const fs::path& input)
    {
        if (input.empty())
            return {};
        const DWORD required = GetFullPathNameW(input.c_str(), 0, nullptr, nullptr);
        if (!required)
            return {};
        std::wstring value(required, L'\0');
        const DWORD copied = GetFullPathNameW(input.c_str(), required, value.data(), nullptr);
        if (!copied || copied >= required)
            return {};
        value.resize(copied);
        fs::path normalized = fs::path(value).lexically_normal();
        std::wstring normalizedText = normalized.wstring();
        const size_t rootLength = normalized.root_path().wstring().size();
        while (normalizedText.size() > rootLength &&
            (normalizedText.back() == L'\\' || normalizedText.back() == L'/')) {
            normalizedText.pop_back();
        }
        return fs::path(normalizedText);
    }

    bool EqualPath(const fs::path& left, const fs::path& right)
    {
        return Lower(FullPath(left).wstring()) == Lower(FullPath(right).wstring());
    }

    bool IsWithin(const fs::path& base, const fs::path& candidate, bool allowEqual)
    {
        const std::wstring normalizedBase = Lower(FullPath(base).wstring());
        const std::wstring normalizedCandidate = Lower(FullPath(candidate).wstring());
        if (normalizedBase.empty() || normalizedCandidate.empty())
            return false;
        if (normalizedCandidate == normalizedBase)
            return allowEqual;
        if (normalizedCandidate.size() <= normalizedBase.size() ||
            normalizedCandidate.compare(0, normalizedBase.size(), normalizedBase) != 0) {
            return false;
        }
        const wchar_t separator = normalizedCandidate[normalizedBase.size()];
        return separator == L'\\' || separator == L'/';
    }

    fs::path ProgramFilesRoot()
    {
        fs::path value = KnownFolder(FOLDERID_ProgramFilesX64);
        if (value.empty())
            value = KnownFolder(FOLDERID_ProgramFiles);
        return FullPath(value);
    }

    fs::path WindowsRoot()
    {
        std::wstring value(32768, L'\0');
        const UINT copied = GetWindowsDirectoryW(value.data(),
            static_cast<UINT>(value.size()));
        if (!copied || copied >= value.size())
            return {};
        value.resize(copied);
        return FullPath(value);
    }

    fs::path DefaultInstallRoot()
    {
        return FullPath(ProgramFilesRoot() / L"OpenTPM" / L"StoreTest");
    }

    bool IsAllowedInstallRoot(const fs::path& path)
    {
        return !ProgramFilesRoot().empty() && EqualPath(path, DefaultInstallRoot());
    }

    bool PathChainIsSafe(const fs::path& base, const fs::path& target)
    {
        const fs::path normalizedBase = FullPath(base);
        const fs::path normalizedTarget = FullPath(target);
        if (!IsWithin(normalizedBase, normalizedTarget, true))
            return false;

        fs::path current = normalizedTarget.root_path();
        for (const fs::path& component : normalizedTarget.relative_path()) {
            current /= component;
            const DWORD attributes = GetFileAttributesW(current.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) {
                const DWORD status = GetLastError();
                if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND)
                    continue;
                return false;
            }
            if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
                return false;
        }
        return true;
    }

    std::wstring ReadRegistryString(HKEY root, const std::wstring& key,
        const wchar_t* valueName)
    {
        DWORD type = 0;
        DWORD size = 0;
        LSTATUS status = RegGetValueW(root, key.c_str(), valueName,
            RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, &type, nullptr, &size);
        if (status != ERROR_SUCCESS || size < sizeof(wchar_t))
            return {};
        std::wstring value(size / sizeof(wchar_t), L'\0');
        status = RegGetValueW(root, key.c_str(), valueName,
            RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, &type, value.data(), &size);
        if (status != ERROR_SUCCESS)
            return {};
        value.resize(wcsnlen_s(value.c_str(), value.size()));
        if (type == REG_EXPAND_SZ) {
            const fs::path windows = WindowsRoot();
            ReplaceToken(&value, L"%SystemDrive%", windows.root_name().wstring());
            ReplaceToken(&value, L"%SystemRoot%", windows.wstring());
            ReplaceToken(&value, L"%WinDir%", windows.wstring());
            if (value.find(L'%') != std::wstring::npos)
                return {};
        }
        return value;
    }

    std::wstring CurrentUserSid()
    {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            return {};
        DWORD size = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        std::vector<BYTE> bytes(size);
        std::wstring sid;
        if (size && GetTokenInformation(token, TokenUser, bytes.data(), size, &size)) {
            LPWSTR text = nullptr;
            if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(bytes.data())->User.Sid, &text)) {
                sid = text;
                LocalFree(text);
            }
        }
        CloseHandle(token);
        return sid;
    }

    std::vector<fs::path> ProfileRoots(bool* complete, const std::wstring& selectedSid)
    {
        std::vector<fs::path> profiles;
        *complete = false;
        HKEY list = nullptr;
        const wchar_t listPath[] =
            L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList";
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, listPath, 0, KEY_READ, &list) != ERROR_SUCCESS)
            return profiles;

        bool valid = true;
        DWORD index = 0;
        for (;;) {
            wchar_t name[256] = {};
            DWORD nameLength = ARRAYSIZE(name);
            const LSTATUS status = RegEnumKeyExW(list, index++, name, &nameLength,
                nullptr, nullptr, nullptr, nullptr);
            if (status == ERROR_NO_MORE_ITEMS)
                break;
            if (status != ERROR_SUCCESS) {
                valid = false;
                break;
            }
            // TSF user data belongs to interactive Windows profiles, not
            // LocalService, NetworkService, SYSTEM, or virtual service accounts.
            if (wcsncmp(name, L"S-1-5-21-", 9) != 0 &&
                wcsncmp(name, L"S-1-12-1-", 9) != 0) {
                continue;
            }
            if (selectedSid != name)
                continue;
            const std::wstring profilePath = ReadRegistryString(HKEY_LOCAL_MACHINE,
                std::wstring(listPath) + L"\\" + name, L"ProfileImagePath");
            const fs::path normalized = FullPath(profilePath);
            if (!normalized.empty())
                profiles.push_back(normalized);
            else
                valid = false;
        }
        RegCloseKey(list);
        *complete = valid && !profiles.empty();

        std::set<std::wstring> seen;
        std::vector<fs::path> unique;
        for (const fs::path& profile : profiles) {
            if (seen.insert(Lower(profile.wstring())).second)
                unique.push_back(profile);
        }
        return unique;
    }

    void AddRoot(std::vector<ScopedRoot>* roots, const fs::path& base,
        const fs::path& path, const wchar_t* label)
    {
        if (!roots || base.empty() || path.empty())
            return;
        for (const ScopedRoot& existing : *roots) {
            if (EqualPath(existing.path, path))
                return;
        }
        roots->push_back({ FullPath(base), FullPath(path), label });
    }

    Manifest BuildManifest(const fs::path& installRoot, const std::wstring& userSid)
    {
        Manifest manifest;
        manifest.installRoot = FullPath(installRoot);
        manifest.userSid = userSid;
        const fs::path programFiles = ProgramFilesRoot();
        if (programFiles.empty())
            manifest.complete = false;
        AddRoot(&manifest.ownedRoots, programFiles,
            installRoot.parent_path() / L"soundeffect", L"installed-sound-effects");
        for (const wchar_t* relative : {
            L"Tables", L"Settings", L"Cache", L"Logs", L"Backups", L"Temp",
            L"x64\\Tables", L"x86\\Tables",
            L"x64\\Diagnostics", L"x86\\Diagnostics"
        }) {
            AddRoot(&manifest.ownedRoots, programFiles,
                manifest.installRoot / relative, L"install-data");
        }

        const fs::path programData = FullPath(KnownFolder(FOLDERID_ProgramData));
        if (programData.empty())
            manifest.complete = false;
        if (!programData.empty()) {
            AddRoot(&manifest.ownedRoots, programData,
                programData / L"OpenTPM" / L"StoreTest", L"machine-data");
        }

        bool profilesComplete = false;
        const std::vector<fs::path> profiles = ProfileRoots(&profilesComplete, userSid);
        if (!profilesComplete)
            manifest.complete = false;
        for (const fs::path& profile : profiles) {
            const fs::path local = profile / L"AppData" / L"Local";
            const fs::path roaming = profile / L"AppData" / L"Roaming";
            AddRoot(&manifest.ownedRoots, local,
                local / L"OpenTPM" / L"StoreTest", L"user-local-data");
            AddRoot(&manifest.ownedRoots, roaming,
                roaming / L"OpenTPM" / L"StoreTest", L"user-roaming-data");
            AddRoot(&manifest.legacyTableDirectories, local,
                local / L"YahooKeyKey" / L"TSF" / L"Tables", L"legacy-exact-files-only");
            AddRoot(&manifest.legacyDiagnosticDirectories, local,
                local / L"YahooKeyKey" / L"TSF" / L"Diagnostics",
                L"legacy-diagnostic-files-only");
        }
        return manifest;
    }

    void Fail(Result* result, const std::wstring& message)
    {
        if (!result)
            return;
        result->failed = true;
        result->failures.push_back(message);
        std::wcerr << L"ERROR: " << message << L"\n";
    }

    void WriteUtf8Error(const char* message)
    {
        if (!message)
            return;
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), message,
            static_cast<DWORD>(strlen(message)), &written, nullptr);
    }

    bool MissingPathError(DWORD status)
    {
        return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
    }

    bool LockedPathError(DWORD status)
    {
        return status == ERROR_SHARING_VIOLATION || status == ERROR_LOCK_VIOLATION ||
            status == ERROR_ACCESS_DENIED;
    }

    bool ScheduleDelete(const fs::path& path, Result* result)
    {
#ifdef OPENTPM_UNINSTALL_TEST
        // File-system tests record reboot work without changing the machine queue.
        const bool scheduled = true;
#else
        const bool scheduled = MoveFileExW(path.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT) != FALSE;
#endif
        if (scheduled) {
            result->rebootRequired = true;
            result->scheduled.push_back(FullPath(path));
            std::wcout << L"Scheduled for reboot cleanup: " << path.wstring() << L"\n";
            return true;
        }
        Fail(result, L"Unable to schedule reboot cleanup: " + path.wstring());
        return false;
    }

    bool DeletePathOrSchedule(const fs::path& path, bool directory, Result* result)
    {
        DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const DWORD status = GetLastError();
            if (MissingPathError(status))
                return true;
            Fail(result, L"Unable to inspect managed path: " + path.wstring() +
                L" (Win32 " + std::to_wstring(status) + L")");
            return false;
        }
        if ((attributes & FILE_ATTRIBUTE_READONLY) != 0) {
            SetFileAttributesW(path.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
        }

        const BOOL removed = directory ? RemoveDirectoryW(path.c_str()) : DeleteFileW(path.c_str());
        if (removed)
            return true;
        const DWORD status = GetLastError();
        if (MissingPathError(status))
            return true;
        if (LockedPathError(status) ||
            (directory && status == ERROR_DIR_NOT_EMPTY && result->rebootRequired))
            return ScheduleDelete(path, result);
        Fail(result, L"Unable to delete managed path: " + path.wstring() +
            L" (Win32 " + std::to_wstring(status) + L")");
        return false;
    }

    void CollectProtectedKeys(const fs::path& directory, std::vector<fs::path>* keys,
        Result* result)
    {
        const DWORD attributes = GetFileAttributesW(directory.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const DWORD status = GetLastError();
            if (!MissingPathError(status)) {
                Fail(result, L"Unable to inspect managed directory: " + directory.wstring());
            }
            return;
        }
        if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) !=
            FILE_ATTRIBUTE_DIRECTORY) {
            return;
        }

        WIN32_FIND_DATAW data = {};
        HANDLE find = FindFirstFileW((directory / L"*").c_str(), &data);
        if (find == INVALID_HANDLE_VALUE) {
            if (!MissingPathError(GetLastError()))
                Fail(result, L"Unable to enumerate protected keys: " + directory.wstring());
            return;
        }
        do {
            if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0)
                continue;
            const fs::path child = directory / data.cFileName;
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
                continue;
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                CollectProtectedKeys(child, keys, result);
                continue;
            }
            const std::wstring name = Lower(data.cFileName);
            if (name == L"active.key.dpapi" || name == L"active.key.dpapi.tmp" ||
                name == L"active.key.dpapi.bak") {
                keys->push_back(child);
            }
        } while (FindNextFileW(find, &data));
        const DWORD status = GetLastError();
        FindClose(find);
        if (status != ERROR_NO_MORE_FILES)
            Fail(result, L"Unable to enumerate managed directory: " + directory.wstring());
    }

    bool DeleteTreeNoFollow(const fs::path& directory, Result* result)
    {
        const DWORD attributes = GetFileAttributesW(directory.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const DWORD status = GetLastError();
            if (MissingPathError(status))
                return true;
            Fail(result, L"Unable to inspect managed tree: " + directory.wstring());
            return false;
        }
        if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            return DeletePathOrSchedule(directory,
                (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0, result);
        if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
            return DeletePathOrSchedule(directory, false, result);

        bool succeeded = true;
        WIN32_FIND_DATAW data = {};
        HANDLE find = FindFirstFileW((directory / L"*").c_str(), &data);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0)
                    continue;
                if (!DeleteTreeNoFollow(directory / data.cFileName, result))
                    succeeded = false;
            } while (FindNextFileW(find, &data));
            const DWORD status = GetLastError();
            FindClose(find);
            if (status != ERROR_NO_MORE_FILES) {
                Fail(result, L"Unable to enumerate managed tree: " + directory.wstring());
                succeeded = false;
            }
        }
        else if (!MissingPathError(GetLastError())) {
            Fail(result, L"Unable to open managed tree: " + directory.wstring());
            succeeded = false;
        }

        if (!DeletePathOrSchedule(directory, true, result))
            succeeded = false;
        return succeeded;
    }

    bool DirectoryIsEmpty(const fs::path& directory)
    {
        WIN32_FIND_DATAW data = {};
        HANDLE find = FindFirstFileW((directory / L"*").c_str(), &data);
        if (find == INVALID_HANDLE_VALUE)
            return MissingPathError(GetLastError());
        bool empty = true;
        do {
            if (wcscmp(data.cFileName, L".") != 0 && wcscmp(data.cFileName, L"..") != 0) {
                empty = false;
                break;
            }
        } while (FindNextFileW(find, &data));
        FindClose(find);
        return empty;
    }

    void DeleteLegacyFiles(const ScopedRoot& legacy, Result* result)
    {
        if (!PathChainIsSafe(legacy.guardBase, legacy.path)) {
            Fail(result, L"Refusing unsafe legacy path: " + legacy.path.wstring());
            return;
        }
        const wchar_t* names[] = {
            L"active.key.dpapi", L"active.key.dpapi.tmp", L"active.key.dpapi.bak",
            L"active.cin.enc", L"active.cin.enc.tmp", L"active.cin.enc.bak",
            L"active.cin", L"active.cin.tmp", L"active.cin.bak", L"active.lock"
        };
        for (const wchar_t* name : names)
            DeletePathOrSchedule(legacy.path / name, false, result);

        fs::path current = legacy.path;
        for (int level = 0; level < 2; ++level) {
            if (!DirectoryIsEmpty(current))
                break;
            if (!DeletePathOrSchedule(current, true, result))
                break;
            current = current.parent_path();
        }
        // Deliberately never remove the YahooKeyKey parent directory.
    }

    bool IsLegacyDiagnosticName(const wchar_t* name)
    {
        if (!name)
            return false;
        const std::wstring value = Lower(name);
        const std::wstring prefix = L"shift-events-";
        const std::wstring suffix = L".csv";
        if (value.size() <= prefix.size() + suffix.size() ||
            value.compare(0, prefix.size(), prefix) != 0 ||
            value.compare(value.size() - suffix.size(), suffix.size(), suffix) != 0) {
            return false;
        }
        const std::wstring number = value.substr(prefix.size(),
            value.size() - prefix.size() - suffix.size());
        return std::all_of(number.begin(), number.end(), [](wchar_t character) {
            return character >= L'0' && character <= L'9';
        });
    }

    void DeleteLegacyDiagnostics(const ScopedRoot& legacy, Result* result)
    {
        if (!PathChainIsSafe(legacy.guardBase, legacy.path)) {
            Fail(result, L"Refusing unsafe legacy diagnostics path: " + legacy.path.wstring());
            return;
        }
        WIN32_FIND_DATAW data = {};
        HANDLE find = FindFirstFileW((legacy.path / L"shift-events-*.csv").c_str(), &data);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                if (!IsLegacyDiagnosticName(data.cFileName) ||
                    (data.dwFileAttributes &
                        (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
                    continue;
                }
                DeletePathOrSchedule(legacy.path / data.cFileName, false, result);
            } while (FindNextFileW(find, &data));
            FindClose(find);
        }
        else if (!MissingPathError(GetLastError())) {
            Fail(result, L"Unable to enumerate legacy diagnostics: " +
                legacy.path.wstring());
        }

        fs::path current = legacy.path;
        for (int level = 0; level < 2; ++level) {
            if (!DirectoryIsEmpty(current))
                break;
            if (!DeletePathOrSchedule(current, true, result))
                break;
            current = current.parent_path();
        }
        // Deliberately never remove the YahooKeyKey parent directory.
    }

    bool Is64BitWindows()
    {
#if defined(_WIN64)
        return true;
#else
        BOOL wow64 = FALSE;
        return IsWow64Process(GetCurrentProcess(), &wow64) && wow64;
#endif
    }

    bool IsAdministrator()
    {
        BOOL member = FALSE;
        SID_IDENTIFIER_AUTHORITY authority = SECURITY_NT_AUTHORITY;
        PSID administrators = nullptr;
        if (!AllocateAndInitializeSid(&authority, 2, SECURITY_BUILTIN_DOMAIN_RID,
            DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &administrators)) {
            return false;
        }
        CheckTokenMembership(nullptr, administrators, &member);
        FreeSid(administrators);
        return member != FALSE;
    }

    bool ProcessUnderInstallRoot(DWORD processId, const fs::path& installRoot,
        fs::path* executable, bool* inspected)
    {
        *inspected = false;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
        if (!process)
            return false;
        std::wstring path(32768, L'\0');
        DWORD length = static_cast<DWORD>(path.size());
        const BOOL queried = QueryFullProcessImageNameW(process, 0, path.data(), &length);
        CloseHandle(process);
        if (!queried)
            return false;
        *inspected = true;
        path.resize(length);
        *executable = FullPath(path);
        return IsWithin(installRoot, *executable, false);
    }

    void CheckOwnedProcessesClosed(const fs::path& installRoot, Result* result)
    {
        const std::set<std::wstring> ownedNames = {
            L"cininput.exe", L"keykeyserver.exe", L"opentpmengine.exe",
            L"opentpmsettings.exe", L"opentpmserviceui.exe"
        };
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) {
            Fail(result, L"Unable to enumerate OpenTPM processes");
            return;
        }
        PROCESSENTRY32W entry = {};
        entry.dwSize = sizeof(entry);
        if (Process32FirstW(snapshot, &entry)) {
            do {
                if (entry.th32ProcessID == GetCurrentProcessId() ||
                    ownedNames.count(Lower(entry.szExeFile)) == 0) {
                    continue;
                }
                fs::path executable;
                bool inspected = false;
                if (!ProcessUnderInstallRoot(entry.th32ProcessID, installRoot,
                    &executable, &inspected)) {
                    if (!inspected) {
                        Fail(result, L"Unable to inspect possible OpenTPM process ID " +
                            std::to_wstring(entry.th32ProcessID));
                    }
                    continue;
                }
                Fail(result, L"Close the OpenTPM utility before uninstalling: " + executable.wstring());
            } while (Process32NextW(snapshot, &entry));
            if (GetLastError() != ERROR_NO_MORE_FILES)
                Fail(result, L"Unable to complete OpenTPM process enumeration");
        }
        else
            Fail(result, L"Unable to begin OpenTPM process enumeration");
        CloseHandle(snapshot);
    }

    std::wstring QuoteArgument(const std::wstring& value)
    {
        std::wstring quoted = L"\"";
        size_t slashes = 0;
        for (wchar_t character : value) {
            if (character == L'\\') {
                ++slashes;
                continue;
            }
            if (character == L'\"') {
                quoted.append(slashes * 2 + 1, L'\\');
                quoted.push_back(L'\"');
                slashes = 0;
                continue;
            }
            quoted.append(slashes, L'\\');
            slashes = 0;
            quoted.push_back(character);
        }
        quoted.append(slashes * 2, L'\\');
        quoted.push_back(L'\"');
        return quoted;
    }

    bool RunProcess(const fs::path& executable, const std::vector<std::wstring>& arguments,
        DWORD* exitCode)
    {
        std::wstring command = QuoteArgument(executable.wstring());
        for (const std::wstring& argument : arguments)
            command += L" " + QuoteArgument(argument);
        STARTUPINFOW startup = {};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process = {};
        if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
            return false;
        }
        const DWORD wait = WaitForSingleObject(process.hProcess, 30000);
        bool succeeded = wait == WAIT_OBJECT_0 &&
            GetExitCodeProcess(process.hProcess, exitCode) != FALSE;
        if (wait == WAIT_TIMEOUT)
            TerminateProcess(process.hProcess, kExitFailure);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return succeeded;
    }

    void RunRegsvr32Unregister(const fs::path& regsvr32, const fs::path& dll)
    {
        if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES)
            return;
        DWORD exitCode = kExitFailure;
        if (!RunProcess(regsvr32, { L"/u", L"/s", dll.wstring() }, &exitCode) || exitCode) {
            std::wcerr << L"WARNING: regsvr32 fallback will be followed by direct, "
                L"verified cleanup: " << dll.wstring() << L"\n";
        }
    }

    bool IsFileLocked(const fs::path& path, bool* locked, Result* result)
    {
        if (!locked)
            return false;
        *locked = false;
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const DWORD status = GetLastError();
            if (MissingPathError(status))
                return true;
            Fail(result, L"Unable to inspect TSF binary: " + path.wstring());
            return false;
        }

        DWORD session = 0;
        wchar_t sessionKey[CCH_RM_SESSION_KEY + 1] = {};
        DWORD status = RmStartSession(&session, 0, sessionKey);
        if (status != ERROR_SUCCESS) {
            Fail(result, L"Unable to start Restart Manager lock check for: " +
                path.wstring());
            return false;
        }
        const wchar_t* resources[] = { path.c_str() };
        status = RmRegisterResources(session, ARRAYSIZE(resources), resources,
            0, nullptr, 0, nullptr);
        UINT needed = 0;
        UINT count = 0;
        DWORD rebootReasons = 0;
        if (status == ERROR_SUCCESS)
            status = RmGetList(session, &needed, &count, nullptr, &rebootReasons);
        RmEndSession(session);
        if (status == ERROR_SUCCESS) {
            *locked = count != 0;
            return true;
        }
        if (status == ERROR_MORE_DATA) {
            *locked = needed != 0;
            return true;
        }
        Fail(result, L"Unable to query Restart Manager locks for: " + path.wstring());
        return false;
    }

    void ScheduleLockedTsfBinaries(const Manifest& manifest, Result* result)
    {
        for (const fs::path& dll : {
            manifest.installRoot / L"x64" / L"KeyKeyTSF.dll",
            manifest.installRoot / L"x86" / L"KeyKeyTSF.dll"
        }) {
            bool locked = false;
            if (IsFileLocked(dll, &locked, result) && locked) {
                std::wcerr << L"TSF host still has the DLL loaded; the host was not "
                    L"terminated: " << dll.wstring() << L"\n";
                ScheduleDelete(dll, result);
            }
        }
    }

    void UnregisterTsfCurrentArchitecture()
    {
        const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const bool uninitialize = SUCCEEDED(initialized);
        if (SUCCEEDED(initialized) || initialized == RPC_E_CHANGED_MODE) {
            ITfCategoryMgr* categories = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr,
                CLSCTX_INPROC_SERVER, IID_ITfCategoryMgr,
                reinterpret_cast<void**>(&categories)))) {
                const GUID values[] = {
                    GUID_TFCAT_TIP_KEYBOARD,
                    GUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT,
                    GUID_TFCAT_TIPCAP_UIELEMENTENABLED,
                    kTipCapImmersiveSupport,
                    kTipCapSystraySupport,
                };
                for (const GUID& category : values)
                    categories->UnregisterCategory(kTextServiceClsid, category, kTextServiceClsid);
                categories->Release();
            }
            ITfInputProcessorProfiles* profiles = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr,
                CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfiles,
                reinterpret_cast<void**>(&profiles)))) {
                profiles->Unregister(kTextServiceClsid);
                profiles->Release();
            }
        }
        if (uninitialize)
            CoUninitialize();
    }

    bool DeleteRegistryTreeView(HKEY root, const wchar_t* base,
        const std::wstring& child, REGSAM view, Result* result)
    {
        HKEY key = nullptr;
        const LSTATUS opened = RegOpenKeyExW(root, base, 0,
            KEY_READ | KEY_WRITE | view, &key);
        if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND)
            return true;
        if (opened != ERROR_SUCCESS) {
            Fail(result, L"Unable to open registry cleanup root: " + std::wstring(base));
            return false;
        }
        const LSTATUS deleted = RegDeleteTreeW(key, child.c_str());
        RegCloseKey(key);
        if (deleted == ERROR_SUCCESS || deleted == ERROR_FILE_NOT_FOUND ||
            deleted == ERROR_PATH_NOT_FOUND)
            return true;
        Fail(result, L"Unable to delete registry key: " + std::wstring(base) +
            L"\\" + child + L" (Win32 " + std::to_wstring(deleted) + L")");
        return false;
    }

    bool RegistryTreeAbsentView(HKEY root, const wchar_t* base,
        const std::wstring& child, REGSAM view, Result* result)
    {
        HKEY key = nullptr;
        const std::wstring path = std::wstring(base) + L"\\" + child;
        const LSTATUS status = RegOpenKeyExW(root, path.c_str(), 0, KEY_READ | view, &key);
        if (status == ERROR_SUCCESS) {
            RegCloseKey(key);
            Fail(result, L"Registry key remains: " + path);
            return false;
        }
        if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND)
            return true;
        Fail(result, L"Unable to verify registry key: " + path + L" (Win32 " +
            std::to_wstring(status) + L")");
        return false;
    }

    std::vector<std::wstring> LoadedUserSids(Result* result)
    {
        std::vector<std::wstring> sids;
        std::set<std::wstring> seen;
        DWORD index = 0;
        for (;;) {
            wchar_t name[256] = {};
            DWORD size = ARRAYSIZE(name);
            const LSTATUS status = RegEnumKeyExW(HKEY_USERS, index++, name, &size,
                nullptr, nullptr, nullptr, nullptr);
            if (status == ERROR_NO_MORE_ITEMS)
                break;
            if (status != ERROR_SUCCESS) {
                Fail(result, L"Unable to enumerate loaded user registry hives (Win32 " +
                    std::to_wstring(status) + L")");
                break;
            }
            if (wcsncmp(name, L"S-1-", 4) == 0) {
                std::wstring sid(name);
                const std::wstring suffix = L"_Classes";
                if (sid.size() > suffix.size() &&
                    sid.compare(sid.size() - suffix.size(), suffix.size(), suffix) == 0) {
                    sid.resize(sid.size() - suffix.size());
                }
                if (seen.insert(sid).second)
                    sids.push_back(sid);
            }
        }
        return sids;
    }

    void RemoveRegistration(const Manifest& manifest, bool removeData, Result* result)
    {
        const std::vector<REGSAM> views = Is64BitWindows()
            ? std::vector<REGSAM>{ KEY_WOW64_64KEY, KEY_WOW64_32KEY }
            : std::vector<REGSAM>{ 0 };
        for (REGSAM view : views) {
            DeleteRegistryTreeView(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes",
                std::wstring(L"CLSID\\") + kClsidText, view, result);
            DeleteRegistryTreeView(HKEY_LOCAL_MACHINE,
                L"SOFTWARE\\Microsoft\\CTF\\TIP", kClsidText, view, result);
            if (removeData)
                DeleteRegistryTreeView(HKEY_LOCAL_MACHINE, L"SOFTWARE\\OpenTPM",
                    L"StoreTest", view, result);
        }

        for (const std::wstring& sid : LoadedUserSids(result)) {
            for (const wchar_t* path : { L"CLSID", L"Wow6432Node\\CLSID" }) {
                DeleteRegistryTreeView(HKEY_USERS,
                    (sid + L"_Classes\\" + path).c_str(), kClsidText, 0, result);
            }
            for (const wchar_t* path : {
                L"Software\\Classes\\CLSID", L"Software\\Classes\\Wow6432Node\\CLSID",
                L"Software\\Microsoft\\CTF\\TIP",
                L"Software\\Wow6432Node\\Microsoft\\CTF\\TIP"
            }) {
                DeleteRegistryTreeView(HKEY_USERS, (sid + L"\\" + path).c_str(),
                    kClsidText, 0, result);
            }
            if (removeData && sid == manifest.userSid) {
                DeleteRegistryTreeView(HKEY_USERS,
                    (sid + L"\\Software\\OpenTPM").c_str(), L"StoreTest", 0, result);
                DeleteRegistryTreeView(HKEY_USERS,
                    (sid + L"\\Software\\Wow6432Node\\OpenTPM").c_str(),
                    L"StoreTest", 0, result);
            }
        }
    }

    bool RegistrationAbsent(const Manifest& manifest, bool removeData, Result* result)
    {
        bool absent = true;
        const std::vector<REGSAM> views = Is64BitWindows()
            ? std::vector<REGSAM>{ KEY_WOW64_64KEY, KEY_WOW64_32KEY }
            : std::vector<REGSAM>{ 0 };
        for (REGSAM view : views) {
            absent = RegistryTreeAbsentView(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes",
                std::wstring(L"CLSID\\") + kClsidText, view, result) && absent;
            absent = RegistryTreeAbsentView(HKEY_LOCAL_MACHINE,
                L"SOFTWARE\\Microsoft\\CTF\\TIP", kClsidText, view, result) && absent;
            if (removeData)
                absent = RegistryTreeAbsentView(HKEY_LOCAL_MACHINE, L"SOFTWARE\\OpenTPM",
                    L"StoreTest", view, result) && absent;
        }
        for (const std::wstring& sid : LoadedUserSids(result)) {
            for (const wchar_t* path : { L"CLSID", L"Wow6432Node\\CLSID" }) {
                absent = RegistryTreeAbsentView(HKEY_USERS,
                    (sid + L"_Classes\\" + path).c_str(),
                    kClsidText, 0, result) && absent;
            }
            for (const wchar_t* path : {
                L"Software\\Classes\\CLSID", L"Software\\Classes\\Wow6432Node\\CLSID",
                L"Software\\Microsoft\\CTF\\TIP",
                L"Software\\Wow6432Node\\Microsoft\\CTF\\TIP"
            }) {
                absent = RegistryTreeAbsentView(HKEY_USERS,
                    (sid + L"\\" + path).c_str(), kClsidText, 0, result) && absent;
            }
            if (removeData && sid == manifest.userSid) {
                absent = RegistryTreeAbsentView(HKEY_USERS,
                    (sid + L"\\Software\\OpenTPM").c_str(), L"StoreTest", 0, result) && absent;
                absent = RegistryTreeAbsentView(HKEY_USERS,
                    (sid + L"\\Software\\Wow6432Node\\OpenTPM").c_str(),
                    L"StoreTest", 0, result) && absent;
            }
        }
        return absent;
    }

    bool TsfProfileAbsent(Result* result)
    {
        const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const bool uninitialize = SUCCEEDED(initialized);
        if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) {
            Fail(result, L"Unable to initialize COM for TSF profile verification");
            return false;
        }
        ITfInputProcessorProfiles* profiles = nullptr;
        HRESULT status = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr,
            CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfiles,
            reinterpret_cast<void**>(&profiles));
        if (FAILED(status)) {
            if (uninitialize)
                CoUninitialize();
            Fail(result, L"Unable to open TSF profiles for verification");
            return false;
        }
        IEnumTfLanguageProfiles* enumeration = nullptr;
        status = profiles->EnumLanguageProfiles(kTraditionalChinese, &enumeration);
        profiles->Release();
        bool absent = SUCCEEDED(status);
        bool found = false;
        if (FAILED(status))
            Fail(result, L"Unable to enumerate TSF language profiles");
        if (SUCCEEDED(status)) {
            TF_LANGUAGEPROFILE profile = {};
            ULONG fetched = 0;
            HRESULT next = S_OK;
            while ((next = enumeration->Next(1, &profile, &fetched)) == S_OK &&
                fetched == 1) {
                if (IsEqualGUID(profile.clsid, kTextServiceClsid) ||
                    IsEqualGUID(profile.guidProfile, kProfileGuid)) {
                    absent = false;
                    found = true;
                    break;
                }
            }
            if (FAILED(next)) {
                absent = false;
                Fail(result, L"Unable to complete TSF profile enumeration");
            }
            enumeration->Release();
        }
        if (uninitialize)
            CoUninitialize();
        if (found)
            Fail(result, L"TSF language profile is still registered");
        return absent;
    }

    void DeleteManagedData(const Manifest& manifest, Result* result)
    {
        std::vector<fs::path> protectedKeys;
        for (const ScopedRoot& root : manifest.ownedRoots) {
            if (!PathChainIsSafe(root.guardBase, root.path)) {
                Fail(result, L"Refusing unsafe managed root: " + root.path.wstring());
                continue;
            }
            CollectProtectedKeys(root.path, &protectedKeys, result);
        }
        for (const ScopedRoot& legacy : manifest.legacyTableDirectories) {
            if (PathChainIsSafe(legacy.guardBase, legacy.path)) {
                protectedKeys.push_back(legacy.path / L"active.key.dpapi");
                protectedKeys.push_back(legacy.path / L"active.key.dpapi.tmp");
                protectedKeys.push_back(legacy.path / L"active.key.dpapi.bak");
            }
        }
        std::sort(protectedKeys.begin(), protectedKeys.end(),
            [](const fs::path& left, const fs::path& right) {
                return Lower(left.wstring()) < Lower(right.wstring());
            });
        protectedKeys.erase(std::unique(protectedKeys.begin(), protectedKeys.end(),
            [](const fs::path& left, const fs::path& right) {
                return EqualPath(left, right);
            }), protectedKeys.end());
        for (const fs::path& key : protectedKeys)
            DeletePathOrSchedule(key, false, result);

        for (const ScopedRoot& root : manifest.ownedRoots) {
            if (PathChainIsSafe(root.guardBase, root.path))
                DeleteTreeNoFollow(root.path, result);
        }
        for (const ScopedRoot& legacy : manifest.legacyTableDirectories)
            DeleteLegacyFiles(legacy, result);
        for (const ScopedRoot& legacy : manifest.legacyDiagnosticDirectories)
            DeleteLegacyDiagnostics(legacy, result);

        for (const ScopedRoot& root : manifest.ownedRoots) {
            if (Lower(root.path.filename().wstring()) != L"storetest")
                continue;
            const fs::path parent = root.path.parent_path();
            if (Lower(parent.filename().wstring()) == L"opentpm" &&
                PathChainIsSafe(root.guardBase, parent) && DirectoryIsEmpty(parent)) {
                DeletePathOrSchedule(parent, true, result);
            }
        }
    }

    const std::vector<std::wstring>& InstalledFileNames()
    {
        static const std::vector<std::wstring> names = {
            L"x64\\KeyKeyTSF.dll", L"x86\\KeyKeyTSF.dll", L"Cininput.exe",
            L"Uninstall\\x64\\OpenTPMUninstallCoordinator.exe",
            L"Uninstall\\x86\\OpenTPMUninstallCoordinator.exe",
            L"OpenTPM-Uninstall.exe", L"Uninstall\\NOTICE.txt",
            L"Uninstall\\LICENSES\\YahooKeyKey-BSD-3-Clause.txt",
            L"Uninstall\\LICENSES\\YahooKeyKey-COPYING.txt"
        };
        return names;
    }

    bool WasScheduled(const fs::path& path, const Result& result)
    {
        return std::any_of(result.scheduled.begin(), result.scheduled.end(),
            [&](const fs::path& item) { return EqualPath(item, path); });
    }

    void RemoveEmptyInstallDirectories(const Manifest& manifest, Result* result)
    {
        for (const wchar_t* relative : {
            L"Uninstall\\LICENSES", L"Uninstall\\x64", L"Uninstall\\x86",
            L"Uninstall", L"x64", L"x86", L""
        }) {
            const fs::path directory = manifest.installRoot / relative;
            if (DirectoryIsEmpty(directory))
                DeletePathOrSchedule(directory, true, result);
        }
        const fs::path parent = manifest.installRoot.parent_path();
        if (DirectoryIsEmpty(parent))
            DeletePathOrSchedule(parent, true, result);
    }

    void DeleteInstalledBinaries(const Manifest& manifest, bool includeUninstaller, Result* result)
    {
        for (const std::wstring& relative : InstalledFileNames()) {
            const bool uninstaller = relative == L"OpenTPM-Uninstall.exe" || relative.find(L"Uninstall\\") == 0;
            if (uninstaller == includeUninstaller)
                DeletePathOrSchedule(manifest.installRoot / relative, false, result);
        }
        RemoveEmptyInstallDirectories(manifest, result);
    }

    void InstalledBinariesAbsent(const Manifest& manifest, bool includeUninstaller, Result* result)
    {
        for (const std::wstring& relative : InstalledFileNames()) {
            const bool uninstaller = relative == L"OpenTPM-Uninstall.exe" || relative.find(L"Uninstall\\") == 0;
            if (uninstaller && !includeUninstaller)
                continue;
            const fs::path file = manifest.installRoot / relative;
            const DWORD attributes = GetFileAttributesW(file.c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES && !WasScheduled(file, *result))
                Fail(result, L"Installed program file remains: " + file.wstring());
            else if (attributes == INVALID_FILE_ATTRIBUTES && !MissingPathError(GetLastError()))
                Fail(result, L"Unable to verify installed file: " + file.wstring());
        }
    }

    void ProcessShortcut(const fs::path& programs, const wchar_t* name,
        const fs::path& target, const wchar_t* arguments, bool remove, Result* result)
    {
        const fs::path group = programs / L"OpenTPM";
        const fs::path path = group / name;
        if (programs.empty() || !PathChainIsSafe(programs, path)) {
            Fail(result, L"Unsafe Start menu shortcut path");
            return;
        }
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES && MissingPathError(GetLastError()))
            return;
        const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        IShellLinkW* link = nullptr;
        HRESULT status = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&link));
        IPersistFile* persistence = nullptr;
        if (SUCCEEDED(status))
            status = link->QueryInterface(IID_PPV_ARGS(&persistence));
        if (SUCCEEDED(status))
            status = persistence->Load(path.c_str(), STGM_READ);
        wchar_t destination[32768] = {}, params[1024] = {};
        if (SUCCEEDED(status))
            status = link->GetPath(destination, ARRAYSIZE(destination), nullptr, SLGP_RAWPATH);
        if (SUCCEEDED(status))
            status = link->GetArguments(params, ARRAYSIZE(params));
        if (persistence) persistence->Release();
        if (link) link->Release();
        if (SUCCEEDED(initialized)) CoUninitialize();
        if (FAILED(status)) {
            Fail(result, L"Unable to inspect Start menu shortcut: " + path.wstring());
            return;
        }
        // A same-name shortcut pointing elsewhere belongs to the user.
        if (!EqualPath(destination, target) || wcscmp(params, arguments) != 0)
            return;
        if (remove) {
            DeletePathOrSchedule(path, false, result);
            if (DirectoryIsEmpty(group))
                DeletePathOrSchedule(group, true, result);
        }
    }

    void ProcessShortcuts(const Manifest& manifest, bool remove, Result* result)
    {
        const fs::path programs = KnownFolder(FOLDERID_CommonPrograms);
        ProcessShortcut(programs, L"由檔案更新.cin.lnk", manifest.installRoot / L"Cininput.exe",
            L"/update", remove, result);
        ProcessShortcut(programs, L"解除安裝 OpenTPM.lnk", manifest.installRoot / L"OpenTPM-Uninstall.exe",
            L"", remove, result);
    }

    bool ManagedDataAbsent(const Manifest& manifest, Result* result)
    {
        bool absent = true;
        for (const ScopedRoot& root : manifest.ownedRoots) {
            const DWORD attributes = GetFileAttributesW(root.path.c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES && !WasScheduled(root.path, *result)) {
                absent = false;
                Fail(result, L"Managed data root remains: " + root.path.wstring());
                std::vector<fs::path> keys;
                CollectProtectedKeys(root.path, &keys, result);
                for (const fs::path& key : keys)
                    Fail(result, L"Protected key remains: " + key.wstring());
            }
            else if (attributes == INVALID_FILE_ATTRIBUTES && !MissingPathError(GetLastError())) {
                absent = false;
                Fail(result, L"Unable to verify managed data root: " + root.path.wstring());
            }
        }
        const wchar_t* names[] = {
            L"active.key.dpapi", L"active.key.dpapi.tmp", L"active.key.dpapi.bak",
            L"active.cin.enc", L"active.cin.enc.tmp", L"active.cin.enc.bak",
            L"active.cin", L"active.cin.tmp", L"active.cin.bak", L"active.lock"
        };
        for (const ScopedRoot& legacy : manifest.legacyTableDirectories) {
            if (!PathChainIsSafe(legacy.guardBase, legacy.path))
                continue;
            for (const wchar_t* name : names) {
                const fs::path file = legacy.path / name;
                const DWORD attributes = GetFileAttributesW(file.c_str());
                if (attributes != INVALID_FILE_ATTRIBUTES && !WasScheduled(file, *result)) {
                    absent = false;
                    Fail(result, L"Legacy managed file remains: " +
                        file.wstring());
                }
                else if (attributes == INVALID_FILE_ATTRIBUTES && !MissingPathError(GetLastError())) {
                    absent = false;
                    Fail(result, L"Unable to verify legacy managed file: " + file.wstring());
                }
            }
        }
        for (const ScopedRoot& legacy : manifest.legacyDiagnosticDirectories) {
            if (!PathChainIsSafe(legacy.guardBase, legacy.path))
                continue;
            WIN32_FIND_DATAW data = {};
            HANDLE find = FindFirstFileW((legacy.path / L"shift-events-*.csv").c_str(),
                &data);
            size_t matchingFiles = 0;
            if (find != INVALID_HANDLE_VALUE) {
                do {
                    if (IsLegacyDiagnosticName(data.cFileName) &&
                        !WasScheduled(legacy.path / data.cFileName, *result))
                        ++matchingFiles;
                } while (FindNextFileW(find, &data));
                FindClose(find);
            }
            else if (!MissingPathError(GetLastError())) {
                absent = false;
                Fail(result, L"Unable to verify legacy diagnostics: " +
                    legacy.path.wstring());
            }
            if (matchingFiles != 0) {
                absent = false;
                Fail(result, L"Legacy diagnostics remain (" +
                    std::to_wstring(matchingFiles) + L" files): " + legacy.path.wstring());
            }
        }
        return absent;
    }

    bool ScopeIsSafe(const Manifest& manifest, Result* result)
    {
        bool safe = PathChainIsSafe(ProgramFilesRoot(), manifest.installRoot);
        if (!safe)
            Fail(result, L"Refusing unsafe install root: " + manifest.installRoot.wstring());
        for (const std::wstring& relative : InstalledFileNames()) {
            const fs::path binary = manifest.installRoot / relative;
            if (!PathChainIsSafe(ProgramFilesRoot(), binary)) {
                safe = false;
                Fail(result, L"Refusing unsafe binary path: " + binary.wstring());
            }
        }
        for (const ScopedRoot& root : manifest.ownedRoots) {
            if (!PathChainIsSafe(root.guardBase, root.path)) {
                safe = false;
                Fail(result, L"Refusing unsafe managed root: " + root.path.wstring());
            }
        }
        for (const ScopedRoot& root : manifest.legacyTableDirectories) {
            if (!PathChainIsSafe(root.guardBase, root.path)) {
                safe = false;
                Fail(result, L"Refusing unsafe legacy table path: " + root.path.wstring());
            }
        }
        for (const ScopedRoot& root : manifest.legacyDiagnosticDirectories) {
            if (!PathChainIsSafe(root.guardBase, root.path)) {
                safe = false;
                Fail(result, L"Refusing unsafe legacy diagnostics path: " + root.path.wstring());
            }
        }
        return safe;
    }

    void PrintPlan(const Manifest& manifest, bool removeData)
    {
        std::wcout << (removeData ? L"DATA: remove selected user's and shared managed data\n"
            : L"DATA: preserve dictionaries, DPAPI keys and settings\n");
        std::wcout << L"INSTALL_ROOT (standalone removes exact binaries; MSI owns binaries): "
            << manifest.installRoot.wstring() << L"\n";
        for (const ScopedRoot& root : manifest.ownedRoots)
            std::wcout << ((removeData || root.label == L"installed-sound-effects") ? L"REMOVE_TREE " : L"KEEP_TREE ")
                << root.label << L": " << root.path.wstring() << L"\n";
        for (const ScopedRoot& legacy : manifest.legacyTableDirectories) {
            std::wcout << L"LEGACY_EXACT_FILES_ONLY: " << legacy.path.wstring()
                << L"\\active.{cin,cin.enc,key.dpapi}[.tmp|.bak]\n";
        }
        for (const ScopedRoot& legacy : manifest.legacyDiagnosticDirectories) {
            std::wcout << L"LEGACY_DIAGNOSTIC_FILES_ONLY: " << legacy.path.wstring()
                << L"\\shift-events-*.csv\n";
        }
        std::wcout << L"EXTERNAL_CIN_PATHS: never enumerated, followed, or deleted\n";
        std::wcout << L"UNRECOGNIZED_FILES_AND_OTHER_USERS: preserved\n";
    }

    bool SelfTest(const Manifest& manifest)
    {
        if (!IsAllowedInstallRoot(manifest.installRoot) || manifest.ownedRoots.empty() ||
            !IsAllowedInstallRoot(fs::path(manifest.installRoot.wstring() + L"\\"))) {
            return false;
        }
        for (const ScopedRoot& root : manifest.ownedRoots) {
            if (!IsWithin(root.guardBase, root.path, false))
                return false;
            const std::wstring text = Lower(root.path.wstring());
            if (text.find(L"\\yahookeykey") != std::wstring::npos)
                return false;
        }
        for (const ScopedRoot& legacy : manifest.legacyTableDirectories) {
            const std::wstring text = Lower(legacy.path.wstring());
            if (text.find(L"\\yahookeykey\\tsf\\tables") == std::wstring::npos)
                return false;
        }
        for (const ScopedRoot& legacy : manifest.legacyDiagnosticDirectories) {
            const std::wstring text = Lower(legacy.path.wstring());
            if (text.find(L"\\yahookeykey\\tsf\\diagnostics") == std::wstring::npos)
                return false;
        }
        return true;
    }

    std::wstring NormalizeCommand(std::wstring value)
    {
        while (!value.empty() && (value.front() == L'/' || value.front() == L'-'))
            value.erase(value.begin());
        return Lower(value);
    }

    fs::path ParseInstallRoot(int count, wchar_t* arguments[])
    {
        for (int index = 2; index + 1 < count; ++index) {
            if (NormalizeCommand(arguments[index]) == L"install-root")
                return FullPath(arguments[index + 1]);
        }
        return DefaultInstallRoot();
    }

    struct Options
    {
        bool removeData = false;
        bool dataOptionSeen = false;
        bool confirmed = false;
        bool msi = false;
        std::wstring userSid = CurrentUserSid();
    };

    bool ParseOptions(int count, wchar_t* arguments[], Options* options)
    {
        bool rootSeen = false, sidSeen = false;
        for (int index = 2; index < count; ++index) {
            const std::wstring option = NormalizeCommand(arguments[index]);
            if (option == L"keep-data" || option == L"remove-data") {
                if (options->dataOptionSeen) return false;
                options->dataOptionSeen = true;
                options->removeData = option == L"remove-data";
            }
            else if (option == L"confirmed" && !options->confirmed)
                options->confirmed = true;
            else if (option == L"msi" && !options->msi)
                options->msi = true;
            else if (option == L"install-root" && !rootSeen && index + 1 < count) {
                rootSeen = true;
                ++index;
            }
            else if (option == L"user-sid" && !sidSeen && index + 1 < count) {
                sidSeen = true;
                options->userSid = arguments[++index];
                PSID sid = nullptr;
                if (!ConvertStringSidToSidW(options->userSid.c_str(), &sid)) return false;
                LocalFree(sid);
            }
            else
                return false;
        }
        return !options->userSid.empty();
    }

    void CheckRegistrationOwner(const Manifest& manifest, Result* result)
    {
        for (HKEY hive : { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER }) {
            for (REGSAM view : { KEY_WOW64_64KEY, KEY_WOW64_32KEY }) {
                HKEY key = nullptr;
                const std::wstring path = std::wstring(L"Software\\Classes\\CLSID\\") +
                    kClsidText + L"\\InprocServer32";
                LSTATUS status = RegOpenKeyExW(hive, path.c_str(), 0, KEY_READ | view, &key);
                if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) continue;
                if (status != ERROR_SUCCESS) {
                    Fail(result, L"Unable to inspect registered installation");
                    continue;
                }
                wchar_t registered[32768] = {};
                DWORD size = sizeof(registered);
                status = RegGetValueW(key, nullptr, nullptr, RRF_RT_REG_SZ, nullptr, registered, &size);
                RegCloseKey(key);
                const fs::path expected = manifest.installRoot /
                    (view == KEY_WOW64_64KEY ? L"x64" : L"x86") / L"KeyKeyTSF.dll";
                if (status != ERROR_SUCCESS || !EqualPath(registered, expected))
                    Fail(result, L"A different OpenTPM installation is registered; refusing removal");
            }
        }
    }

    void CheckPendingReplacement(const Manifest& manifest, Result* result)
    {
        const wchar_t* key = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager";
        DWORD size = 0;
        LSTATUS status = RegGetValueW(HKEY_LOCAL_MACHINE, key, L"PendingFileRenameOperations",
            RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size);
        if (status == ERROR_FILE_NOT_FOUND) return;
        if (status != ERROR_SUCCESS || size < 2 * sizeof(wchar_t)) {
            Fail(result, L"Unable to inspect pending file replacements");
            return;
        }
        std::vector<wchar_t> bytes(size / sizeof(wchar_t) + 2, L'\0');
        status = RegGetValueW(HKEY_LOCAL_MACHINE, key, L"PendingFileRenameOperations",
            RRF_RT_REG_MULTI_SZ, nullptr, bytes.data(), &size);
        if (status != ERROR_SUCCESS) {
            Fail(result, L"Pending file replacements changed during inspection");
            return;
        }
        size_t offset = 0;
        while (offset < bytes.size() && bytes[offset]) {
            const size_t sourceLength = wcsnlen_s(bytes.data() + offset, bytes.size() - offset);
            offset += sourceLength + 1;
            if (offset >= bytes.size()) { Fail(result, L"Malformed pending replacement list"); return; }
            const size_t length = wcsnlen_s(bytes.data() + offset, bytes.size() - offset);
            std::wstring destination(bytes.data() + offset, length);
            offset += length + 1;
            if (!destination.empty() && destination.front() == L'!') destination.erase(0, 1);
            if (destination.find(L"\\??\\") == 0) destination.erase(0, 4);
            if (!destination.empty() && IsWithin(manifest.installRoot, destination, true)) {
                Fail(result, L"An OpenTPM update is pending; restart Windows before uninstalling");
                return;
            }
        }
    }

    void ApplyDataChoice(const Manifest& manifest, bool removeData, Result* result)
    {
        if (removeData) {
            DeleteManagedData(manifest, result);
            ManagedDataAbsent(manifest, result);
        }
        else {
            // Sound effects are installed program assets, not personal tables/settings.
            for (const ScopedRoot& root : manifest.ownedRoots) {
                if (root.label == L"installed-sound-effects")
                    DeleteTreeNoFollow(root.path, result);
            }
        }
    }

    int ResultExitCode(const Result& result)
    {
        // An unrelated failure must not be hidden by a successful reboot schedule.
        if (result.failed) return kExitFailure;
        return result.rebootRequired ? kExitRebootRequired : 0;
    }
}

int wmain(int argumentCount, wchar_t* arguments[])
{
    SetConsoleOutputCP(CP_UTF8);
    if (argumentCount < 2) {
        std::wcerr << L"usage: OpenTPMUninstallCoordinator "
            L"/identity | /plan | /preflight | /self-test | /verify | /uninstall "
            L"[--keep-data | --remove-data] [--user-sid SID] [--install-root path] [--confirmed]\n";
        return 64;
    }

    const std::wstring command = NormalizeCommand(arguments[1]);
    if (command == L"identity" && argumentCount == 2) {
        const std::wstring sid = CurrentUserSid();
        if (sid.empty()) return kExitFailure;
        std::wcout << sid << L"\n";
        return 0;
    }
    Options options;
    if (!ParseOptions(argumentCount, arguments, &options)) {
        std::wcerr << L"ERROR: unknown, conflicting or incomplete argument\n";
        return 64;
    }
    const fs::path installRoot = ParseInstallRoot(argumentCount, arguments);
    if (!IsAllowedInstallRoot(installRoot)) {
        std::wcerr << L"ERROR: install root is outside the fixed OpenTPM scope: "
            << installRoot.wstring() << L"\n";
        return kExitFailure;
    }
    const Manifest manifest = BuildManifest(installRoot, options.userSid);
    if (!manifest.complete) {
        std::wcerr << L"ERROR: unable to build a complete uninstall scope\n";
        return kExitFailure;
    }

    if (command == L"plan") {
        PrintPlan(manifest, options.removeData);
        return 0;
    }
    if (command == L"self-test") {
        const bool passed = SelfTest(manifest);
        std::wcout << (passed ? L"Scope self-test passed\n" : L"Scope self-test failed\n");
        return passed ? 0 : 1;
    }

    Result result;
    if (!ScopeIsSafe(manifest, &result))
        return kExitFailure;
    if (command == L"preflight") {
        CheckRegistrationOwner(manifest, &result);
        CheckPendingReplacement(manifest, &result);
        CheckOwnedProcessesClosed(manifest.installRoot, &result);
        ProcessShortcuts(manifest, false, &result);
        return ResultExitCode(result);
    }
    if (command == L"verify") {
        if (options.removeData) ManagedDataAbsent(manifest, &result);
        RegistrationAbsent(manifest, options.removeData, &result);
        TsfProfileAbsent(&result);
        InstalledBinariesAbsent(manifest, true, &result);
    }
    else if (command == L"uninstall") {
        if (!options.confirmed) {
            std::wcerr << L"ERROR: explicit confirmation is required\n";
            return 64;
        }
        if (!IsAdministrator()) {
            std::wcerr << L"ERROR: administrator elevation is required\n";
            return kExitFailure;
        }
        if (!options.msi) {
            std::wstring executable(32768, L'\0');
            const DWORD length = GetModuleFileNameW(nullptr, executable.data(),
                static_cast<DWORD>(executable.size()));
            if (!length || length >= executable.size() ||
                (IsWithin(manifest.installRoot, fs::path(executable.substr(0, length)), false) &&
                 !EqualPath(fs::path(executable.substr(0, length)), manifest.installRoot /
                    L"Uninstall\\x64\\OpenTPMUninstallCoordinator.exe") &&
                 !EqualPath(fs::path(executable.substr(0, length)), manifest.installRoot /
                    L"Uninstall\\x86\\OpenTPMUninstallCoordinator.exe"))) {
                std::wcerr << L"ERROR: unexpected coordinator location inside install root\n";
                return kExitFailure;
            }
        }

        HANDLE lock = CreateMutexW(nullptr, TRUE, L"Global\\OpenTPM-Uninstall-StoreTest");
        if (!lock || GetLastError() == ERROR_ALREADY_EXISTS) {
            if (lock) CloseHandle(lock);
            return ERROR_INSTALL_ALREADY_RUNNING;
        }
        CheckRegistrationOwner(manifest, &result);
        CheckPendingReplacement(manifest, &result);
        CheckOwnedProcessesClosed(manifest.installRoot, &result);
        ProcessShortcuts(manifest, false, &result);
        if (result.failed) {
            CloseHandle(lock);
            return kExitFailure;
        }

        const fs::path windows = WindowsRoot();
        fs::path x64Regsvr32 = windows / L"System32" / L"regsvr32.exe";
#if !defined(_WIN64)
        if (Is64BitWindows())
            x64Regsvr32 = windows / L"Sysnative" / L"regsvr32.exe";
#endif
        RunRegsvr32Unregister(x64Regsvr32,
            manifest.installRoot / L"x64" / L"KeyKeyTSF.dll");
        if (Is64BitWindows()) {
            RunRegsvr32Unregister(windows / L"SysWOW64" / L"regsvr32.exe",
                manifest.installRoot / L"x86" / L"KeyKeyTSF.dll");
        }
        UnregisterTsfCurrentArchitecture();
        RemoveRegistration(manifest, options.removeData, &result);
        RegistrationAbsent(manifest, options.removeData, &result);
        TsfProfileAbsent(&result);
        if (result.failed) {
            CloseHandle(lock);
            return kExitFailure;
        }

        // Cryptographic material is enumerated and deleted before any container,
        // plaintext table, setting, cache, log, backup, or temporary file.
        ApplyDataChoice(manifest, options.removeData, &result);
        if (options.msi)
            ScheduleLockedTsfBinaries(manifest, &result);
        else {
            DeleteInstalledBinaries(manifest, false, &result);
            InstalledBinariesAbsent(manifest, false, &result);
            // Preserve the uninstall entry for a retry if any earlier operation failed.
            if (!result.failed) {
                ProcessShortcuts(manifest, true, &result);
                if (!result.failed) {
                    DeleteInstalledBinaries(manifest, true, &result);
                    InstalledBinariesAbsent(manifest, true, &result);
                }
            }
        }
        CloseHandle(lock);
    }
    else {
        std::wcerr << L"ERROR: unknown command\n";
        return 64;
    }

    if (result.failed) {
        WriteUtf8Error(u8"解除安裝未完成：請修正上述錯誤後重新執行。\r\n");
        return kExitFailure;
    }
    if (result.rebootRequired) {
        WriteUtf8Error(u8"解除安裝未完成：鎖定的 OpenTPM 管理檔案已安排於重新啟動後清理。\r\n");
        return kExitRebootRequired;
    }
    std::wcout << L"OpenTPM uninstall verification succeeded\n";
    return 0;
}
