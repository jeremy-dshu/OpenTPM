#pragma once

#include <array>
#include <set>

namespace
{
    struct UpgradeFailure : std::runtime_error
    {
        DWORD code;
        UpgradeFailure(DWORD value, const char* message) : std::runtime_error(message), code(value) {}
    };

    struct UpgradeFile
    {
        std::wstring name, hash;
    };

    struct UpgradeValue
    {
        std::wstring name;
        DWORD type;
        std::vector<BYTE> bytes;
    };

    struct UpgradeState
    {
        std::wstring root, transaction, target;
        unsigned methods = 0;
        std::vector<UpgradeFile> oldFiles, plan;
        std::vector<std::wstring> directories;
        std::vector<UpgradeValue> registry;
    };

    const wchar_t* const kUpgradeEngines[] = { L"x86\\KeyKeyTSF.dll", L"x64\\KeyKeyTSF.dll" };
    const wchar_t* const kStagedEngines[] = { L"engine32.new", L"engine64.new" };
    const wchar_t* const kRetiredEngines[] = { L"engine32.old", L"engine64.old" };

#if defined(OPENTPM_USER_SETUP_TEST)
    fs::path g_upgradeFixtureRoot;
    std::wstring g_upgradeFixtureNonce;
    bool g_failUpgradeEngineSwitch = false;
#endif

    std::array<unsigned, 4> UpgradeVersion(const std::wstring& text)
    {
        std::array<unsigned, 4> result = {};
        unsigned part = 0, digits = 0;
        for (wchar_t character : text) {
            if (character == L'.') {
                Require(digits && part < 3, "Invalid upgrade version");
                ++part; digits = 0;
            } else {
                Require(character >= L'0' && character <= L'9' && digits < 5, "Invalid upgrade version");
                result[part] = result[part] * 10 + character - L'0';
                Require(result[part] <= 65535, "Invalid upgrade version");
                ++digits;
            }
        }
        Require(digits && part >= 1, "Invalid upgrade version");
        return result;
    }

    std::wstring UpgradeIni(const fs::path& root, const wchar_t* name)
    {
        wchar_t value[256] = {};
        Require(GetPrivateProfileStringW(L"OpenTPM", name, L"", value, ARRAYSIZE(value),
            InstallLayout::NativePath(root / L"installation.ini").c_str()) < ARRAYSIZE(value) - 1, "Invalid installation metadata");
        return value;
    }

    fs::path UpgradePath(const wchar_t* requested, bool allowMissing = false)
    {
#if defined(OPENTPM_USER_SETUP_TEST)
        const fs::path root = fs::path(requested).lexically_normal();
        Require(!g_upgradeFixtureRoot.empty() && root.is_absolute() &&
            !_wcsicmp(root.c_str(), (g_upgradeFixtureRoot / L"app").c_str()) &&
            InstallLayout::SafeDirectory(root, allowMissing), "Upgrade fixture root is not isolated");
        return root;
#else
        return ProgramPath(requested, allowMissing);
#endif
    }

