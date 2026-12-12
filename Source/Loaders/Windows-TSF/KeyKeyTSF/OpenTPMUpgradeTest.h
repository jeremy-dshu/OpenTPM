#pragma once

#include <functional>

namespace
{
    int RunUpgradeFixture(int count, wchar_t* arguments[])
    {
        if (count < 5) return 64;
        try {
            const fs::path fixture = fs::path(arguments[2]).lexically_normal();
            const std::wstring nonce = arguments[3];
            Require(nonce.size() == 32 && std::all_of(nonce.begin(), nonce.end(), [](wchar_t c) {
                return (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'F') || (c >= L'a' && c <= L'f'); }),
                "Invalid isolated upgrade nonce");
            wchar_t module[32768] = {};
            const DWORD size = GetModuleFileNameW(nullptr, module, ARRAYSIZE(module));
            Require(size && size < ARRAYSIZE(module), "Cannot locate the upgrade test binary");
            wchar_t expanded[32768] = {};
            const DWORD expandedSize = GetLongPathNameW(module, expanded, ARRAYSIZE(expanded));
            Require(expandedSize && expandedSize < ARRAYSIZE(expanded), "Cannot expand the upgrade test binary path");
            fs::path release(expanded);
            for (unsigned index = 0; index != 4; ++index) release = release.parent_path();
            const fs::path allowed = release / L"Source" / L"artifacts" / L"OpenTPM";
            const fs::path relative = fixture.lexically_relative(allowed);
            bool namedFixture = false;
            Require(fixture.is_absolute() && !relative.empty() && !relative.has_root_path() &&
                InstallLayout::SafeDirectory(fixture), "Upgrade fixture is outside the release test tree");
            for (const auto& part : relative) {
                Require(part != L".." && part != L".", "Upgrade fixture escaped the release test tree");
                if (!_wcsicmp(part.c_str(), L"Fixtures")) namedFixture = true;
            }
            Require(namedFixture, "Upgrade fixture must be inside a Fixtures directory");
            g_upgradeFixtureRoot = fixture;
            g_upgradeFixtureNonce = nonce;
            int result = 0;
            if (!RunUpgradeCommand(count - 3, arguments + 3, result)) result = 64;
            return result;
        } catch (const UpgradeFailure& error) {
            std::cerr << "Upgrade fixture: " << error.what() << '\n'; return static_cast<int>(error.code);
        } catch (const std::exception& error) {
            std::cerr << "Upgrade fixture: " << error.what() << '\n'; return 1603;
        }
    }

