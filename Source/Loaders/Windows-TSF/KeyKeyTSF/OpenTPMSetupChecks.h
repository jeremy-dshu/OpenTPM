#pragma once

#include <msctf.h>
#include <aclapi.h>
#include <vector>

// Used by the installer participant only; never loaded into a typing host.
namespace
{
    const wchar_t kClassKey[] = L"Software\\Classes\\CLSID\\{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}";
    const wchar_t* const kProgramDirectories[] = { L"x86", L"x64", L"cnscj", L"effect", L"licenses",
        L"easy", L"easy\\LICENSES", L"easy\\upstream" };

    inline bool KeyExists(HKEY hive, const wchar_t* path, REGSAM view = 0)
    {
        HKEY key = nullptr;
        const LSTATUS result = RegOpenKeyExW(hive, path, REG_OPTION_OPEN_LINK, KEY_READ | view, &key);
        if (key) RegCloseKey(key);
        Require(result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND,
            "Cannot inspect existing registration");
        return result == ERROR_SUCCESS;
    }

    void RequirePlainRegistryTree(HKEY hive, const std::wstring& path, unsigned depth)
    {
        Require(depth < 64, "Registry tree is too deep");
        HKEY key = nullptr;
        const LSTATUS opened = RegOpenKeyExW(hive, path.c_str(), REG_OPTION_OPEN_LINK, KEY_READ, &key);
        if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND) return;
        Require(opened == ERROR_SUCCESS, "Cannot inspect registry tree");
        try {
            DWORD type = 0;
            const LSTATUS link = RegQueryValueExW(key, L"SymbolicLinkValue", nullptr, &type, nullptr, nullptr);
            Require(link == ERROR_FILE_NOT_FOUND, "Registry links are not supported");
            DWORD count = 0;
            Require(RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &count, nullptr,
                nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS && count <= 4096,
                "Invalid registry tree");
            for (DWORD index = 0; index < count; ++index) {
                wchar_t name[256] = {};
                DWORD length = ARRAYSIZE(name);
                Require(RegEnumKeyExW(key, index, name, &length, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS,
                    "Cannot inspect registry child");
                RequirePlainRegistryTree(hive, path + L"\\" + name, depth + 1);
            }
        }
        catch (...) { RegCloseKey(key); throw; }
        RegCloseKey(key);
    }

