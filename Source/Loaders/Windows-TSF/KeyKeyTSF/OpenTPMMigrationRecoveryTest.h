#pragma once

namespace
{
    constexpr DWORD kInterruptedMigration = 73;

    int CrashMigrationChild(const wchar_t* identifier, bool published)
    {
        // The child accepts only the parent test's GUID, never a caller-supplied data path.
        GUID guid = {};
        wchar_t canonical[40] = {}, temp[MAX_PATH] = {};
        if (wcslen(identifier) != 38 || identifier[0] != L'{' ||
            FAILED(CLSIDFromString(identifier, &guid)) ||
            !StringFromGUID2(guid, canonical, ARRAYSIZE(canonical)) ||
            _wcsicmp(identifier, canonical) || !GetTempPathW(ARRAYSIZE(temp), temp)) return 1;
        const fs::path fixture = fs::path(temp) / (std::wstring(L"OpenTPM-SetupTest-") + canonical);
        const auto hive = std::wstring(L"Software\\OpenTPM\\SetupTests\\") + canonical;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, hive.c_str(), 0, KEY_ALL_ACCESS, &g_testHive) != ERROR_SUCCESS)
            return 1;
        int result = 1;
        try {
            g_testRoot = fixture / L"mg" / L"o_tpm";
            CinTableStorage::SetTestManagedDirectory(g_testRoot.wstring());
            Require(InstallLayout::SafeDirectory(LegacyPersonalRoot()), "Missing isolated migration source");
            auto stop = []() {
                Require(Fails([] { ConfigurationLock competing(LegacyPersonalRoot() / L"easy" / L"active"); }),
                    "Dictionary writer lock was released before publication finished");
                TerminateProcess(GetCurrentProcess(), kInterruptedMigration);
            };
            if (published) g_testMigrationAfterPublish = stop;
            else g_testMigrationBeforePublish = stop;
            MigratePersonalData(std::wstring(32, L'A'));
            result = 2; // The crash point was never reached.
        }
        catch (const std::exception& error) { std::cerr << error.what() << '\n'; }
        RegCloseKey(g_testHive);
        return result;
    }

    void InterruptMigration(const wchar_t* identifier, bool published)
    {
        wchar_t executable[32768] = {};
        const DWORD length = GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable));
        Require(length > 0 && length < ARRAYSIZE(executable), "Locate migration test executable");
        std::wstring command = L"\"" + std::wstring(executable) + L"\" " +
            (published ? L"--crash-published " : L"--crash-migration ") + identifier;
        STARTUPINFOW start = { sizeof(start) };
        PROCESS_INFORMATION child = {};
        Require(CreateProcessW(executable, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
            nullptr, nullptr, &start, &child) != FALSE, "Start isolated migration child");
        CloseHandle(child.hThread);
        const DWORD wait = WaitForSingleObject(child.hProcess, 30000);
        if (wait != WAIT_OBJECT_0) {
            TerminateProcess(child.hProcess, 1);
            WaitForSingleObject(child.hProcess, 5000);
        }
        DWORD code = 0;
        const BOOL exited = GetExitCodeProcess(child.hProcess, &code);
        CloseHandle(child.hProcess);
        Require(wait == WAIT_OBJECT_0 && exited && code == kInterruptedMigration,
            "Migration child did not terminate at the requested publication boundary");
    }

    void RunInterruptedMigrationTests(const fs::path& fixture, const wchar_t* identifier,
        const fs::path& source, const std::vector<BYTE>& original)
    {
        const auto firstCase = cases, firstFailure = failures;
        const auto parent = fixture / L"mg";
        fs::create_directory(parent);
        g_testRoot = parent / L"o_tpm";
        const auto legacy = LegacyPersonalRoot(), work = legacy / L".otpm-mig";
        const auto key = fs::path(L"easy") / L"active.key.dpapi";
        const auto table = fs::path(L"easy") / L"active.cin.enc";
        const auto stagedKey = work / L"d" / key, stagedTable = work / L"d" / table;
        const std::wstring retry(32, L'B');
        unsigned stoppedChildren = 0;
        auto crash = [&](bool published = false) {
            Require(InstallLayout::EnsurePersonalDirectories(legacy), "Create isolated legacy root");
            CinTableStorage::SetTestManagedDirectory(legacy.wstring());
            Require(CinTableStorage::ImportTable(InputMethod::Easy, L"", source.c_str()), "Import isolated legacy CIN");
            CinTableStorage::SetTestManagedDirectory(g_testRoot.wstring());
            InterruptMigration(identifier, published);
            ++stoppedChildren;
            if (published) {
                Check(Missing(work / L"d") && ReadBytes(g_testRoot / key, 65536) == ReadBytes(legacy / key, 65536) &&
                    ReadBytes(g_testRoot / table, 1048576) == ReadBytes(legacy / table, 1048576),
                    "abrupt_exit_after_actual_publish_leaves_encrypted_pair_in_finished_root");
            } else {
                Check(Missing(g_testRoot) && ReadBytes(stagedKey, 65536) == ReadBytes(legacy / key, 65536) &&
                    ReadBytes(stagedTable, 1048576) == ReadBytes(legacy / table, 1048576),
                    "abrupt_exit_leaves_verified_encrypted_pair_only_in_unpublished_work_tree_and_legacy_source");
            }
            Check(!Missing(MigrationOwnerPath(work)), "real_interrupted_copy_has_durable_ownership_evidence");
        };
        auto hold = [](const fs::path& path) {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            Require(file != INVALID_HANDLE_VALUE, "Hold isolated migration copy");
            return file;
        };

        crash();
        HANDLE locked = hold(stagedTable);
        const bool rejected = Fails([&] { MigratePersonalData(retry); });
        CloseHandle(locked);
        Check(rejected && Missing(g_testRoot) && !Missing(stagedTable) && Missing(stagedKey) &&
            !Missing(MigrationOwnerPath(work)), "retry_removes_staged_key_and_retains_ownership_when_table_is_locked");
        Prepare(retry, 1, L"-", false, true);
        std::wstring text;
        Check(Missing(work) && !Missing(legacy / key) && CinTableStorage::ReadManagedTable(InputMethod::Easy, L"", &text),
            "new_install_transaction_recovers_abrupt_exit_and_publishes_a_readable_dictionary");
        Rollback(retry);
        Check(RemovePersonalData().Code() == 0, "clear_first_isolated_migration");

        crash();
        // Simulate another tree at the reserved name carrying the old marker.
        const auto marker = MigrationOwnerPath(work).filename();
        const auto parked = legacy / L"parked";
        Require(MoveFileW(work.c_str(), parked.c_str()), "Park isolated work tree");
        Require(CreatePrivateSetupDirectory(work, CleanupSid()), "Create private directory with a different identity");
        fs::copy_file(parked / marker, work / marker);
        WriteNew(work / L"outside.cin", original);
        Check(Fails([&] { MigratePersonalData(retry); }) && ReadBytes(work / L"outside.cin", 1024) == original &&
            !Missing(parked / L"d" / key), "copied_marker_cannot_authorize_deletion_of_another_directory");
        RemoveFile(work / L"outside.cin");
        RemoveFile(work / marker);
        Require(RemoveDirectoryW(work.c_str()) && MoveFileW(parked.c_str(), work.c_str()),
            "Restore original interrupted fixture");
        fs::create_directory(g_testRoot);
        WriteNew(g_testRoot / L"keep.txt", Bytes("new root"));
        MigratePersonalData(retry);
        Check(Missing(work) && !Missing(legacy / key) && ReadBytes(g_testRoot / L"keep.txt", 32) == Bytes("new root") &&
            Missing(g_testRoot / key), "existing_current_root_preserved_while_abandoned_work_is_recovered");
        Check(RemovePersonalData().Code() == 0, "clear_second_isolated_migration");

        crash();
        locked = hold(stagedKey);
        const auto pending = RemovePersonalData();
        CloseHandle(locked);
        Check(pending.Code() == kPersonalKeysPending && pending.remainingKeys == 1 && !Missing(stagedKey) &&
            Missing(stagedTable) && Missing(legacy / key), "uninstall_reports_locked_staged_key_and_cleans_other_copies");
        Check(RemovePersonalData().Code() == 0 && Missing(legacy) && Missing(g_testRoot),
            "uninstall_retry_removes_final_staged_key_and_work_tree");

        crash(true);
        WriteNew(g_testRoot / L"keep.txt", Bytes("post publication"));
        Prepare(retry, 1, L"-", false, true);
        Check(Missing(work) && ReadBytes(g_testRoot / L"keep.txt", 32) == Bytes("post publication") &&
            ReadBytes(g_testRoot / key, 65536) == ReadBytes(legacy / key, 65536) &&
            CinTableStorage::ReadManagedTable(InputMethod::Easy, L"", &text),
            "install_retry_after_published_crash_keeps_final_dictionary_and_user_changes");
        Rollback(retry);
        Check(RemovePersonalData().Code() == 0, "clear_post_publication_migration");

        crash();
        locked = hold(stagedKey);
        Check(Fails([&] { Rollback(std::wstring(32, L'A')); }) && !Missing(stagedKey) &&
            !Missing(MigrationOwnerPath(work)), "setup_rollback_reports_locked_migration_before_the_setup_journal_exists");
        CloseHandle(locked);
        Rollback(std::wstring(32, L'A'));
        Check(Missing(work) && Missing(g_testRoot) && !Missing(legacy / key) && !Missing(legacy / table),
            "setup_rollback_cleans_abandoned_migration_and_preserves_legacy_sources");
        Check(RemovePersonalData().Code() == 0, "clear_interrupted_rollback_fixture");

        Require(InstallLayout::EnsurePersonalDirectories(legacy), "Create empty-work fixture");
        fs::create_directory(work);
        Check(Fails([&] { MigratePersonalData(retry); }) && fs::is_empty(work) && Missing(g_testRoot),
            "an_unrecognized_empty_directory_is_preserved_on_migration_retry");
        Require(RemoveDirectoryW(work.c_str()), "Clear unrecognized empty fixture");
        Require(CreatePrivateSetupDirectory(work, CleanupSid()), "Create private pre-marker fixture");
        MigratePersonalData(retry);
        Check(Missing(work) && !Missing(g_testRoot), "restart_recovers_private_empty_work_before_marker_creation");
        Check(RemovePersonalData().Code() == 0, "clear_pre_marker_migration");

        Require(InstallLayout::EnsurePersonalDirectories(legacy), "Create deep isolated legacy tree");
        auto deepest = legacy / L"user";
        for (unsigned i = 0; i < 61; ++i) {
            deepest /= L"x";
            fs::create_directory(deepest);
        }
        WriteNew(deepest / L"x", Bytes("depth sentinel"));
        Check(Fails([&] { MigratePersonalData(retry); }) && Missing(work) && Missing(g_testRoot) &&
            ReadBytes(deepest / L"x", 32) == Bytes("depth sentinel"),
            "tree_beyond_staging_recovery_depth_is_rejected_without_unrecoverable_staged_copies");
        Check(RemovePersonalData().Code() == 0, "clear_deep_original_tree_within_normal_cleanup_limit");
        Check(ReadBytes(source, 1024) == original, "external_source_survives_crashes_recovery_and_explicit_removal");
        std::cout << "Interrupted migration: cases=" << cases - firstCase << " failures=" << failures - firstFailure
            << " terminated_children=" << stoppedChildren << '\n';
    }
}
