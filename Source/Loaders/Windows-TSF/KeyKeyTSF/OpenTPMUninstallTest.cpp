// Exercises removal primitives only in a unique temporary directory and redirected registry.
#define OPENTPM_UNINSTALL_TEST
#define wmain CoordinatorMainForTest
#include "OpenTPMUninstallCoordinator.cpp"
#undef wmain
#include <fstream>
#include <winioctl.h>

namespace {
    int cases = 0, failures = 0, skipped = 0;
    void Check(bool condition, const char* name) {
        ++cases;
        if (!condition) { ++failures; std::cerr << "FAIL " << name << '\n'; }
    }
    void Write(const fs::path& file, const char* contents = "test sentinel") {
        fs::create_directories(file.parent_path());
        std::ofstream stream(file, std::ios::binary);
        stream << contents;
        if (!stream) throw std::runtime_error("fixture write failed");
    }
    std::string Read(const fs::path& file) {
        std::ifstream stream(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), {});
    }
    void MakeShortcut(const fs::path& linkPath, const fs::path& target, const wchar_t* args) {
        fs::create_directories(linkPath.parent_path());
        IShellLinkW* link = nullptr;
        IPersistFile* file = nullptr;
        HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link));
        if (SUCCEEDED(hr)) hr = link->SetPath(target.c_str());
        if (SUCCEEDED(hr)) hr = link->SetArguments(args);
        if (SUCCEEDED(hr)) hr = link->QueryInterface(IID_PPV_ARGS(&file));
        if (SUCCEEDED(hr)) hr = file->Save(linkPath.c_str(), TRUE);
        if (file) file->Release();
        if (link) link->Release();
        if (FAILED(hr)) throw std::runtime_error("shortcut fixture failed");
    }
    void RegistryFixture(HKEY root, const std::wstring& path) {
        HKEY key = nullptr;
        if (RegCreateKeyExW(root, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, nullptr))
            throw std::runtime_error("registry fixture failed");
        const wchar_t data[] = L"preserved setting";
        RegSetValueExW(key, L"Sentinel", 0, REG_SZ, reinterpret_cast<const BYTE*>(data), sizeof(data));
        RegCloseKey(key);
    }
    bool ExistsKey(HKEY root, const std::wstring& path) {
        HKEY key = nullptr;
        const bool exists = RegOpenKeyExW(root, path.c_str(), 0, KEY_READ, &key) == ERROR_SUCCESS;
        if (key) RegCloseKey(key);
        return exists;
    }
    bool MakeJunction(const fs::path& path, const fs::path& target) {
        struct MountPoint {
            DWORD tag; WORD length, reserved, substituteOffset, substituteLength, printOffset, printLength;
            wchar_t names[2048];
        } buffer{};
        const std::wstring substitute = L"\\??\\" + target.wstring();
        const std::wstring print = target.wstring();
        if (substitute.size() + print.size() + 2 > ARRAYSIZE(buffer.names)) return false;
        buffer.tag = IO_REPARSE_TAG_MOUNT_POINT;
        buffer.substituteLength = static_cast<WORD>(substitute.size() * sizeof(wchar_t));
        buffer.printOffset = static_cast<WORD>(buffer.substituteLength + sizeof(wchar_t));
        buffer.printLength = static_cast<WORD>(print.size() * sizeof(wchar_t));
        buffer.length = static_cast<WORD>(8 + buffer.printOffset + buffer.printLength + sizeof(wchar_t));
        memcpy(buffer.names, substitute.c_str(), buffer.substituteLength);
        memcpy(reinterpret_cast<BYTE*>(buffer.names) + buffer.printOffset, print.c_str(), buffer.printLength);
        if (!CreateDirectoryW(path.c_str(), nullptr)) return false;
        HANDLE directory = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        DWORD returned = 0;
        const bool ok = directory != INVALID_HANDLE_VALUE && DeviceIoControl(directory, FSCTL_SET_REPARSE_POINT,
            &buffer, 8 + buffer.length, nullptr, 0, &returned, nullptr);
        if (directory != INVALID_HANDLE_VALUE) CloseHandle(directory);
        if (!ok) RemoveDirectoryW(path.c_str());
        return ok;
    }
}