    void UpgradeTestText(const wchar_t* name, const std::wstring& value)
    {
        HKEY key = nullptr;
        Require(RegCreateKeyExW(UpgradeHive(), UpgradeArpKey().c_str(), 0, nullptr, 0, KEY_ALL_ACCESS,
            nullptr, &key, nullptr) == ERROR_SUCCESS, "Create isolated upgrade product");
        const auto status = RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
            static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key); Require(status == ERROR_SUCCESS, "Write isolated upgrade product");
    }

    void UpgradeTestReplace(const fs::path& path, const std::vector<BYTE>& bytes)
    {
        RemoveFile(path); WriteNew(path, bytes);
    }

    int UpgradeTestError(const std::function<void()>& action)
    {
        try { action(); return 0; }
        catch (const UpgradeFailure& error) { return static_cast<int>(error.code); }
        catch (const std::exception&) { return 1603; }
    }

    void RunUpgradeTests(const fs::path& fixture, const fs::path& realDll)
    {
        g_upgradeFixtureRoot = fixture / L"upgrade";
        g_upgradeFixtureNonce.clear();
        const auto root = g_upgradeFixtureRoot / L"app";
        fs::create_directories(root / L"x86"); fs::create_directories(root / L"x64");
        fs::create_directories(root / L"licenses");
        const auto ini = root / L"installation.ini";
        const auto originalIni = Bytes("[OpenTPM]\r\nVersion=1.14\r\nLayout=1\r\nMethods=3\r\nMethodManager=1\r\nAvailableMethods=7\r\n");
        WriteNew(ini, originalIni);
        const auto previous = Bytes("old program bytes"), updated = Bytes("new program bytes");
        for (const wchar_t* name : { L"OpenTPMUserSetup.exe", L"OpenTPM-Uninstall.exe", L"unins000.exe", L"unins000.dat",
            L"removal-files.txt", L"custom-program.dat" }) WriteNew(root / name, previous);
        const auto longFile = root / L"licenses" / (std::wstring(236 - (root / L"licenses").native().size(), L'L') + L".dat");
        WriteNew(longFile, previous);
        fs::copy_file(realDll, root / L"x64" / L"KeyKeyTSF.dll");
        WriteNew(root / L"x86" / L"KeyKeyTSF.dll", previous);
        UpgradeTestText(L"DisplayVersion", L"1.14"); UpgradeTestText(L"InstallLocation", root.wstring());
        UpgradeTestText(L"DisplayName", L"OpenTPM upgrade test"); UpgradeTestText(L"CustomValue", L"preserve product values");
        const auto registryBefore = UpgradeRegistry();
        const auto originalHash = UpgradeHash(root / L"OpenTPMUserSetup.exe");
        const auto personal = g_upgradeFixtureRoot / L"personal.dat"; WriteNew(personal, Bytes("personal sentinel"));
        const auto external = g_upgradeFixtureRoot / L"external.cin"; WriteNew(external, Bytes("external CIN sentinel"));
        const auto plannedIni = Bytes("[OpenTPM]\r\nVersion=1.14.1\r\nLayout=1\r\nMethods=0\r\nMethodManager=1\r\nAvailableMethods=7\r\n");
        const auto plan = g_upgradeFixtureRoot / L"plan.txt";
        std::string planText;
        const auto add = [&](const std::wstring& name, const std::wstring& hash) {
            planText += fs::path(hash).u8string() + "\t" + fs::path(name).u8string() + "\r\n";
        };
        add(L"installation.ini", CleanupHash(plannedIni));
        add(L"OpenTPMUserSetup.exe", CleanupHash(updated)); add(L"OpenTPM-Uninstall.exe", CleanupHash(updated));
        add(L"x86\\KeyKeyTSF.dll", UpgradeHash(root / L"x86" / L"KeyKeyTSF.dll"));
        add(L"x64\\KeyKeyTSF.dll", UpgradeHash(root / L"x64" / L"KeyKeyTSF.dll"));
        add(L"licenses\\new.txt", CleanupHash(updated));
        WriteNew(plan, Bytes(planText.c_str()));
        const auto target = L"1.14.1";
        Check(CheckUpgrade(root.c_str(), target, plan.c_str()) == 3, "upgrade_reads_original_method_mask");
        Check(UpgradeVersion(L"1.14") < UpgradeVersion(L"1.14.1") && UpgradeVersion(L"1.14.1") == UpgradeVersion(L"1.14.1.0"),
            "upgrade_versions_compare_numeric_components");
        Check(UpgradeTestError([&] { CheckUpgrade(root.c_str(), L"1.14", plan.c_str()); }) == 1638, "upgrade_rejects_equal_version");
        Check(UpgradeTestError([&] { CheckUpgrade(root.c_str(), L"1.2", plan.c_str()); }) == 1638, "upgrade_rejects_downgrade");
        Check(Fails([&] { CheckUpgrade(root.c_str(), L"1.14.bad", plan.c_str()); }), "upgrade_rejects_malformed_version");
        Check(Fails([&] { UpgradeRelative(L"..\\outside"); }), "upgrade_rejects_parent_path");
        Check(Fails([&] { UpgradeRelative(L"file:stream"); }), "upgrade_rejects_alternate_stream");
        UpgradeTestText(L"InstallLocation", fixture.wstring());
        Check(Fails([&] { CheckUpgrade(root.c_str(), target, plan.c_str()); }), "upgrade_rejects_foreign_arp_root");
        UpgradeTestText(L"InstallLocation", root.wstring());
        const auto badPlan = g_upgradeFixtureRoot / L"bad-plan.txt";
        std::string changedCore = planText;
        const auto core = changedCore.find("\tx86\\KeyKeyTSF.dll");
        Require(core >= 64 && core != std::string::npos, "Locate core fixture plan");
        changedCore.replace(core - 64, 64, std::string(64, '0')); WriteNew(badPlan, Bytes(changedCore.c_str()));
        Check(UpgradeTestError([&] { CheckUpgrade(root.c_str(), target, badPlan.c_str()); }) == 50, "upgrade_rejects_changed_engine");
        const HANDLE locked = CreateFileW((root / L"OpenTPMUserSetup.exe").c_str(), GENERIC_READ, 0, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Require(locked != INVALID_HANDLE_VALUE, "Lock upgrade fixture");
        Check(UpgradeTestError([&] { CheckUpgrade(root.c_str(), target, plan.c_str()); }) == 32, "upgrade_rejects_locked_changing_file");
        CloseHandle(locked);
        const std::wstring transaction(32, L'A');
        const auto backup = UpgradeBackup(root, transaction);
        Check(RollbackUpgrade(root.c_str(), transaction) == 0, "upgrade_rollback_without_begin_is_idempotent");
        HMODULE mapped = LoadLibraryW((root / L"x64" / L"KeyKeyTSF.dll").c_str());
        Require(mapped != nullptr, "Load unchanged upgrade engine without registration");
        try {
            Check(CheckUpgrade(root.c_str(), target, plan.c_str()) == 3, "upgrade_allows_mapped_unchanged_engine");
            BeginUpgrade(root.c_str(), transaction, target, plan.c_str());
            const auto longBackup = backup / L"files" / longFile.lexically_relative(root);
            Check(longBackup.native().size() > MAX_PATH && UpgradeHash(longBackup) == CleanupHash(previous),
                "upgrade_backs_up_file_beyond_max_path");
            Check(UpgradeMarker(backup, L"ready") && UpgradeHash(backup / L"files" / L"OpenTPMUserSetup.exe") == originalHash,
                "upgrade_creates_verified_original_backup");
            Check(Fails([&] { CheckUpgrade(root.c_str(), target, plan.c_str()); }), "upgrade_requires_recovery_for_pending_transaction");
            UpgradeTestReplace(root / L"OpenTPMUserSetup.exe", updated);
            UpgradeTestReplace(longFile, updated);
            WriteNew(root / L"licenses" / L"new.txt", updated);
            UpgradeTestText(L"DisplayVersion", target); UpgradeTestText(L"NewValue", L"remove on rollback");
            Check(RollbackUpgrade(root.c_str(), transaction) == 0, "upgrade_restores_original_with_unchanged_engine_mapped");
            Check(UpgradeHash(root / L"OpenTPMUserSetup.exe") == originalHash && ReadBytes(ini, 1024) == originalIni,
                "upgrade_restores_original_program_and_manifest_bytes");
            Check(ReadBytes(longFile, 1024) == previous, "upgrade_restores_file_beyond_max_path");
            Check(!fs::exists(root / L"licenses" / L"new.txt") && !fs::exists(backup), "upgrade_removes_only_new_plan_file_and_backup");
            Check(UpgradeRegistryText(UpgradeRegistry(), L"DisplayVersion") == L"1.14" &&
                UpgradeRegistry().size() == registryBefore.size(), "upgrade_restores_all_original_product_values");
        } catch (...) { FreeLibrary(mapped); throw; }
        FreeLibrary(mapped);
        BeginUpgrade(root.c_str(), transaction, target, plan.c_str());
        UpgradeTestReplace(root / L"OpenTPMUserSetup.exe", updated);
        UpgradeTestReplace(root / L"OpenTPM-Uninstall.exe", updated);
        UpgradeTestReplace(ini, plannedIni);
        Require(WritePrivateProfileStringW(L"OpenTPM", L"Methods", L"3", ini.c_str()), "Preserve upgrade method mask");
        WriteNew(root / L"licenses" / L"new.txt", updated);
        UpgradeTestText(L"DisplayVersion", target);
        const HANDLE cleanupLock = CreateFileW((backup / L"files" / L"unins000.dat").c_str(), GENERIC_READ, FILE_SHARE_READ,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Require(cleanupLock != INVALID_HANDLE_VALUE, "Lock committed backup cleanup");
        Check(CommitUpgrade(root.c_str(), transaction) == 4104 && UpgradeMarker(backup, L"committed"),
            "upgrade_marks_commit_before_cleanup_failure");
        Check(RollbackUpgrade(root.c_str(), transaction) == 4104 && ReadBytes(root / L"OpenTPMUserSetup.exe", 128) == updated,
            "upgrade_never_reverts_committed_program");
        CloseHandle(cleanupLock);
        Check(CommitUpgrade(root.c_str(), transaction) == 0 && !fs::exists(backup), "upgrade_commit_retries_only_backup_cleanup");
        Check(UpgradeIni(root, L"Methods") == L"3" && UpgradeIni(root, L"Version") == target, "upgrade_retains_method_selection_at_commit");
        Check(ReadBytes(personal, 128) == Bytes("personal sentinel") && ReadBytes(external, 128) == Bytes("external CIN sentinel"),
            "upgrade_never_changes_personal_or_external_data");
        Check(ReadBytes(root / L"custom-program.dat", 128) == previous, "upgrade_preserves_unknown_existing_program_file");
        g_upgradeFixtureRoot.clear();
    }
}