    inline bool ProtectedAccess(PSECURITY_DESCRIPTOR descriptor, bool allowInheritedStartMenuDelete)
    {
        PSID owner = nullptr;
        PACL dacl = nullptr;
        BOOL defaulted = FALSE, present = FALSE;
        if (!descriptor || !IsValidSecurityDescriptor(descriptor) ||
            !GetSecurityDescriptorOwner(descriptor, &owner, &defaulted) || !owner || !IsValidSid(owner) ||
            !GetSecurityDescriptorDacl(descriptor, &present, &dacl, &defaulted) || !present || !dacl || !IsValidAcl(dacl))
            return false;
        BYTE admin[SECURITY_MAX_SID_SIZE] = {}, system[SECURITY_MAX_SID_SIZE] = {},
            installer[SECURITY_MAX_SID_SIZE] = {};
        DWORD size = sizeof(admin);
        if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, admin, &size)) return false;
        size = sizeof(system);
        if (!CreateWellKnownSid(WinLocalSystemSid, nullptr, system, &size)) return false;
        size = sizeof(installer);
        wchar_t domain[256] = {};
        DWORD domainLength = ARRAYSIZE(domain);
        SID_NAME_USE use = SidTypeUnknown;
        if (!LookupAccountNameW(nullptr, L"NT SERVICE\\TrustedInstaller", installer, &size,
            domain, &domainLength, &use)) return false;
        const auto trusted = [&](PSID sid) {
            return EqualSid(sid, admin) || EqualSid(sid, system) || EqualSid(sid, installer);
        };
        if (!trusted(owner)) return false;
        const DWORD modifying = FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES |
            FILE_DELETE_CHILD | DELETE | WRITE_DAC | WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL;
        for (DWORD index = 0; index < dacl->AceCount; ++index) {
            void* entry = nullptr;
            if (!GetAce(dacl, index, &entry)) return false;
            const auto ace = static_cast<const ACCESS_ALLOWED_ACE*>(entry);
            switch (ace->Header.AceType) {
            case ACCESS_DENIED_ACE_TYPE:
            case ACCESS_DENIED_OBJECT_ACE_TYPE:
            case ACCESS_DENIED_CALLBACK_ACE_TYPE:
            case ACCESS_DENIED_CALLBACK_OBJECT_ACE_TYPE:
                continue;
            case ACCESS_ALLOWED_ACE_TYPE:
                break;
            default:
                // Object, callback and compound allow ACEs are not interpreted here.
                return false;
            }
            if (ace->Header.AceSize < FIELD_OFFSET(ACCESS_ALLOWED_ACE, SidStart) + 8) return false;
            const PSID sid = const_cast<DWORD*>(&ace->SidStart);
            if (!IsValidSid(sid) || FIELD_OFFSET(ACCESS_ALLOWED_ACE, SidStart) + GetLengthSid(sid) > ace->Header.AceSize)
                return false;
            if (trusted(sid) || !(ace->Mask & modifying)) continue;
            // The normal inherit-only CREATOR OWNER grant becomes the trusted
            // elevated creator's SID on newly installed children.
            if ((ace->Header.AceFlags & INHERIT_ONLY_ACE) && IsWellKnownSid(sid, WinCreatorOwnerSid)) continue;
            if (allowInheritedStartMenuDelete && (ace->Header.AceFlags & INHERITED_ACE) &&
                !(ace->Mask & modifying & ~(DELETE | FILE_DELETE_CHILD))) continue;
            return false;
        }
        return true;
    }

    inline void RequireProtectedObject(const fs::path& path, bool directory, bool allowInheritedStartMenuDelete = false)
    {
        Require(directory ? InstallLayout::SafeDirectory(path) : InstallLayout::SafeDirectory(path.parent_path()),
            "Protected path contains a reparse point");
        HANDLE object = CreateFileW(InstallLayout::NativePath(path).c_str(), READ_CONTROL | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | (directory ? FILE_SHARE_WRITE | FILE_SHARE_DELETE : 0), nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | (directory ? FILE_FLAG_BACKUP_SEMANTICS : 0), nullptr);
        Require(object != INVALID_HANDLE_VALUE, "Cannot inspect protected path");
        BY_HANDLE_FILE_INFORMATION information = {};
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        const bool safe = GetFileInformationByHandle(object, &information) &&
            !(information.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
            (((information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) == directory) &&
            GetSecurityInfo(object, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                nullptr, nullptr, nullptr, nullptr, &descriptor) == ERROR_SUCCESS &&
            ProtectedAccess(descriptor, allowInheritedStartMenuDelete);
        if (descriptor) LocalFree(descriptor);
        CloseHandle(object);
        Require(safe, "Protected path has an untrusted owner, modifying grant, or unsupported ACL");
    }

    inline void RequireProtectedDirectory(const fs::path& path)
    {
        RequireProtectedObject(path, true);
    }

    inline void RequireProtectedFile(const fs::path& path)
    {
        RequireProtectedObject(path, false);
    }

    inline void CheckStartMenu(const wchar_t* requestedGroup)
    {
        PWSTR value = nullptr;
        Require(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_CommonPrograms, 0, nullptr, &value)) && value,
            "Cannot locate the common Start Menu");
        const fs::path parent(value);
        CoTaskMemFree(value);
        const fs::path path = fs::path(requestedGroup).lexically_normal();
        const std::wstring leaf = path.filename().wstring();
        Require(path.is_absolute() && !_wcsicmp(path.parent_path().c_str(), parent.c_str()) &&
            !leaf.empty() && leaf.back() != L'.' && leaf.back() != L' ' &&
            path.wstring().find(L':', 2) == std::wstring::npos && InstallLayout::SafeDirectory(path, true),
            "Select a single, non-reparse common Start Menu directory");
        // Checking the full ancestor chain above rejects junctions; the fixed
        // Programs boundary and existing group must not grant create/write rights.
        RequireProtectedObject(parent, true, true);
        if (!Missing(path)) {
            RequireProtectedObject(path, true, true);
            Require(fs::is_empty(path), "Start Menu group is not empty; RC1 does not overwrite existing shortcuts");
        }
    }

    inline fs::path ProgramPath(const wchar_t* requested, bool allowMissing)
    {
        PWSTR value = nullptr;
        Require(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFilesX64, 0, nullptr, &value)),
            "Cannot locate 64-bit Program Files");
        const fs::path parent(value);
        CoTaskMemFree(value);
        const fs::path path = fs::path(requested).lexically_normal();
        // Only a single leaf under the protected Program Files directory is valid.
        Require(path.is_absolute() && !_wcsicmp(path.parent_path().c_str(), parent.c_str()) &&
            !path.filename().empty() && path.wstring().find(L':', 2) == std::wstring::npos &&
            InstallLayout::SafeDirectory(path, allowMissing), "Select a direct subdirectory of 64-bit Program Files");
        RequireProtectedDirectory(parent);
        if (!Missing(path)) RequireProtectedDirectory(path);
        return path;
    }

    struct ExistingRegistration : std::runtime_error
    {
        ExistingRegistration() : std::runtime_error("An existing OpenTPM installation is registered") {}
    };

    inline void RequireNoServiceMembership()
    {
        ITfInputProcessorProfiles* profiles = nullptr;
        Require(SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
            IID_ITfInputProcessorProfiles, reinterpret_cast<void**>(&profiles))), "Cannot inspect TSF services");
        IEnumGUID* enumeration = nullptr;
        HRESULT result = profiles->EnumInputProcessorInfo(&enumeration);
        profiles->Release();
        bool found = false;
        if (SUCCEEDED(result)) {
            GUID service = {};
            ULONG fetched = 0;
            while ((result = enumeration->Next(1, &service, &fetched)) == S_OK && fetched == 1)
                if (IsEqualGUID(service, kService)) found = true;
            enumeration->Release();
        }
        Require(SUCCEEDED(result), "Cannot enumerate TSF services");
        if (found) throw ExistingRegistration();
        ITfCategoryMgr* categories = nullptr;
        Require(SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
            IID_ITfCategoryMgr, reinterpret_cast<void**>(&categories))), "Cannot inspect TSF categories");
        enumeration = nullptr;
        result = categories->EnumCategoriesInItem(kService, &enumeration);
        categories->Release();
        if (SUCCEEDED(result)) {
            GUID category = {};
            ULONG fetched = 0;
            result = enumeration->Next(1, &category, &fetched);
            found = result == S_OK && fetched;
            enumeration->Release();
        }
        Require(SUCCEEDED(result), "Cannot enumerate TSF categories");
        if (found) throw ExistingRegistration();
    }

    inline void CheckFreshRegistration()
    {
        for (REGSAM view : { KEY_WOW64_32KEY, KEY_WOW64_64KEY })
            if (KeyExists(HKEY_LOCAL_MACHINE, kClassKey, view) || KeyExists(HKEY_CURRENT_USER, kClassKey, view) ||
                KeyExists(HKEY_LOCAL_MACHINE, kUserTip, view)) throw ExistingRegistration();
        RequireNoServiceMembership();
    }

    constexpr int kLegacyMigrationReview = 4103;

    // Earlier installers staged a copy beside the personal root. Its name
    // identifies a possible remnant, never authority to open or remove it.
    bool LegacyMigrationReviewNeeded()
    {
        const fs::path parent = PersonalRoot().parent_path();
        Require(!parent.empty() && InstallLayout::SafeDirectory(parent, true), "Unsafe migration parent");
        if (Missing(parent)) return false;
        const std::wstring prefix = L".o_tpm-migration-";
        const fs::path pattern = parent / (prefix + L"*");
        WIN32_FIND_DATAW entry = {};
        HANDLE search = FindFirstFileW(pattern.c_str(), &entry);
        if (search == INVALID_HANDLE_VALUE) {
            Require(GetLastError() == ERROR_FILE_NOT_FOUND, "Cannot inspect old migration directories");
            return false;
        }
        bool found = false;
        do {
            const std::wstring name = entry.cFileName;
            if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                name.size() == prefix.size() + 32 && name.compare(0, prefix.size(), prefix) == 0 &&
                ValidTableVersion(name.substr(prefix.size()))) {
                found = true;
                break;
            }
        } while (FindNextFileW(search, &entry));
        const DWORD end = GetLastError();
        FindClose(search);
        Require(found || end == ERROR_NO_MORE_FILES, "Cannot finish inspecting old migration directories");
        return found;
    }

    inline void CheckOriginalUser()
    {
        RequireUnelevated();
        for (REGSAM view : { KEY_WOW64_32KEY, KEY_WOW64_64KEY })
            Require(!KeyExists(UserHive(), kClassKey, view), "An existing per-user COM override must be removed first");
        const fs::path root = PersonalRoot();
        Require(!root.empty() && InstallLayout::SafeDirectory(root, true), "Unsafe personal directory");
        Require(Missing(root.parent_path() / L"o_tpm-cleanup"),
            "Finish the pending personal-data cleanup before installing again");
        if (!Missing(root / L"user")) for (const auto& entry : fs::directory_iterator(root / L"user"))
            Require(entry.path().filename().wstring().rfind(L".setup-", 0) != 0,
                "A previous setup recovery journal must be resolved first");
    }

    inline void CheckRegistration(const fs::path& root, unsigned methods)
    {
        const fs::path manifest = root / L"installation.ini";
        if (GetPrivateProfileIntW(L"OpenTPM", L"MethodManager", 0, manifest.c_str()) == 1)
            methods = GetPrivateProfileIntW(L"OpenTPM", L"AvailableMethods", 8, manifest.c_str());
        Require(methods <= 7, "Invalid registered-method mask");
        for (REGSAM view : { KEY_WOW64_32KEY, KEY_WOW64_64KEY }) {
            HKEY key = nullptr;
            Require(RegOpenKeyExW(HKEY_LOCAL_MACHINE, kClassKey, 0, KEY_READ | view, &key) == ERROR_SUCCESS,
                "COM registration is missing");
            wchar_t value[32768] = {};
            DWORD size = sizeof(value);
            const LSTATUS read = RegGetValueW(key, L"InprocServer32", nullptr, RRF_RT_REG_SZ, nullptr, value, &size);
            RegCloseKey(key);
            const fs::path expected = root / (view == KEY_WOW64_32KEY ? L"x86" : L"x64") / L"KeyKeyTSF.dll";
            Require(read == ERROR_SUCCESS && !_wcsicmp(value, expected.c_str()), "COM registration points to another installation");
            Require(RegOpenKeyExW(HKEY_LOCAL_MACHINE, kUserTip, 0, KEY_READ | view, &key) == ERROR_SUCCESS,
                "TSF registration is missing");
            for (unsigned index = 0; index < 3; ++index) {
                wchar_t guid[40] = {};
                Require(StringFromGUID2(kInputMethodProfiles[index], guid, ARRAYSIZE(guid)) != 0, "Invalid profile GUID");
                const std::wstring profile = std::wstring(L"LanguageProfile\\0x00000404\\") + guid;
                const bool exists = KeyExists(key, profile.c_str());
                if (exists != ((methods & (1u << index)) != 0)) {
                    RegCloseKey(key); throw std::runtime_error("Installed TSF profiles do not match the selected methods");
                }
            }
            RegCloseKey(key);
        }
    }

    inline void ValidateMethodManagerRoot(const wchar_t* requestedRoot)
    {
        const fs::path root = ProgramPath(requestedRoot, false);
        const fs::path manifest = root / L"installation.ini";
        RequireProtectedFile(manifest);
        Require(GetPrivateProfileIntW(L"OpenTPM", L"Layout", 0, manifest.c_str()) == 1 &&
            GetPrivateProfileIntW(L"OpenTPM", L"MethodManager", 0, manifest.c_str()) == 1 &&
            GetPrivateProfileIntW(L"OpenTPM", L"AvailableMethods", 0, manifest.c_str()) == 7,
            "This installation does not support per-user input method management; use a compatible installer");
        const unsigned methods = GetPrivateProfileIntW(L"OpenTPM", L"Methods", 8, manifest.c_str());
        Require(methods <= 7, "Invalid installation manifest");
        CheckRegistration(root, methods);
        RequireProtectedFile(root / L"OpenTPMUserSetup.exe");
        for (const wchar_t* architecture : { L"x86", L"x64" }) {
            RequireProtectedDirectory(root / architecture);
            RequireProtectedFile(root / architecture / L"KeyKeyTSF.dll");
        }
        for (const wchar_t* method : { L"easy", L"cnscj" }) {
            RequireProtectedDirectory(root / method);
            RequireProtectedFile(root / method / L"default.cin");
        }
    }

    inline void ValidateRemovalRoot(const wchar_t* requestedRoot)
    {
        const fs::path root = ProgramPath(requestedRoot, false);
        RequireProtectedFile(root / L"installation.ini");
        const fs::path manifest = root / L"installation.ini";
        Require(GetPrivateProfileIntW(L"OpenTPM", L"Layout", 0, manifest.c_str()) == 1,
            "Unsupported installation layout");
        const unsigned methods = GetPrivateProfileIntW(L"OpenTPM", L"Methods", 8, manifest.c_str());
        Require(methods <= 7, "Invalid installation manifest");
        CheckRegistration(root, methods);
        // Every file used by the elevated native uninstaller must remain inside
        // the protected installation; validating the wrapper's own hash alone
        // would not authenticate a neighboring unins000.exe or its delete log.
        for (const wchar_t* name : { L"unins000.exe", L"unins000.dat", L"OpenTPMUserSetup.exe" })
            RequireProtectedFile(root / name);
        for (const wchar_t* architecture : { L"x86", L"x64" }) {
            RequireProtectedDirectory(root / architecture);
            RequireProtectedFile(root / architecture / L"KeyKeyTSF.dll");
        }
    }

    inline void CheckUninstallFile(const fs::path& path)
    {
        HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        Require(file != INVALID_HANDLE_VALUE, "Cannot inspect installed file");
        BY_HANDLE_FILE_INFORMATION information = {};
        const bool safe = GetFileInformationByHandle(file, &information) &&
            !(information.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY));
        CloseHandle(file);
        Require(safe, "Unsafe installed file");
    }

    inline void CheckUninstall(const fs::path& root)
    {
        ValidateRemovalRoot(root.c_str());
        for (const auto* name : kProgramDirectories) {
            const auto directory = root / name;
            if (!Missing(directory)) RequireProtectedDirectory(directory);
        }
        RequireProtectedFile(root / L"Cininput.exe");
        for (const fs::path path : { root / L"x86" / L"KeyKeyTSF.dll", root / L"x64" / L"KeyKeyTSF.dll", root / L"Cininput.exe" })
            CheckUninstallFile(path);
        // Loaded images are valid uninstall targets. Inno records their deletion
        // for the next restart after the service has been unregistered.
    }

    inline bool PendingPathMatches(const std::wstring& path, std::wstring candidate, bool exact)
    {
        if (candidate.compare(0, 6, L"*1\\??\\") == 0) candidate.erase(0, 2);
        if (candidate.compare(0, 4, L"\\??\\") == 0) candidate.erase(0, 4);
        return !_wcsicmp(candidate.c_str(), path.c_str()) ||
            (!exact && candidate.size() > path.size() && candidate[path.size()] == L'\\' &&
                !_wcsnicmp(candidate.c_str(), path.c_str(), path.size()));
    }

    inline bool HasPendingRemoval(const fs::path& root, const std::vector<std::wstring>& operations, bool exact = false)
    {
        Require(operations.size() % 2 == 0, "Invalid pending file operations");
        const std::wstring path = root.lexically_normal().wstring();
        for (size_t index = 0; index < operations.size(); index += 2) {
            if (operations[index + 1].empty() && PendingPathMatches(path, operations[index], exact)) return true;
        }
        return false;
    }

    inline bool HasPendingProgramOperation(const fs::path& root, const std::vector<std::wstring>& operations)
    {
        Require(operations.size() % 2 == 0, "Invalid pending file operations");
        const std::wstring path = root.lexically_normal().wstring();
        for (size_t i = 0; i < operations.size(); i += 2) {
            const auto& destination = operations[i + 1];
            if (PendingPathMatches(path, operations[i], false) ||
                PendingPathMatches(path, destination.substr(destination.compare(0, 1, L"!") == 0 ? 1 : 0), false))
                return true;
        }
        return false;
    }

    // A previous release can leave these package directories after a restart.
    // A file or an unrecognized subtree is reported without following or modifying it.
    inline fs::path RemainingProgramItem(const fs::path& root, const std::vector<std::wstring>* removals,
        void (*checkDirectory)(const fs::path&) = RequireProtectedDirectory)
    {
        if (Missing(root)) return {};
        checkDirectory(root);
        fs::path unscheduledDirectory;
        for (const auto& entry : fs::recursive_directory_iterator(root)) {
            const auto& path = entry.path();
            const fs::path relative = path.lexically_relative(root);
            const DWORD attributes = GetFileAttributesW(path.c_str());
            Require(attributes != INVALID_FILE_ATTRIBUTES, "Cannot inspect remaining program item");
            if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) return relative;
            if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
                const auto matches = [&](const wchar_t* name) { return !_wcsicmp(relative.c_str(), name); };
                if (std::none_of(std::begin(kProgramDirectories), std::end(kProgramDirectories), matches)) return relative;
                checkDirectory(path);
                if (removals && unscheduledDirectory.empty() && !HasPendingRemoval(path, *removals, true))
                    unscheduledDirectory = relative;
            }
            else if (!removals || !HasPendingRemoval(path, *removals, true)) return relative;
        }
        if (removals && unscheduledDirectory.empty() && !HasPendingRemoval(root, *removals, true))
            return L".";
        return unscheduledDirectory;
    }

    inline bool VerifyRemainingRemovalFiles(const fs::path& root,
        const std::vector<std::wstring>& files, const std::vector<std::wstring>& operations)
    {
        const bool restart = HasPendingProgramOperation(root, operations);
        Require(!files.empty(), "Missing managed removal file list");
        for (const auto& name : files) {
            const fs::path relative(name);
            Require(!relative.empty() && !relative.has_root_path() &&
                relative == relative.lexically_normal() && name.find(L':') == std::wstring::npos,
                "Invalid managed removal path");
            for (const auto& part : relative) Require(part != L"..", "Invalid managed removal path");
            const fs::path path = root / relative;
            if (!Missing(path)) {
                CheckUninstallFile(path);
                if (!HasPendingRemoval(path, operations, true))
                    throw std::runtime_error("Program file still present without a queued deletion: " + relative.u8string());
            }
        }
        return restart;
    }

    inline void ReadPendingFileOperations(const wchar_t* name, std::vector<std::wstring>& operations)
    {
        DWORD bytes = 0;
        const wchar_t* key = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager";
        LSTATUS read = RegGetValueW(HKEY_LOCAL_MACHINE, key, name,
            RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &bytes);
        if (read == ERROR_FILE_NOT_FOUND) return;
        Require(read == ERROR_SUCCESS && bytes <= 4 * 1024 * 1024 && bytes % sizeof(wchar_t) == 0,
            "Cannot inspect pending file operations");
        std::vector<wchar_t> data(bytes / sizeof(wchar_t) + 2, L'\0');
        read = RegGetValueW(HKEY_LOCAL_MACHINE, key, name,
            RRF_RT_REG_MULTI_SZ, nullptr, data.data(), &bytes);
        Require(read == ERROR_SUCCESS, "Cannot read pending file operations");
        for (size_t index = 0; index < bytes / sizeof(wchar_t) && data[index];) {
            const std::wstring source(data.data() + index);
            index += source.size() + 1;
            Require(index < bytes / sizeof(wchar_t), "Invalid pending file operations");
            const std::wstring destination(data.data() + index);
            index += destination.size() + 1;
            Require(index <= bytes / sizeof(wchar_t), "Invalid pending file operations");
            operations.push_back(source);
            operations.push_back(destination);
        }
    }

    inline std::vector<std::wstring> PendingFileOperations()
    {
        std::vector<std::wstring> operations;
        ReadPendingFileOperations(L"PendingFileRenameOperations", operations);
        ReadPendingFileOperations(L"PendingFileRenameOperations2", operations);
        return operations;
    }

    inline int FreshInstallStatus(const fs::path& root, const std::vector<std::wstring>& operations, fs::path& item,
        void (*checkDirectory)(const fs::path&) = RequireProtectedDirectory)
    {
        if (HasPendingProgramOperation(root, operations)) return ERROR_SUCCESS_REBOOT_REQUIRED;
        item = RemainingProgramItem(root, nullptr, checkDirectory);
        return item.empty() ? ERROR_SUCCESS : ERROR_DIR_NOT_EMPTY;
    }

    inline int RemovalStatus(const wchar_t* requestedRoot, const wchar_t* manifest, fs::path& item)
    {
        const fs::path root = ProgramPath(requestedRoot, true);
        CheckFreshRegistration();
        std::wstring text;
        Require(CinTableStorage::ReadStrictUtf8File(manifest, &text) && text.size() <= 1024 * 1024,
            "Cannot read managed removal file list");
        std::vector<std::wstring> files;
        std::wistringstream lines(text);
        std::wstring line;
        while (std::getline(lines, line)) {
            if (!line.empty() && line.back() == L'\r') line.pop_back();
            if (!line.empty()) files.push_back(line);
        }
        const auto operations = PendingFileOperations();
        const bool restart = VerifyRemainingRemovalFiles(root, files, operations);
        item = RemainingProgramItem(root, &operations);
        if (restart) return ERROR_SUCCESS_REBOOT_REQUIRED;
        return item.empty() ? ERROR_SUCCESS : ERROR_DIR_NOT_EMPTY;
    }

}
