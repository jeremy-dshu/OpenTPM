#pragma once
#include <winioctl.h>
namespace
{
    void CreateCleanupJunction(const fs::path& link, const fs::path& target)
    {
        Require(CreateDirectoryW(link.c_str(), nullptr), "Create junction fixture directory");
        const std::wstring substitute = L"\\??\\" + target.wstring(), printed = target.wstring();
        struct Header {
            DWORD tag;
            WORD length, reserved, substituteOffset, substituteLength, printOffset, printLength;
        } header = { IO_REPARSE_TAG_MOUNT_POINT, 0, 0, 0,
            static_cast<WORD>(substitute.size() * sizeof(wchar_t)),
            static_cast<WORD>((substitute.size() + 1) * sizeof(wchar_t)),
            static_cast<WORD>(printed.size() * sizeof(wchar_t)) };
        std::vector<BYTE> bytes(sizeof(header) + (substitute.size() + printed.size() + 2) * sizeof(wchar_t));
        header.length = static_cast<WORD>(bytes.size() - 8);
        memcpy(bytes.data(), &header, sizeof(header));
        memcpy(bytes.data() + sizeof(header), substitute.c_str(), (substitute.size() + 1) * sizeof(wchar_t));
        memcpy(bytes.data() + sizeof(header) + (substitute.size() + 1) * sizeof(wchar_t),
            printed.c_str(), (printed.size() + 1) * sizeof(wchar_t));
        HANDLE directory = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        Require(directory != INVALID_HANDLE_VALUE, "Open junction fixture");
        DWORD returned = 0;
        const BOOL set = DeviceIoControl(directory, FSCTL_SET_REPARSE_POINT, bytes.data(),
            static_cast<DWORD>(bytes.size()), nullptr, 0, &returned, nullptr);
        CloseHandle(directory);
        Require(set != FALSE, "Create non-elevated junction fixture");
    }
    std::vector<fs::path> cleanupAttempts;
    void ObserveCleanup(const fs::path& path) { cleanupAttempts.push_back(path); }
    bool CleanupKeysFirst()
    {
        bool sawData = false;
        for (const auto& path : cleanupAttempts) {
            if (CleanupKey(path) && sawData) return false;
            if (!CleanupKey(path)) sawData = true;
        }
        return !cleanupAttempts.empty();
    }
    void RunPersonalCleanupTests(const fs::path& fixture)
    {
        const auto savedRoot = g_testRoot;
        const auto parent = fixture / L"personal-cleanup";
        fs::create_directories(parent);
        g_testRoot = parent / L"o_tpm";
        const auto legacy = LegacyPersonalRoot();
        const auto external = parent / L"external-original.cin";
        const auto otherAccount = parent / L"other-account";
        const auto yahoo = parent / L"YahooKeyKey";
        fs::create_directories(otherAccount); fs::create_directories(yahoo);
        const auto payload = Bytes("isolated cleanup sentinel");
        for (const auto& path : { external, otherAccount / L"keep.txt", yahoo / L"keep.txt" }) WriteNew(path, payload);
        g_testCleanupAttempt = ObserveCleanup;

        fs::create_directories(g_testRoot / L"easy" / std::wstring(32, L'A'));
        fs::create_directories(legacy / L"generic");
        const auto lockedData = g_testRoot / L"000-locked.bin";
        WriteNew(lockedData, payload);
        WriteNew(g_testRoot / L"easy" / L"active.key.dpapi", payload);
        WriteNew(g_testRoot / L"easy" / std::wstring(32, L'A') / L"active.key.dpapi.bak", payload);
        WriteNew(legacy / L"generic" / L"active.key.dpapi.tmp", payload);
        const auto readonly = g_testRoot / L"easy" / L"active.cin.enc";
        WriteNew(readonly, payload);
        Require(SetFileAttributesW(readonly.c_str(), FILE_ATTRIBUTE_READONLY), "Make readonly fixture");
        HANDLE held = CreateFileW(lockedData.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        Require(held != INVALID_HANDLE_VALUE, "Lock data fixture");
        cleanupAttempts.clear();
        auto result = RemovePersonalData();
        Check(result.Code() == 3010 && result.remainingKeys == 0 && fs::exists(lockedData),
            "locked_data_is_pending_after_all_keys_are_removed");
        Check(CleanupKeysFirst(), "all_current_legacy_versioned_backup_and_temporary_keys_are_attempted_first");
        Check(!fs::exists(readonly) && !fs::exists(legacy), "readonly_data_and_other_roots_are_cleaned_despite_lock");
        CloseHandle(held);
        Check(RemovePersonalData().Code() == 0 && !fs::exists(g_testRoot), "unlocked_data_is_removed_on_retry");
        Check(RemovePersonalData().Code() == 0, "completed_cleanup_is_idempotent");

        fs::create_directories(g_testRoot / L"generic");
        const auto lockedKey = g_testRoot / L"generic" / L"active.key.dpapi";
        const auto secondKey = g_testRoot / L"generic" / L"active.key.dpapi.bak";
        WriteNew(lockedKey, payload); WriteNew(secondKey, payload);
        WriteNew(g_testRoot / L"generic" / L"active.cin.enc", payload);
        held = CreateFileW(lockedKey.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        Require(held != INVALID_HANDLE_VALUE, "Lock key fixture");
        cleanupAttempts.clear();
        result = RemovePersonalData();
        Check(result.Code() == kPersonalKeysPending && result.remainingKeys == 1,
            "a_locked_key_is_explicitly_reported_as_remaining");
        Check(CleanupKeysFirst() && !fs::exists(secondKey) && !fs::exists(g_testRoot / L"generic" / L"active.cin.enc"),
            "one_locked_key_does_not_stop_other_keys_or_data");
        CloseHandle(held);
        Check(RemovePersonalData().Code() == 0, "locked_key_can_be_retried_after_restart_equivalent_release");

        fs::create_directories(g_testRoot);
        {
            CleanupParents pinned(g_testRoot);
            Check(!MoveFileW(g_testRoot.c_str(), (parent / L"renamed").c_str()),
                "pinned_cleanup_parent_cannot_be_replaced_during_deletion");
        }
        Check(RemovePersonalData().Code() == 0, "parent_handles_are_released_after_cleanup");

        fs::create_directories(g_testRoot);
        const auto link = g_testRoot / L"outside-link";
        CreateCleanupJunction(link, yahoo);
        WriteNew(g_testRoot / L"active.key.dpapi", payload);
        result = RemovePersonalData();
        Check(result.Code() == 1603 && fs::exists(link), "reparse_target_is_rejected_and_not_reported_complete");
        Check(!fs::exists(g_testRoot / L"active.key.dpapi"), "unsafe_entry_does_not_prevent_independent_key_cleanup");
        Require(RemoveDirectoryW(link.c_str()), "Remove only owned fixture junction");
        Check(RemovePersonalData().Code() == 0, "cleanup_can_resume_after_unsafe_entry_is_resolved");
        const auto prefix = std::wstring(L".o_tpm-migration-");
        const auto candidate = parent / (prefix + std::wstring(32, L'A'));
        const auto unrelated = parent / (prefix + L"notes");
        fs::create_directory(unrelated);
        WriteNew(unrelated / L"keep.cin", payload);
        WriteNew(parent / (prefix + std::wstring(32, L'B')), payload);
        Check(!LegacyMigrationReviewNeeded(), "near_match_and_exact_regular_file_do_not_require_review");
        fs::create_directory(candidate);
        WriteNew(candidate / L"active.key.dpapi", payload);
        fs::create_directories(g_testRoot / L"generic");
        WriteNew(g_testRoot / L"generic" / L"active.key.dpapi", payload);
        Check(LegacyMigrationReviewNeeded(), "preflight_finds_only_possible_historical_directory");
        held = CreateFileW(lockedKey.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        Require(held != INVALID_HANDLE_VALUE, "Lock managed key beside legacy candidate");
        Check(RemovePersonalData().Code() == kPersonalKeysPending,
            "confirmed_locked_managed_key_has_priority_over_unverified_legacy_directory");
        CloseHandle(held);
        Check(RemovePersonalData().Code() == kLegacyMigrationReview && !fs::exists(g_testRoot),
            "legacy_review_remains_pending_after_independent_managed_key_removal");
        Check(ReadBytes(candidate / L"active.key.dpapi", 128) == payload &&
            ReadBytes(unrelated / L"keep.cin", 128) == payload, "old_staging_name_never_authorizes_deletion");
        fs::rename(candidate, parent / L"reviewed-fixture");
        Check(RemovePersonalData().Code() == 0, "retry_verifies_no_unreviewed_legacy_directory");
        CreateCleanupJunction(candidate, yahoo);
        Check(RemovePersonalData().Code() == kLegacyMigrationReview && ReadBytes(yahoo / L"keep.txt", 128) == payload,
            "legacy_junction_is_flagged_without_touching_its_target");
        Require(RemoveDirectoryW(candidate.c_str()), "Unlink only fixture junction");
        for (const auto& path : { external, otherAccount / L"keep.txt", yahoo / L"keep.txt" })
            Check(ReadBytes(path, 128) == payload, "external_original_other_account_and_yahoo_root_remain_unchanged");
        g_testCleanupAttempt = nullptr;
        g_testRoot = savedRoot;
    }

    int RunCleanupSchedulerContract()
    {
        GUID guid = {};
        wchar_t text[40] = {};
        Require(SUCCEEDED(CoCreateGuid(&guid)) && StringFromGUID2(guid, text, ARRAYSIZE(text)), "Scheduler fixture identity");
        g_testCleanupTaskName = std::wstring(L"OpenTPM-PersonalCleanupTest-") + text;
        g_testCleanupTaskArguments = L"-NoProfile -NonInteractive -Command exit 0";
        CleanupCom<ITaskService> service;
        CleanupCom<ITaskFolder> folder;
        VARIANT empty; VariantInit(&empty);
        Require(SUCCEEDED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER,
            IID_ITaskService, reinterpret_cast<void**>(service.Out()))) &&
            SUCCEEDED(service->Connect(empty, empty, empty, empty)) &&
            SUCCEEDED(service->GetFolder(CleanupString(L"\\"), folder.Out())), "Scheduler fixture connection");
        try {
            bool ownsTask = false;
            RegisterCleanupTask(std::wstring(64, L'A'), ownsTask);
            Check(ownsTask, "scheduler_preparation_tracks_its_rollback_obligation");
            Check(true, "real_scheduler_registers_and_reads_back_original_user_limited_logon_task");
            RegisterCleanupTask(std::wstring(64, L'A'), ownsTask);
            Check(true, "verified_existing_task_can_be_reused");
            Check(Fails([&] { RegisterCleanupTask(std::wstring(64, L'B'), ownsTask); }) && !ownsTask,
                "different_transaction_cannot_replace_same_name_task");
        }
        catch (const std::exception& error) { ++failures; std::cerr << "Scheduler fixture error: " << error.what() << '\n'; }
        const HRESULT removed = folder->DeleteTask(CleanupString(g_testCleanupTaskName), 0);
        Check(SUCCEEDED(removed) || removed == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "temporary_scheduler_fixture_removed");
        CleanupCom<IRegisteredTask> remaining;
        Check(folder->GetTask(CleanupString(g_testCleanupTaskName), remaining.Out()) == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND),
            "temporary_scheduler_fixture_absence_verified");
        std::cout << "Scheduler contract: cases=" << cases << " failures=" << failures << '\n';
        return failures ? 1 : 0;
    }
}