    void UpgradeProtected(const fs::path& path, bool directory)
    {
        HANDLE probe = CreateFileW(InstallLayout::NativePath(path).c_str(), FILE_READ_ATTRIBUTES | READ_CONTROL | (directory ? 0 : GENERIC_READ),
            FILE_SHARE_READ | (directory ? FILE_SHARE_WRITE | FILE_SHARE_DELETE : 0), nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | (directory ? FILE_FLAG_BACKUP_SEMANTICS : 0), nullptr);
        if (probe == INVALID_HANDLE_VALUE && (GetLastError() == ERROR_SHARING_VIOLATION || GetLastError() == ERROR_LOCK_VIOLATION))
            throw UpgradeFailure(ERROR_SHARING_VIOLATION, "Close programs using OpenTPM, then retry the upgrade");
        Require(probe != INVALID_HANDLE_VALUE, "Cannot inspect upgrade path");
        CloseHandle(probe);
#if defined(OPENTPM_USER_SETUP_TEST)
        Require(InstallLayout::SafeDirectory(directory ? path : path.parent_path()), "Reparse upgrade fixture path");
        const DWORD attributes = GetFileAttributesW(InstallLayout::NativePath(path).c_str());
        Require(attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
            (((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) == directory), "Unsafe upgrade fixture object");
#else
        RequireProtectedObject(path, directory);
#endif
    }

    void UpgradeAdministrator()
    {
#if !defined(OPENTPM_USER_SETUP_TEST)
        HANDLE token = nullptr;
        Require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token), "Cannot read upgrade identity");
        TOKEN_ELEVATION elevation = {};
        DWORD size = 0;
        const BOOL read = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
        CloseHandle(token);
        Require(read && elevation.TokenIsElevated, "Program upgrade requires administrator rights");
#endif
    }

    HKEY UpgradeHive()
    {
#if defined(OPENTPM_USER_SETUP_TEST)
        return g_upgradeFixtureNonce.empty() ? UserHive() : HKEY_CURRENT_USER;
#else
        return HKEY_LOCAL_MACHINE;
#endif
    }

    std::wstring UpgradeArpKey()
    {
#if defined(OPENTPM_USER_SETUP_TEST)
        if (g_upgradeFixtureNonce.empty()) return L"UpgradeArp";
        return std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OpenTPM-Upgrade-Fixture-") +
            g_upgradeFixtureNonce + L"_is1";
#else
        return L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{A6036370-61BE-46CB-ACCA-F69C252AE823}_is1";
#endif
    }

    std::vector<UpgradeValue> UpgradeRegistry()
    {
        const auto path = UpgradeArpKey();
        RequirePlainRegistryTree(UpgradeHive(), path);
        HKEY key = nullptr;
        Require(RegOpenKeyExW(UpgradeHive(), path.c_str(), REG_OPTION_OPEN_LINK, KEY_READ, &key) == ERROR_SUCCESS,
            "Installed product registration is missing");
        std::vector<UpgradeValue> values;
        try {
            DWORD children = 0, count = 0;
            Require(RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &children, nullptr, nullptr, &count,
                nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS && !children && count <= 128,
                "Unsupported product registration");
            for (DWORD index = 0; index < count; ++index) {
                wchar_t name[512] = {};
                DWORD length = ARRAYSIZE(name), type = 0, size = 0;
                Require(RegEnumValueW(key, index, name, &length, nullptr, &type, nullptr, &size) == ERROR_SUCCESS &&
                    size <= 65536, "Cannot inspect product registration");
                UpgradeValue value = { name, type, std::vector<BYTE>(size) };
                Require(RegQueryValueExW(key, name, nullptr, &value.type, value.bytes.data(), &size) == ERROR_SUCCESS,
                    "Cannot snapshot product registration");
                value.bytes.resize(size);
                values.push_back(std::move(value));
            }
        } catch (...) { RegCloseKey(key); throw; }
        RegCloseKey(key);
        return values;
    }

    std::wstring UpgradeRegistryText(const std::vector<UpgradeValue>& values, const wchar_t* name)
    {
        for (const auto& value : values) if (!_wcsicmp(value.name.c_str(), name)) {
            Require(value.type == REG_SZ && value.bytes.size() >= sizeof(wchar_t) &&
                value.bytes.size() % sizeof(wchar_t) == 0, "Invalid product registration text");
            const auto text = reinterpret_cast<const wchar_t*>(value.bytes.data());
            const size_t count = value.bytes.size() / sizeof(wchar_t);
            Require(text[count - 1] == 0 && wcsnlen_s(text, count) == count - 1, "Invalid product registration text");
            return std::wstring(text, count - 1);
        }
        return {};
    }

    fs::path UpgradeRelative(const std::wstring& name)
    {
        const fs::path relative(name);
        Require(!relative.empty() && !relative.has_root_path() && relative == relative.lexically_normal() &&
            name.find_first_of(L":*?\"<>|\r\n\t") == std::wstring::npos, "Invalid upgrade relative path");
        for (const auto& part : relative) {
            const auto text = part.wstring();
            Require(!text.empty() && text != L"." && text != L".." && text.back() != L'.' && text.back() != L' ',
                "Invalid upgrade path component");
        }
        return relative;
    }

    std::wstring UpgradeHash(const fs::path& path)
    {
        UpgradeProtected(path, false);
        return CleanupHash(ReadBytes(path, 128 * 1024 * 1024));
    }

    const UpgradeFile* FindUpgradeFile(const std::vector<UpgradeFile>& files, const wchar_t* name)
    {
        const auto item = std::find_if(files.begin(), files.end(), [name](const UpgradeFile& file) {
            return !_wcsicmp(file.name.c_str(), name);
        });
        return item == files.end() ? nullptr : &*item;
    }

    bool IsUpgradeEngine(const wchar_t* name)
    {
        return !_wcsicmp(name, kUpgradeEngines[0]) || !_wcsicmp(name, kUpgradeEngines[1]);
    }

    std::vector<UpgradeFile> UpgradePlan(const wchar_t* path)
    {
        std::wstring text;
        Require(CinTableStorage::ReadStrictUtf8File(path, &text) && text.size() <= 1024 * 1024,
            "Cannot read the bounded upgrade file plan");
        std::vector<UpgradeFile> plan;
        std::set<std::wstring> names;
        std::wistringstream input(text);
        std::wstring line;
        while (std::getline(input, line)) {
            if (!line.empty() && line.back() == L'\r') line.pop_back();
            Require(line.size() > 65 && line[64] == L'\t', "Invalid upgrade file plan line");
            std::wstring hash = line.substr(0, 64), name = line.substr(65);
            Require(std::all_of(hash.begin(), hash.end(), [](wchar_t c) {
                return (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'F'); }), "Invalid upgrade SHA-256");
            name = UpgradeRelative(name).wstring();
            std::wstring folded = name;
            std::transform(folded.begin(), folded.end(), folded.begin(), towlower);
            Require(folded != L"unins000.exe" && folded != L"unins000.dat" &&
                folded != L"removal-files.txt" && folded != L"upgrade-files.txt" &&
                folded.rfind(L"effect\\", 0) != 0 && folded.rfind(L".upgrade", 0) != 0 &&
                names.insert(folded).second && plan.size() < 4096, "Unsupported or duplicate upgrade destination");
            plan.push_back({ name, hash });
        }
        for (const wchar_t* required : { L"installation.ini", L"OpenTPMUserSetup.exe", L"OpenTPM-Uninstall.exe",
            L"x86\\KeyKeyTSF.dll", L"x64\\KeyKeyTSF.dll" })
            Require(names.count(required) != 0 || names.count([&] {
                std::wstring value(required); std::transform(value.begin(), value.end(), value.begin(), towlower); return value;
            }()) != 0, "Upgrade file plan is incomplete");
        return plan;
    }

    fs::path UpgradeBackup(const fs::path& root, const std::wstring& transaction)
    {
        Require(transaction.size() == 32 && std::all_of(transaction.begin(), transaction.end(), [](wchar_t c) {
            return (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'F') || (c >= L'a' && c <= L'f'); }), "Invalid upgrade transaction identifier");
        const fs::path path = root.parent_path() / (root.filename().wstring() + L".upgrade-" + transaction);
        Require(InstallLayout::SafeDirectory(path, true), "Unsafe upgrade backup path");
        if (!Missing(path)) UpgradeProtected(path, true);
        return path;
    }

    void UpgradeWritable(const fs::path& path)
    {
        UpgradeProtected(path, false);
        HANDLE file = CreateFileW(InstallLayout::NativePath(path).c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            throw UpgradeFailure(ERROR_SHARING_VIOLATION, "Close programs using OpenTPM, then retry the upgrade");
        CloseHandle(file);
    }

    unsigned CheckUpgrade(const wchar_t* requested, const wchar_t* target, const wchar_t* planPath)
    {
        const fs::path root = UpgradePath(requested);
        UpgradeProtected(root / L"installation.ini", false);
        const auto next = UpgradeVersion(target), previous = UpgradeVersion(UpgradeIni(root, L"Version"));
        if (!(previous < next)) throw UpgradeFailure(ERROR_PRODUCT_VERSION, "A newer or identical OpenTPM version is installed");
        UpgradeProtected(root, true);
        for (const wchar_t* name : { L"installation.ini", L"OpenTPMUserSetup.exe", L"OpenTPM-Uninstall.exe",
            L"unins000.exe", L"unins000.dat" }) UpgradeProtected(root / name, false);
        Require(UpgradeIni(root, L"Layout") == L"1" && UpgradeIni(root, L"MethodManager") == L"1" &&
            UpgradeIni(root, L"AvailableMethods") == L"7", "Installed layout does not support in-place upgrade");
        const unsigned methods = GetPrivateProfileIntW(L"OpenTPM", L"Methods", 8, InstallLayout::NativePath(root / L"installation.ini").c_str());
        Require(methods <= 7, "Invalid installed input-method mask");
        const auto registry = UpgradeRegistry();
        std::wstring location = UpgradeRegistryText(registry, L"InstallLocation");
        if (location.empty()) location = UpgradeRegistryText(registry, L"Inno Setup: App Path");
        fs::path saved = fs::path(location).lexically_normal();
        if (saved.filename().empty()) saved = saved.parent_path();
        Require(!location.empty() && !_wcsicmp(saved.c_str(), root.c_str()) &&
            UpgradeVersion(UpgradeRegistryText(registry, L"DisplayVersion")) == previous,
            "Installed product identity or version does not match this directory");
        if (HasPendingProgramOperation(root, PendingFileOperations()))
            throw UpgradeFailure(ERROR_SUCCESS_REBOOT_REQUIRED, "Restart Windows before upgrading this installation");
        const auto prefix = root.filename().wstring() + L".upgrade-";
        for (const auto& entry : fs::directory_iterator(InstallLayout::NativePath(root.parent_path()))) {
            const auto name = entry.path().filename().wstring();
            Require(name.size() < prefix.size() || _wcsnicmp(name.c_str(), prefix.c_str(), prefix.size()) != 0,
                "A previous upgrade requires recovery before retrying");
        }
        const auto plan = UpgradePlan(planPath);
        for (const auto& file : plan) {
            const fs::path path = root / UpgradeRelative(file.name);
            if (IsUpgradeEngine(file.name.c_str()))
                Require(!Missing(path), "Installed TSF engine is missing");
            if (!Missing(path) && UpgradeHash(path) != file.hash) UpgradeWritable(path);
        }
        for (const wchar_t* name : { L"unins000.exe", L"unins000.dat" }) UpgradeWritable(root / name);
#if !defined(OPENTPM_USER_SETUP_TEST)
        ValidateRemovalRoot(root.c_str());
        ValidateMethodManagerRoot(root.c_str());
#endif
        return methods;
    }

    fs::path UpgradeResumeDirectory(const fs::path& root)
    {
        return root.parent_path() / (root.filename().wstring() + L".restart-" + OPENTPM_VERSION_WTEXT);
    }

    void ScheduleUpgradeResume(const wchar_t* requested, const wchar_t* installer, const wchar_t* expectedHash)
    {
        UpgradeAdministrator();
        const auto root = UpgradePath(requested);
        UpgradeProtected(root, true);
        UpgradeProtected(root / L"installation.ini", false);
        const auto previous = UpgradeIni(root, L"Version");
        const auto registry = UpgradeRegistry();
        auto path = UpgradeRegistryText(registry, L"InstallLocation");
        if (path.empty()) path = UpgradeRegistryText(registry, L"Inno Setup: App Path");
        auto saved = fs::path(path).lexically_normal();
        if (saved.filename().empty()) saved = saved.parent_path();
        Require(!path.empty() && !_wcsicmp(saved.c_str(), root.c_str()) &&
            UpgradeVersion(UpgradeRegistryText(registry, L"DisplayVersion")) == UpgradeVersion(previous) &&
            UpgradeVersion(previous) < UpgradeVersion(OPENTPM_VERSION_WTEXT),
            "Cannot schedule an upgrade for a different installation");

        const auto bytes = ReadBytes(installer, 128 * 1024 * 1024);
        Require(CleanupHash(bytes) == expectedHash, "Reboot installer failed the embedded hash check");
        const auto folder = UpgradeResumeDirectory(root);
        const auto setup = folder / L"OpenTPM-Resume.exe";
        const auto command = L"\"" + setup.wstring() + L"\" /ResumeFrom=" + previous + L" /NORESTART /LOG";
        Require(command.size() < MAX_PATH && setup.wstring().find_first_of(L"\"\r\n") == std::wstring::npos,
            "Reboot installer command is too long or unsafe");
#if defined(OPENTPM_USER_SETUP_TEST)
        Require(!g_upgradeFixtureNonce.empty(), "Reboot upgrade fixture is not isolated");
        const auto keyPath = L"Software\\OpenTPM\\UpgradeFixture\\" + g_upgradeFixtureNonce + L"\\RunOnce";
#else
        const std::wstring keyPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";
#endif
        const wchar_t keyName[] = L"OpenTPMProgramUpgrade";
        RequirePlainRegistryTree(UpgradeHive(), keyPath);
        HKEY key = nullptr;
        Require(RegCreateKeyExW(UpgradeHive(), keyPath.c_str(), 0, nullptr, 0,
            KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &key, nullptr) == ERROR_SUCCESS,
            "Cannot prepare the reboot continuation");
        try {
            wchar_t pending[MAX_PATH] = {};
            DWORD size = sizeof(pending);
            const LONG status = RegGetValueW(key, nullptr, keyName, RRF_RT_REG_SZ, nullptr, pending, &size);
            Require(status == ERROR_FILE_NOT_FOUND || (status == ERROR_SUCCESS && command == pending),
                "Another OpenTPM reboot upgrade is already scheduled");
            if (Missing(folder))
                Require(CreateDirectoryW(InstallLayout::NativePath(folder).c_str(), nullptr),
                    "Cannot create the protected reboot directory");
            UpgradeProtected(folder, true);
            if (Missing(setup)) WriteNew(setup, bytes);
            Require(UpgradeHash(setup) == expectedHash, "Protected reboot installer did not verify");
            Require(RegSetValueExW(key, keyName, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS,
                "Cannot register the reboot continuation");
        } catch (...) {
            RegCloseKey(key);
            throw;
        }
        RegCloseKey(key);
    }

    void CleanupUpgradeResume(const wchar_t* requested, const wchar_t* invoked)
    {
        UpgradeAdministrator();
        const auto root = UpgradePath(requested);
        const auto folder = UpgradeResumeDirectory(root);
        const auto setup = folder / L"OpenTPM-Resume.exe";
        if (_wcsicmp(setup.c_str(), fs::path(invoked).lexically_normal().c_str()) ||
            UpgradeVersion(UpgradeIni(root, L"Version")) != UpgradeVersion(OPENTPM_VERSION_WTEXT))
            return;
        UpgradeProtected(folder, true);
#if defined(OPENTPM_USER_SETUP_TEST)
        UpgradeProtected(setup, false);
#else
        RequireProtectedFile(setup);
#endif
        if (DeleteFileW(InstallLayout::NativePath(setup).c_str())) {
            RemoveDirectoryW(InstallLayout::NativePath(folder).c_str());
            return;
        }
#if !defined(OPENTPM_USER_SETUP_TEST)
        // SetupLdr may still be running from this path. Remove only its own copy.
        Require(MoveFileExW(InstallLayout::NativePath(setup).c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT),
            "Cannot retire the completed reboot installer");
        MoveFileExW(InstallLayout::NativePath(folder).c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
#endif
    }

    void UpgradeNumber(std::vector<BYTE>& bytes, DWORD value)
    {
        const auto start = reinterpret_cast<const BYTE*>(&value);
        bytes.insert(bytes.end(), start, start + sizeof(value));
    }

    void UpgradeText(std::vector<BYTE>& bytes, const std::wstring& value)
    {
        Require(value.size() <= 32768, "Upgrade journal text is too long");
        UpgradeNumber(bytes, static_cast<DWORD>(value.size()));
        const auto start = reinterpret_cast<const BYTE*>(value.data());
        bytes.insert(bytes.end(), start, start + value.size() * sizeof(wchar_t));
    }

    std::vector<BYTE> UpgradeBytes(const UpgradeState& state)
    {
        std::vector<BYTE> bytes;
        UpgradeNumber(bytes, 0x3155504F);
        UpgradeText(bytes, state.root); UpgradeText(bytes, state.transaction); UpgradeText(bytes, state.target);
        UpgradeNumber(bytes, state.methods);
        for (const auto* files : { &state.oldFiles, &state.plan }) {
            UpgradeNumber(bytes, static_cast<DWORD>(files->size()));
            for (const auto& file : *files) { UpgradeText(bytes, file.name); UpgradeText(bytes, file.hash); }
        }
        UpgradeNumber(bytes, static_cast<DWORD>(state.directories.size()));
        for (const auto& directory : state.directories) UpgradeText(bytes, directory);
        UpgradeNumber(bytes, static_cast<DWORD>(state.registry.size()));
        for (const auto& value : state.registry) {
            UpgradeText(bytes, value.name); UpgradeNumber(bytes, value.type);
            UpgradeNumber(bytes, static_cast<DWORD>(value.bytes.size()));
            bytes.insert(bytes.end(), value.bytes.begin(), value.bytes.end());
        }
        Require(bytes.size() <= 16 * 1024 * 1024, "Upgrade journal is too large");
        return bytes;
    }

    UpgradeState LoadUpgrade(const fs::path& backup, const fs::path& root, const std::wstring& transaction)
    {
        UpgradeProtected(backup / L"state.bin", false);
        const auto bytes = ReadBytes(backup / L"state.bin", 16 * 1024 * 1024);
        size_t position = 0;
        const auto number = [&]() {
            DWORD value;
            Require(position + sizeof(value) <= bytes.size(), "Truncated upgrade journal");
            memcpy(&value, bytes.data() + position, sizeof(value)); position += sizeof(value); return value;
        };
        const auto text = [&]() {
            const DWORD size = number();
            Require(size <= 32768 && position + static_cast<size_t>(size) * 2 <= bytes.size(), "Invalid upgrade journal text");
            std::wstring value(size, L'\0');
            memcpy(value.data(), bytes.data() + position, static_cast<size_t>(size) * 2); position += static_cast<size_t>(size) * 2;
            Require(value.find(L'\0') == std::wstring::npos, "NUL in upgrade journal"); return value;
        };
        UpgradeState state;
        Require(number() == 0x3155504F, "Unsupported upgrade journal");
        state.root = text(); state.transaction = text(); state.target = text(); state.methods = number();
        Require(!_wcsicmp(state.root.c_str(), root.c_str()) && !_wcsicmp(state.transaction.c_str(), transaction.c_str()) && state.methods <= 7,
            "Upgrade journal belongs to another installation");
        (void)UpgradeVersion(state.target);
        for (auto* files : { &state.oldFiles, &state.plan }) {
            const DWORD count = number(); Require(count <= 4096, "Too many upgrade journal files");
            std::set<std::wstring> names;
            for (DWORD index = 0; index < count; ++index) {
                UpgradeFile file = { text(), text() }; (void)UpgradeRelative(file.name);
                Require(file.hash.size() == 64 && names.insert(file.name).second, "Invalid upgrade journal file");
                files->push_back(std::move(file));
            }
        }
        const DWORD directories = number(); Require(directories <= 4096, "Too many upgrade journal directories");
        for (DWORD index = 0; index < directories; ++index) {
            auto name = text(); (void)UpgradeRelative(name); state.directories.push_back(std::move(name));
        }
        const DWORD values = number(); Require(values <= 128, "Too many upgrade registry values");
        for (DWORD index = 0; index < values; ++index) {
            UpgradeValue value; value.name = text(); value.type = number(); const DWORD size = number();
            Require(size <= 65536 && position + size <= bytes.size(), "Invalid upgrade registry value");
            value.bytes.assign(bytes.begin() + position, bytes.begin() + position + size); position += size;
            state.registry.push_back(std::move(value));
        }
        Require(position == bytes.size(), "Trailing upgrade journal data");
        return state;
    }

    void UpgradeDirectories(const fs::path& root, const fs::path& relative)
    {
        fs::path current = root;
        if (Missing(current)) Require(CreateDirectoryW(InstallLayout::NativePath(current).c_str(), nullptr), "Cannot recreate upgrade directory");
        UpgradeProtected(current, true);
        for (const auto& part : relative) {
            current /= part;
            if (Missing(current)) Require(CreateDirectoryW(InstallLayout::NativePath(current).c_str(), nullptr), "Cannot create upgrade directory");
            UpgradeProtected(current, true);
        }
    }

    void BeginUpgrade(const wchar_t* requested, const std::wstring& transaction, const wchar_t* target, const wchar_t* planPath)
    {
        UpgradeAdministrator();
        const auto root = UpgradePath(requested), backup = UpgradeBackup(root, transaction);
        UpgradeState state;
        state.methods = CheckUpgrade(requested, target, planPath);
        state.root = root.wstring(); state.transaction = transaction; state.target = target;
        state.plan = UpgradePlan(planPath); state.registry = UpgradeRegistry();
        const fs::path diskRoot = InstallLayout::NativePath(root);
        for (const auto& entry : fs::recursive_directory_iterator(diskRoot)) {
            const auto relative = entry.path().lexically_relative(diskRoot).wstring(); (void)UpgradeRelative(relative);
            const auto path = root / relative;
            const DWORD attributes = GetFileAttributesW(InstallLayout::NativePath(path).c_str());
            Require(attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT), "Reparse point in installed program");
            const bool directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            UpgradeProtected(path, directory);
            if (directory) state.directories.push_back(relative);
            else state.oldFiles.push_back({ relative, UpgradeHash(path) });
            Require(state.oldFiles.size() <= 4096 && state.directories.size() <= 4096, "Installed program inventory is too large");
        }
        Require(CreateDirectoryW(InstallLayout::NativePath(backup).c_str(), nullptr), "Cannot create a new upgrade backup");
        UpgradeProtected(backup, true);
        WriteNew(backup / L"state.bin", UpgradeBytes(state));
        UpgradeDirectories(backup, L"files");
        for (const auto& file : state.oldFiles) {
            const auto relative = UpgradeRelative(file.name), destination = backup / L"files" / relative;
            UpgradeDirectories(backup / L"files", relative.parent_path());
            const auto bytes = ReadBytes(root / relative, 128 * 1024 * 1024);
            Require(CleanupHash(bytes) == file.hash, "Installed file changed during upgrade backup");
            WriteNew(destination, bytes);
            Require(UpgradeHash(destination) == file.hash, "Upgrade backup did not verify");
        }
        WriteNew(backup / L"ready", {});
    }

    void RestoreUpgradeRegistry(const std::vector<UpgradeValue>& values)
    {
        const auto path = UpgradeArpKey();
        if (KeyExists(UpgradeHive(), path.c_str())) {
            (void)UpgradeRegistry();
            Require(RegDeleteTreeW(UpgradeHive(), path.c_str()) == ERROR_SUCCESS, "Cannot restore product registration");
        }
        HKEY key = nullptr;
        Require(RegCreateKeyExW(UpgradeHive(), path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, nullptr) == ERROR_SUCCESS,
            "Cannot recreate product registration");
        try {
            for (const auto& value : values)
                Require(RegSetValueExW(key, value.name.c_str(), 0, value.type, value.bytes.data(),
                    static_cast<DWORD>(value.bytes.size())) == ERROR_SUCCESS, "Cannot restore product registration value");
            Require(RegFlushKey(key) == ERROR_SUCCESS, "Cannot persist restored product registration");
        } catch (...) { RegCloseKey(key); throw; }
        RegCloseKey(key);
        auto current = UpgradeRegistry();
        const auto order = [](const UpgradeValue& a, const UpgradeValue& b) { return a.name < b.name; };
        auto expected = values; std::sort(current.begin(), current.end(), order); std::sort(expected.begin(), expected.end(), order);
        Require(current.size() == expected.size(), "Restored product registration count differs");
        for (size_t index = 0; index < current.size(); ++index)
            Require(current[index].name == expected[index].name && current[index].type == expected[index].type &&
                current[index].bytes == expected[index].bytes, "Restored product registration differs");
    }

    void CleanUpgrade(const fs::path& backup, const UpgradeState& state)
    {
        std::set<fs::path> owned = { L"state.bin", L"ready", L"committed", L"restored", L"files" };
        for (unsigned index = 0; index < ARRAYSIZE(kUpgradeEngines); ++index) {
            owned.insert(kStagedEngines[index]);
            owned.insert(kRetiredEngines[index]);
        }
        for (const auto& file : state.oldFiles) {
            fs::path path = fs::path(L"files") / UpgradeRelative(file.name);
            while (!path.empty()) { owned.insert(path); path = path.parent_path(); }
        }
        const fs::path diskBackup = InstallLayout::NativePath(backup);
        for (const auto& entry : fs::recursive_directory_iterator(diskBackup)) {
            const auto relative = entry.path().lexically_relative(diskBackup);
            Require(owned.count(relative) != 0, "Unrecognized upgrade backup entry was preserved");
            UpgradeProtected(backup / relative, entry.is_directory());
        }
        for (const auto& file : state.oldFiles) RemoveFile(backup / L"files" / UpgradeRelative(file.name));
        for (unsigned index = 0; index < ARRAYSIZE(kUpgradeEngines); ++index) {
            RemoveFile(backup / kStagedEngines[index]);
            RemoveFile(backup / kRetiredEngines[index]);
        }
        std::vector<fs::path> directories;
        for (const auto& relative : owned) if (relative != L"files" && relative.parent_path() != fs::path() &&
            !Missing(backup / relative) && fs::is_directory(InstallLayout::NativePath(backup / relative))) directories.push_back(relative);
        std::sort(directories.begin(), directories.end(), [](const fs::path& a, const fs::path& b) {
            return a.native().size() > b.native().size(); });
        for (const auto& relative : directories) Require(RemoveDirectoryW(InstallLayout::NativePath(backup / relative).c_str()), "Cannot remove upgrade backup directory");
        if (!Missing(backup / L"files")) Require(RemoveDirectoryW(InstallLayout::NativePath(backup / L"files").c_str()), "Cannot remove upgrade backup files directory");
        RemoveFile(backup / L"ready"); RemoveFile(backup / L"state.bin");
        RemoveFile(backup / L"restored"); RemoveFile(backup / L"committed");
        Require(RemoveDirectoryW(InstallLayout::NativePath(backup).c_str()), "Cannot remove the completed upgrade backup");
    }

    bool UpgradeMarker(const fs::path& backup, const wchar_t* name)
    {
        const auto path = backup / name;
        if (Missing(path)) return false;
        UpgradeProtected(path, false);
        Require(ReadBytes(path, 0).empty(), "Invalid upgrade transaction marker");
        return true;
    }

    void CleanUpgradeMarkers(const fs::path& backup)
    {
        // A crash after state.bin was removed can leave only final markers.
        for (const auto& entry : fs::directory_iterator(InstallLayout::NativePath(backup))) {
            const auto name = entry.path().filename().wstring();
            Require(name == L"ready" || name == L"committed" || name == L"restored",
                "Incomplete upgrade backup needs manual recovery");
            (void)UpgradeMarker(backup, name.c_str());
        }
        RemoveFile(backup / L"ready"); RemoveFile(backup / L"restored"); RemoveFile(backup / L"committed");
        Require(RemoveDirectoryW(InstallLayout::NativePath(backup).c_str()), "Cannot remove completed upgrade markers");
    }

    int RollbackUpgrade(const wchar_t* requested, const std::wstring& transaction)
    {
        UpgradeAdministrator();
        const auto root = UpgradePath(requested, true), backup = UpgradeBackup(root, transaction);
        if (Missing(backup)) return 0;
        if (Missing(backup / L"state.bin")) {
            const bool committed = UpgradeMarker(backup, L"committed");
            Require(committed || UpgradeMarker(backup, L"restored") || fs::is_empty(InstallLayout::NativePath(backup)),
                "Unverified upgrade backup needs manual recovery");
            try { CleanUpgradeMarkers(backup); return 0; }
            catch (const std::exception&) { if (committed) return 4104; throw; }
        }
        const auto state = LoadUpgrade(backup, root, transaction);
        if (UpgradeMarker(backup, L"committed")) {
            try { CleanUpgrade(backup, state); return 0; } catch (const std::exception&) { return 4104; }
        }
        if (UpgradeMarker(backup, L"ready") && !UpgradeMarker(backup, L"restored")) {
            UpgradeDirectories(root, {});
            for (const auto& directory : state.directories) UpgradeDirectories(root, UpgradeRelative(directory));
            for (const auto& file : state.oldFiles) {
                const auto relative = UpgradeRelative(file.name), target = root / relative;
                if (!Missing(target) && UpgradeHash(target) == file.hash) continue;
                if (!Missing(target)) UpgradeWritable(target);
                const auto original = backup / L"files" / relative;
                Require(UpgradeHash(original) == file.hash, "Upgrade rollback bytes did not verify");
                UpgradeDirectories(root, relative.parent_path());
                const fs::path temporary = target.wstring() + L".upgrade-restore-" + transaction;
                Require(Missing(temporary), "Upgrade restore temporary path already exists");
                WriteNew(temporary, ReadBytes(original, 128 * 1024 * 1024));
                if (!MoveFileExW(InstallLayout::NativePath(temporary).c_str(), InstallLayout::NativePath(target).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                    RemoveFile(temporary); throw std::runtime_error("Cannot restore original program file");
                }
                Require(UpgradeHash(target) == file.hash, "Restored program file differs");
            }
            for (const auto& file : state.plan) {
                if (std::none_of(state.oldFiles.begin(), state.oldFiles.end(), [&](const UpgradeFile& old) {
                    return !_wcsicmp(old.name.c_str(), file.name.c_str()); })) {
                    const auto path = root / UpgradeRelative(file.name);
                    if (!Missing(path)) {
                        Require(UpgradeHash(path) == file.hash, "Unexpected newly introduced file was preserved");
                        UpgradeWritable(path); RemoveFile(path);
                    }
                }
            }
            std::set<fs::path> newDirectories;
            for (const auto& file : state.plan) {
                auto relative = UpgradeRelative(file.name).parent_path();
                while (!relative.empty()) {
                    if (std::none_of(state.directories.begin(), state.directories.end(), [&](const std::wstring& old) {
                        return !_wcsicmp(old.c_str(), relative.c_str()); })) newDirectories.insert(relative);
                    relative = relative.parent_path();
                }
            }
            std::vector<fs::path> ordered(newDirectories.begin(), newDirectories.end());
            std::sort(ordered.begin(), ordered.end(), [](const fs::path& a, const fs::path& b) { return a.native().size() > b.native().size(); });
            for (const auto& relative : ordered) if (!Missing(root / relative)) {
                UpgradeProtected(root / relative, true);
                if (fs::is_empty(InstallLayout::NativePath(root / relative))) Require(RemoveDirectoryW(InstallLayout::NativePath(root / relative).c_str()), "Cannot remove new upgrade directory");
                else std::fprintf(stderr, "OpenTPM upgrade: preserved additional entries in %s\n", relative.u8string().c_str());
            }
            RestoreUpgradeRegistry(state.registry);
            WriteNew(backup / L"restored", {});
        }
        CleanUpgrade(backup, state);
        return 0;
    }

    int RecoverUpgrade(const wchar_t* requested)
    {
        UpgradeAdministrator();
        const auto root = UpgradePath(requested);
        const auto prefix = root.filename().wstring() + L".upgrade-";
        std::wstring pending;
        for (const auto& entry : fs::directory_iterator(InstallLayout::NativePath(root.parent_path()))) {
            const auto name = entry.path().filename().wstring();
            if (name.size() < prefix.size() || _wcsnicmp(name.c_str(), prefix.c_str(), prefix.size()))
                continue;
            Require(pending.empty(), "Multiple upgrade backups need manual review");
            pending = name.substr(prefix.size());
            (void)UpgradeBackup(root, pending);
        }
        return pending.empty() ? 0 : RollbackUpgrade(requested, pending);
    }

    struct UpgradeEngineHandle
    {
        HANDLE handle = INVALID_HANDLE_VALUE;
        ~UpgradeEngineHandle() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
        UpgradeEngineHandle() = default;
        UpgradeEngineHandle(const UpgradeEngineHandle&) = delete;
        UpgradeEngineHandle& operator=(const UpgradeEngineHandle&) = delete;

        void Open(const fs::path& path)
        {
            UpgradeProtected(path, false);
            handle = CreateFileW(InstallLayout::NativePath(path).c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0,
                nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (handle == INVALID_HANDLE_VALUE) {
                const DWORD error = GetLastError();
                if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_USER_MAPPED_FILE)
                    throw UpgradeFailure(ERROR_SHARING_VIOLATION, "The TSF engine became busy before commit");
                throw UpgradeFailure(error, "Cannot reserve the TSF engine for upgrade");
            }
        }

        std::wstring Hash() const
        {
            LARGE_INTEGER length = {}, beginning = {};
            Require(GetFileSizeEx(handle, &length) && length.QuadPart > 0 && length.QuadPart <= 128 * 1024 * 1024 &&
                SetFilePointerEx(handle, beginning, nullptr, FILE_BEGIN), "Cannot inspect reserved TSF engine");
            const DWORD size = static_cast<DWORD>(length.QuadPart);
            std::vector<BYTE> bytes(size);
            DWORD read = 0;
            Require(ReadFile(handle, bytes.data(), size, &read, nullptr) && read == size,
                "Cannot read reserved TSF engine");
            return CleanupHash(bytes);
        }

        bool Rename(const fs::path& destination) const
        {
            const auto path = InstallLayout::NativePath(destination);
            const auto nameBytes = static_cast<DWORD>(path.size() * sizeof(wchar_t));
            std::vector<BYTE> buffer(sizeof(FILE_RENAME_INFO) + nameBytes, 0);
            const auto info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
            info->FileNameLength = nameBytes;
            std::memcpy(info->FileName, path.data(), nameBytes);
            return SetFileInformationByHandle(handle, FileRenameInfo, info, static_cast<DWORD>(buffer.size())) != FALSE;
        }
    };

    void CommitUpgradeEngines(const fs::path& root, const fs::path& backup, const UpgradeState& state,
        const std::array<const wchar_t*, 2>& sources)
    {
        struct Engine
        {
            UpgradeEngineHandle oldFile, newFile;
            fs::path installed, staged, retired;
            const UpgradeFile* planned = nullptr;
            bool oldMoved = false, newMoved = false;
        };
        std::array<Engine, 2> engines;
        for (unsigned index = 0; index < engines.size(); ++index) {
            auto& engine = engines[index];
            const auto oldFile = FindUpgradeFile(state.oldFiles, kUpgradeEngines[index]);
            const auto planned = FindUpgradeFile(state.plan, kUpgradeEngines[index]);
            Require(oldFile && planned, "Both TSF engines must be recorded in the upgrade");
            engine.installed = root / kUpgradeEngines[index];
            Require(UpgradeHash(engine.installed) == oldFile->hash, "Installed TSF engine changed during upgrade");
            if (oldFile->hash == planned->hash) continue;
            Require(sources[index] != nullptr, "New TSF engine payload is missing");
            const auto bytes = ReadBytes(sources[index], 128 * 1024 * 1024);
            Require(CleanupHash(bytes) == planned->hash, "Staged TSF engine differs from the upgrade plan");
            engine.staged = backup / kStagedEngines[index];
            engine.retired = backup / kRetiredEngines[index];
            WriteNew(engine.staged, bytes);
            engine.newFile.Open(engine.staged);
            engine.oldFile.Open(engine.installed);
            Require(engine.oldFile.Hash() == oldFile->hash && engine.newFile.Hash() == planned->hash,
                "Reserved TSF engines did not verify");
            engine.planned = planned;
        }

        // Hold both changing images until they are replaced and verified. Their
        // exclusive handles keep a host from loading a partly switched pair.
        try {
            for (auto& engine : engines) if (engine.planned) {
                Require(engine.oldFile.Rename(engine.retired), "Cannot retire the original TSF engine");
                engine.oldMoved = true;
            }
            for (auto& engine : engines) if (engine.planned) {
                Require(engine.newFile.Rename(engine.installed), "Cannot publish the new TSF engine");
                engine.newMoved = true;
#if defined(OPENTPM_USER_SETUP_TEST)
                if (g_failUpgradeEngineSwitch) throw std::runtime_error("Injected TSF engine switch failure");
#endif
                Require(engine.newFile.Hash() == engine.planned->hash && FlushFileBuffers(engine.newFile.handle),
                    "Published TSF engine did not verify");
            }
            WriteNew(backup / L"committed", {});
        } catch (...) {
            bool restored = true;
            for (auto& engine : engines) if (engine.newMoved && !engine.newFile.Rename(engine.staged))
                restored = false;
            for (auto& engine : engines) if (engine.oldMoved && !engine.oldFile.Rename(engine.installed))
                restored = false;
            Require(restored, "TSF switch rollback needs the protected backup");
            throw;
        }
    }

    int CommitUpgrade(const wchar_t* requested, const std::wstring& transaction,
        const std::array<const wchar_t*, 2>& engines = {})
    {
        UpgradeAdministrator();
        const auto root = UpgradePath(requested), backup = UpgradeBackup(root, transaction);
        if (Missing(backup)) return 0;
        if (UpgradeMarker(backup, L"committed")) {
            try {
                if (Missing(backup / L"state.bin")) CleanUpgradeMarkers(backup);
                else CleanUpgrade(backup, LoadUpgrade(backup, root, transaction));
                return 0;
            } catch (const std::exception&) { return 4104; }
        }
        const auto state = LoadUpgrade(backup, root, transaction);
        if (!UpgradeMarker(backup, L"committed")) {
            Require(UpgradeMarker(backup, L"ready") && !UpgradeMarker(backup, L"restored"), "Upgrade was not ready to commit");
            for (const auto& file : state.plan) if (_wcsicmp(file.name.c_str(), L"installation.ini") &&
                !IsUpgradeEngine(file.name.c_str()))
                Require(UpgradeHash(root / UpgradeRelative(file.name)) == file.hash, "New program file failed verification");
            Require(UpgradeVersion(UpgradeIni(root, L"Version")) == UpgradeVersion(state.target) &&
                GetPrivateProfileIntW(L"OpenTPM", L"Methods", 8, InstallLayout::NativePath(root / L"installation.ini").c_str()) == state.methods,
                "Upgrade changed the installed input-method selection");
#if !defined(OPENTPM_USER_SETUP_TEST)
            ValidateMethodManagerRoot(root.c_str());
#endif
            const auto registry = UpgradeRegistry();
            Require(UpgradeVersion(UpgradeRegistryText(registry, L"DisplayVersion")) == UpgradeVersion(state.target),
                "New product registration version did not verify");
            CommitUpgradeEngines(root, backup, state, engines);
        }
        try { CleanUpgrade(backup, state); return 0; }
        catch (const std::exception&) { return 4104; }
    }

    bool RunUpgradeCommand(int count, wchar_t* arguments[], int& result)
    {
        if (count == 5 && !wcscmp(arguments[1], L"/upgrade-check")) {
            std::printf("%u\n", CheckUpgrade(arguments[2], arguments[3], arguments[4]));
        } else if (count == 6 && !wcscmp(arguments[1], L"/upgrade-begin")) {
            BeginUpgrade(arguments[2], arguments[3], arguments[4], arguments[5]);
        } else if (count == 4 && !wcscmp(arguments[1], L"/upgrade-rollback")) {
            result = RollbackUpgrade(arguments[2], arguments[3]);
        } else if (count == 3 && !wcscmp(arguments[1], L"/upgrade-recover")) {
            result = RecoverUpgrade(arguments[2]);
        } else if (count == 4 && !wcscmp(arguments[1], L"/upgrade-commit")) {
            result = CommitUpgrade(arguments[2], arguments[3]);
        } else if (count == 6 && !wcscmp(arguments[1], L"/upgrade-commit")) {
            result = CommitUpgrade(arguments[2], arguments[3], { arguments[4], arguments[5] });
        } else if (count == 5 && !wcscmp(arguments[1], L"/upgrade-defer")) {
            ScheduleUpgradeResume(arguments[2], arguments[3], arguments[4]);
        } else if (count == 4 && !wcscmp(arguments[1], L"/upgrade-resume-cleanup")) {
            CleanupUpgradeResume(arguments[2], arguments[3]);
        } else return false;
        return true;
    }
}