int wmain() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t temp[32768] = {}, guidText[64] = {};
    GUID guid{};
    if (!GetTempPathW(ARRAYSIZE(temp), temp) || FAILED(CoCreateGuid(&guid))) return 2;
    StringFromGUID2(guid, guidText, ARRAYSIZE(guidText));
    const fs::path testRoot = fs::path(temp) / (std::wstring(L"OpenTPM-UninstallTest-") + guidText);
    fs::create_directory(testRoot);
    if (!PathChainIsSafe(fs::path(temp), testRoot) || !IsWithin(fs::path(temp), testRoot, false)) return 2;
    try {
        Check(!IsAllowedInstallRoot(fs::path(temp)), "reject arbitrary install root");
        Check(!IsWithin(testRoot, fs::path(testRoot.wstring() + L"-other"), true), "reject prefix sibling");
        Check(!IsWithin(testRoot, testRoot / L"..\\escape", true), "reject traversal");
        Options options;
        wchar_t exe[] = L"test", cmd[] = L"/uninstall", keep[] = L"--keep-data", remove[] = L"--remove-data";
        wchar_t sidArg[] = L"--user-sid", invalidSid[] = L"not-a-sid", confirm[] = L"--confirmed";
        wchar_t* emptyArgs[] = {exe, cmd};
        Check(ParseOptions(2, emptyArgs, &options) && !options.removeData && !options.confirmed,
            "default keeps data and requires confirmation");
        wchar_t* conflict[] = {exe, cmd, keep, remove}; options = {};
        Check(!ParseOptions(4, conflict, &options), "reject conflicting choices");
        wchar_t* missing[] = {exe, cmd, sidArg}; options = {};
        Check(!ParseOptions(3, missing, &options), "reject missing SID");
        wchar_t* invalid[] = {exe, cmd, sidArg, invalidSid}; options = {};
        Check(!ParseOptions(4, invalid, &options), "reject malformed SID");
        wchar_t* explicitRemove[] = {exe, cmd, remove, confirm}; options = {};
        Check(ParseOptions(4, explicitRemove, &options) && options.removeData && options.confirmed,
            "explicit removal parsed");

        Manifest manifest;
        manifest.installRoot = testRoot / L"install";
        manifest.userSid = L"S-1-5-21-1-2-3-1001";
        AddRoot(&manifest.ownedRoots, testRoot, manifest.installRoot / L"Tables", L"install-data");
        AddRoot(&manifest.ownedRoots, testRoot, testRoot / L"soundeffect", L"installed-sound-effects");
        AddRoot(&manifest.ownedRoots, testRoot, testRoot / L"user-data", L"user-local-data");
        const fs::path table = manifest.installRoot / L"Tables\\active.cin.enc";
        const fs::path key = manifest.installRoot / L"Tables\\active.key.dpapi";
        Write(table, "encrypted test fixture"); Write(key, "wrapped key fixture");
        Write(testRoot / L"user-data\\input-methods.json"); Write(testRoot / L"soundeffect\\notify.wav");
        const fs::path external = testRoot / L"original.cin";
        const fs::path otherUser = testRoot / L"other-user\\active.key.dpapi";
        const fs::path history = manifest.installRoot / L"historical-backup\\before.dll";
        Write(external); Write(otherUser); Write(history);
        Result keepResult;
        ApplyDataChoice(manifest, false, &keepResult);
        Check(!keepResult.failed, "keep mode succeeds");
        Check(Read(table) == "encrypted test fixture", "encrypted table bytes preserved");
        Check(Read(key) == "wrapped key fixture", "paired DPAPI key bytes preserved");
        Check(fs::exists(testRoot / L"user-data\\input-methods.json"), "user bindings preserved");
        Check(!fs::exists(testRoot / L"soundeffect"), "program sound asset removed");
        for (const auto& name : InstalledFileNames()) Write(manifest.installRoot / name);
        DeleteInstalledBinaries(manifest, false, &keepResult);
        InstalledBinariesAbsent(manifest, false, &keepResult);
        Check(!keepResult.failed, "program removal accepts preserved folders");
        Check(!fs::exists(manifest.installRoot / L"x64\\KeyKeyTSF.dll"), "x64 DLL removed");
        Check(!fs::exists(manifest.installRoot / L"x86\\KeyKeyTSF.dll"), "x86 DLL removed");
        Check(!fs::exists(manifest.installRoot / L"Cininput.exe"), "updater removed");
        Check(fs::exists(manifest.installRoot / L"OpenTPM-Uninstall.exe"), "retry entry retained until success");
        Check(fs::exists(history) && fs::exists(external) && fs::exists(otherUser), "unrelated files preserved");
        DeleteInstalledBinaries(manifest, true, &keepResult);
        InstalledBinariesAbsent(manifest, true, &keepResult);
        Check(!keepResult.failed && !fs::exists(manifest.installRoot / L"OpenTPM-Uninstall.exe"), "final uninstaller cleanup");
        Check(fs::exists(table) && fs::exists(key), "program cleanup keeps table pair");
        Result removeResult;
        ApplyDataChoice(manifest, true, &removeResult);
        Check(!removeResult.failed && !fs::exists(table) && !fs::exists(key), "explicit data cleanup");
        Check(!fs::exists(testRoot / L"user-data"), "selected user data removed");
        Check(fs::exists(otherUser) && fs::exists(external) && fs::exists(history), "other users original CIN backups survive");

        const fs::path programs = testRoot / L"Programs";
        const fs::path link = programs / L"OpenTPM\\由檔案更新.cin.lnk";
        MakeShortcut(link, manifest.installRoot / L"Cininput.exe", L"/update");
        Result shortcuts;
        ProcessShortcut(programs, L"由檔案更新.cin.lnk", manifest.installRoot / L"Cininput.exe", L"/update", false, &shortcuts);
        Check(!shortcuts.failed && fs::exists(link), "preflight does not remove shortcut");
        ProcessShortcut(programs, L"由檔案更新.cin.lnk", manifest.installRoot / L"Cininput.exe", L"/update", true, &shortcuts);
        Check(!shortcuts.failed && !fs::exists(link), "owned shortcut removed");
        MakeShortcut(link, external, L"");
        ProcessShortcut(programs, L"由檔案更新.cin.lnk", manifest.installRoot / L"Cininput.exe", L"/update", true, &shortcuts);
        Check(fs::exists(link), "different shortcut target preserved");

        const fs::path locked = testRoot / L"locked.dll"; Write(locked);
        HANDLE file = CreateFileW(locked.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("lock fixture failed");
        Result deferred;
        DeletePathOrSchedule(locked, false, &deferred);
        Check(deferred.rebootRequired && !deferred.failed && WasScheduled(locked, deferred), "locked file schedules reboot");
        Check(ResultExitCode(deferred) == 3010, "reboot result distinguished");
        deferred.failed = true;
        Check(ResultExitCode(deferred) == 1603, "hard error not hidden by reboot");
        CloseHandle(file);
        const fs::path junction = testRoot / L"link";
        if (CreateSymbolicLinkW(junction.c_str(), (testRoot / L"other-user").c_str(),
            SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) ||
            MakeJunction(junction, testRoot / L"other-user")) {
            Check(!PathChainIsSafe(testRoot, junction / L"active.key.dpapi"), "reparse ancestor rejected");
            Result noFollow; DeleteTreeNoFollow(junction, &noFollow);
            Check(fs::exists(otherUser), "tree removal never follows symlink");
        } else { ++skipped; std::cout << "SKIP reparse fixture unavailable\n"; }

        // Redirect predefined hives in this test process only; no production registry is touched.
        const std::wstring registryRoot = std::wstring(L"Software\\OpenTPMUninstallTests\\") + guidText;
        HKEY machine = nullptr, users = nullptr;
        RegCreateKeyExW(HKEY_CURRENT_USER, (registryRoot + L"\\Machine").c_str(), 0, nullptr, 0,
            KEY_ALL_ACCESS, nullptr, &machine, nullptr);
        RegCreateKeyExW(HKEY_CURRENT_USER, (registryRoot + L"\\Users").c_str(), 0, nullptr, 0,
            KEY_ALL_ACCESS, nullptr, &users, nullptr);
        if (!machine || !users) throw std::runtime_error("isolated registry unavailable");
        const std::wstring personal = manifest.userSid + L"\\Software\\OpenTPM\\StoreTest";
        const std::wstring other = L"S-1-5-21-1-2-3-1002\\Software\\OpenTPM\\StoreTest";
        RegistryFixture(machine, L"Software\\OpenTPM\\StoreTest");
        RegistryFixture(users, personal); RegistryFixture(users, other);
        if (RegOverridePredefKey(HKEY_LOCAL_MACHINE, machine) || RegOverridePredefKey(HKEY_USERS, users))
            throw std::runtime_error("registry override failed");
        Result registryResult;
        CheckPendingReplacement(manifest, &registryResult);
        Check(!registryResult.failed, "missing reboot queue allowed");
        HKEY session = nullptr;
        RegCreateKeyExW(machine, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager", 0, nullptr, 0,
            KEY_ALL_ACCESS, nullptr, &session, nullptr);
        const std::wstring pending = (manifest.installRoot / L"staged.dll").wstring() + wchar_t(0) +
            L"!\\??\\" + (manifest.installRoot / L"x64\\KeyKeyTSF.dll").wstring() + wchar_t(0) + wchar_t(0);
        RegSetValueExW(session, L"PendingFileRenameOperations", 0, REG_MULTI_SZ,
            reinterpret_cast<const BYTE*>(pending.data()), static_cast<DWORD>(pending.size() * sizeof(wchar_t)));
        Result pendingResult;
        CheckPendingReplacement(manifest, &pendingResult);
        Check(pendingResult.failed, "pending replacement refuses uninstall");
        RegCloseKey(session);
        RemoveRegistration(manifest, false, &registryResult);
        Check(!registryResult.failed && ExistsKey(users, personal), "keep user settings in registry");
        Check(ExistsKey(machine, L"Software\\OpenTPM\\StoreTest"), "keep shared registry settings");
        RemoveRegistration(manifest, true, &registryResult);
        Check(!registryResult.failed && !ExistsKey(users, personal), "remove selected user settings");
        Check(!ExistsKey(machine, L"Software\\OpenTPM\\StoreTest"), "remove shared settings explicitly");
        Check(ExistsKey(users, other), "other user settings preserved");
        RegOverridePredefKey(HKEY_LOCAL_MACHINE, nullptr); RegOverridePredefKey(HKEY_USERS, nullptr);
        RegCloseKey(machine); RegCloseKey(users);
        RegDeleteTreeW(HKEY_CURRENT_USER, registryRoot.c_str());
    } catch (const std::exception& error) {
        RegOverridePredefKey(HKEY_LOCAL_MACHINE, nullptr); RegOverridePredefKey(HKEY_USERS, nullptr);
        ++failures; std::cerr << error.what() << '\n';
    }
    Result cleanup;
    if (PathChainIsSafe(fs::path(temp), testRoot) && IsWithin(fs::path(temp), testRoot, false))
        DeleteTreeNoFollow(testRoot, &cleanup);
    Check(!cleanup.failed && !fs::exists(testRoot), "temporary fixture cleanup");
    CoUninitialize();
    std::cout << "cases=" << cases << " failures=" << failures << " skipped=" << skipped << '\n';
    return failures ? 1 : 0;
}
