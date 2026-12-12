#ifndef OPENTPM_USER_SETUP_TEST
#error User setup tests require isolated storage and registry.
#endif
#include "OpenTPMUserSetup.cpp"
#include <iostream>

namespace
{
    unsigned cases = 0, failures = 0, skipped = 0;
    void Check(bool condition, const char* label)
    {
        ++cases;
        if (!condition) { ++failures; std::cerr << "FAILED " << label << '\n'; }
    }
    template<class Action> bool Fails(Action action)
    {
        try { action(); return false; } catch (const std::exception&) { return true; }
    }
    std::vector<BYTE> Bytes(const char* text)
    {
        return { reinterpret_cast<const BYTE*>(text), reinterpret_cast<const BYTE*>(text) + strlen(text) };
    }
    unsigned userRemovalCalls = 0;
    DWORD userRemovalResult = 0;
    DWORD MockUserRemoval(const std::wstring& script)
    {
        ++userRemovalCalls;
        Check(script.find(L"Set-WinUserLanguageList") != std::wstring::npos,
            "user_removal_uses_official_user_language_list");
        return userRemovalResult;
    }
    std::wstring UserRemovalFixture(const std::wstring& tips, const std::wstring& mode,
        const std::wstring& suffix = L"")
    {
        return L"$ErrorActionPreference='Stop'; $script:setCalls=0; $script:mode='" + mode +
            L"'; $script:stored=@(@{LanguageTag='zh-Hant-TW';Tips=@(" + tips + LR"PS()},
 @{LanguageTag='en-US';Tips=@('0409:00000409')})
function Get-WinUserLanguageList {
 $copy=New-Object 'System.Collections.Generic.List[object]'
 foreach($row in $script:stored) {
  $tips=New-Object 'System.Collections.Generic.List[string]'
  foreach($tip in $row.Tips) { [void]$tips.Add([string]$tip) }
  [void]$copy.Add([pscustomobject]@{LanguageTag=$row.LanguageTag;InputMethodTips=$tips;Handwriting=$true;Script='preserve-script'})
 }
 return ,$copy
}
function Set-WinUserLanguageList {
 param($LanguageList,[switch]$Force)
 ++$script:setCalls
 foreach($row in $LanguageList) {
  if(-not $row.Handwriting -or $row.Script -cne 'preserve-script') { throw 'Other language properties changed.' }
 }
 if($script:mode -eq 'throw') { throw 'Injected setter failure.' }
 if($script:mode -eq 'ignore') { return }
 $script:stored=@(foreach($row in $LanguageList) {
  @{LanguageTag=$row.LanguageTag;Tips=@($row.InputMethodTips)}
 })
 if($script:mode -eq 'drop-other') { $script:stored[1].Tips=@() }
 if($script:mode -eq 'reorder-language') { [array]::Reverse($script:stored) }
 if($script:mode -eq 'fallback') { $script:stored[0].Tips=@('0404:00000404') }
}
if((Get-Command Get-WinUserLanguageList).CommandType -ne 'Function' -or
 (Get-Command Set-WinUserLanguageList).CommandType -ne 'Function') { throw 'Mocks not installed.' }
& {
)PS" + UserInputRemovalScript() + L"\n}\n" + suffix;
    }
    void RunUserInputRemovalTests(const fs::path& fixture)
    {
        const std::wstring managed = L"0404:{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}{F0CB6B4B-F0B7-4B49-A44C-6DE1C41FE28E}";
        const std::wstring foreign = L"0404:{DB1FCE5D-29A1-40C7-9378-B0BD45E00FD9}{F0CB6B4B-F0B7-4B49-A44C-6DE1C41FE28E}";
        const std::wstring unknownProfile = L"0404:{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}{00000000-0000-0000-0000-000000000000}";
        std::wstring lower = managed;
        for (auto& character : lower) if (character >= L'A' && character <= L'F') character += L'a' - L'A';
        const fs::path personal = g_testRoot;
        const fs::path sentinel = fixture / L"uninstall-personal-sentinel.txt";
        WriteNew(sentinel, Bytes("preserve personal contents"));
        g_testUserInputRemoval = MockUserRemoval;
        userRemovalCalls = 0;
        userRemovalResult = 1603;
        Check(Fails([&] { RemoveUserInput(); }) && userRemovalCalls == 1,
            "failed_user_cleanup_is_not_reported_complete");
        userRemovalResult = 0;
        Check(!Fails([&] { RemoveUserInput(); }) && userRemovalCalls == 2,
            "verified_user_cleanup_is_reported_complete");
        Check(g_testRoot == personal && ReadBytes(sentinel, 128) == Bytes("preserve personal contents"),
            "input_list_cleanup_preserves_personal_data");
        g_testUserInputRemoval = nullptr;
        Check(Fails([&] { RemoveUserInput(); }), "test_build_cannot_run_real_user_cleanup");
        const std::wstring mixed = L"'" + foreign + L"','" + lower + L"','" + unknownProfile + L"'";
        Check(RunRemovalPowerShell(UserRemovalFixture(mixed, L"ok",
            L"if($script:setCalls -ne 1){throw 'Setter call count.'}")) == 0,
            "same_cleanup_script_removes_only_fixed_tips_with_other_languages_preserved");
        const std::wstring allProfiles = L"'" + foreign + L"','" + managed +
            L"','0404:{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}{142E226E-7318-479C-8734-DA43C2929532}'," +
            L"'0404:{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}{F5BE1DD9-25A9-46AD-99FD-2CFABAE98DC2}'";
        Check(RunRemovalPowerShell(UserRemovalFixture(allProfiles, L"ok")) == 0,
            "cleanup_removes_all_three_formal_profiles_and_preserves_language_properties");
        Check(RunRemovalPowerShell(UserRemovalFixture(L"'" + foreign + L"'", L"ok",
            L"if($script:setCalls -ne 0){throw 'No-op setter called.'}")) == 0,
            "already_removed_profile_does_not_rewrite_user_languages");
        Check(RunRemovalPowerShell(UserRemovalFixture(mixed, L"ok",
            L"& {" + UserInputRemovalScript() + L"};if($script:setCalls -ne 1){throw 'Repeated cleanup rewrote languages.'}")) == 0,
            "user_input_cleanup_can_be_retried_without_rewriting_other_methods");
        Check(RunRemovalPowerShell(UserRemovalFixture(L"'" + managed + L"'", L"fallback")) == 0,
            "windows_fallback_is_allowed_when_last_input_in_language_is_removed");
        for (const auto* mode : { L"throw", L"ignore", L"drop-other", L"reorder-language" })
            Check(RunRemovalPowerShell(UserRemovalFixture(mixed, mode)) != 0,
                "setter_failure_stale_readback_and_unrelated_changes_are_rejected");
    }
    void RunPendingRemovalTests()
    {
        const fs::path root = L"C:\\Program Files\\o_tpm";
        const std::wstring child = L"\\??\\C:\\Program Files\\o_tpm\\x64\\KeyKeyTSF.dll";
        Check(!HasPendingRemoval(root, {}), "empty_reboot_queue_has_no_pending_removal");
        Check(HasPendingRemoval(root, { child, L"" }), "queued_child_delete_requires_restart");
        Check(HasPendingRemoval(root, { L"*1" + child, L"" }),
            "marked_native_queued_delete_requires_restart");
        Check(HasPendingRemoval(root / L"x64" / L"KeyKeyTSF.dll", { L"*1" + child, L"" }, true),
            "marked_native_queued_delete_matches_exact_managed_file");
        Check(!HasPendingRemoval(root, { L"*1" + child, L"\\??\\C:\\replacement.dll" }),
            "marked_native_rename_is_not_a_delete");
        Check(!HasPendingRemoval(root, { L"*1\\??\\C:\\Program Files\\o_tpm-other\\file.dll", L"" }),
            "marked_native_path_preserves_installation_boundary");
        Check(!HasPendingRemoval(root, { L"*1C:\\Program Files\\o_tpm\\file.dll", L"" }) &&
            !HasPendingRemoval(root, { L"arbitrary*1" + child, L"" }) &&
            !HasPendingRemoval(root, { L"*9" + child, L"" }),
            "only_the_observed_native_marker_is_recognized");
        Check(HasPendingRemoval(root, { L"\\??\\C:\\Program Files\\o_tpm", L"" }),
            "queued_install_root_delete_requires_restart");
        Check(HasPendingRemoval(root, { L"\\??\\c:\\PROGRAM FILES\\O_TPM\\x64\\KeyKeyTSF.dll", L"" }),
            "pending_removal_path_comparison_is_case_insensitive");
        Check(HasPendingRemoval(root, { L"C:\\Program Files\\o_tpm\\x86\\KeyKeyTSF.dll", L"" }),
            "pending_removal_accepts_plain_dos_path");
        Check(!HasPendingRemoval(root, { L"\\??\\C:\\Program Files\\o_tpm-other\\KeyKeyTSF.dll", L"" }),
            "pending_removal_rejects_sibling_prefix");
        Check(!HasPendingRemoval(root, { L"\\??\\C:\\Program Files\\another-app\\file.dll", L"" }),
            "unrelated_queued_delete_does_not_require_our_restart");
        Check(!HasPendingRemoval(root, { child, L"\\??\\C:\\Program Files\\o_tpm\\replacement.dll" }),
            "queued_rename_is_not_a_pending_delete");
        Check(HasPendingRemoval(root, { L"\\??\\C:\\Program Files\\another-app\\file.dll", L"", child, L"" }),
            "pending_removal_scans_past_unrelated_operations");
        Check(Fails([&] { HasPendingRemoval(root, { child }); }), "odd_reboot_queue_is_rejected");
        Check(Fails([&] { HasPendingRemoval(root, { child, L"", L"orphan" }); }),
            "malformed_queue_is_rejected_even_after_matching_delete");
    }
    void RunRemainingRemovalTests(const fs::path& fixture)
    {
        const fs::path root = fixture / L"removal-status";
        fs::create_directories(root / L"x64");
        const std::vector<std::wstring> files = { L"OpenTPM-Uninstall.exe", L"x64\\KeyKeyTSF.dll" };
        for (const auto& name : files) WriteNew(root / name, Bytes("managed program file"));
        const std::wstring wrapper = std::wstring(L"\\??\\") + (root / files[0]).wstring();
        const std::wstring dll = std::wstring(L"\\??\\") + (root / files[1]).wstring();
        Check(Fails([&] { VerifyRemainingRemovalFiles(root, files, { wrapper, L"" }); }),
            "queued_wrapper_does_not_hide_unqueued_remaining_dll");
        Check(VerifyRemainingRemovalFiles(root, files, { wrapper, L"", dll, L"" }),
            "all_remaining_managed_files_require_exact_queued_deletes");
        Check(VerifyRemainingRemovalFiles(root, files, { L"*1" + wrapper, L"", L"*1" + dll, L"" }),
            "observed_windows_marked_queue_covers_all_remaining_files");
        Check(Fails([&] { VerifyRemainingRemovalFiles(root, files, { L"*1" + wrapper, L"" }); }),
            "marked_wrapper_queue_cannot_hide_an_unqueued_dll");
        const fs::path sibling(root.wstring() + L"-other");
        Check(Fails([&] { VerifyRemainingRemovalFiles(root, files, {
            std::wstring(L"\\??\\") + (sibling / files[0]).wstring(), L"",
            std::wstring(L"\\??\\") + (sibling / files[1]).wstring(), L"" }); }),
            "sibling_installation_queue_does_not_cover_remaining_files");
        Check(Fails([&] { VerifyRemainingRemovalFiles(root, { L"..\\outside.exe" }, {}); }) &&
            Fails([&] { VerifyRemainingRemovalFiles(root, { L"\\outside.exe" }, {}); }),
            "managed_removal_list_rejects_parent_traversal_and_rooted_paths");
        for (const auto& name : files) RemoveFile(root / name);
        Check(!VerifyRemainingRemovalFiles(root, files, {}),
            "fully_removed_files_without_queued_operations_need_no_restart");
    }

    void RunReinstallTests(const fs::path& fixture)
    {
        const fs::path root = fixture / L"reinstall";
        const auto plain = [](const fs::path& dir) { Require(InstallLayout::SafeDirectory(dir), "Unsafe fixture directory"); };
        const std::vector<std::wstring> none;
        fs::path item;
        Check(FreshInstallStatus(root, none, item, plain) == 0, "absent_install_root_accepted");
        fs::create_directory(root);
        Check(FreshInstallStatus(root, none, item, plain) == 0, "empty_install_root_reusable");
        Check(RemainingProgramItem(root, &none, plain) == L".", "unremoved_root_reported");
        std::vector<std::wstring> queued;
        for (const auto* dir : { L"x86", L"x64", L"effect", L"licenses", L"cnscj", L"easy", L"easy\\upstream", L"easy\\LICENSES" }) {
            fs::create_directory(root / dir);
            queued.insert(queued.end(), { (root / dir).wstring(), L"" });
        }
        Check(FreshInstallStatus(root, none, item, plain) == 0 && item.empty(), "all_six_legacy_directories_reusable");
        Check(!RemainingProgramItem(root, &none, plain).empty(), "unscheduled_empty_subdirectories_reported");
        queued.insert(queued.end(), { root.wstring(), L"" });
        Check(RemainingProgramItem(root, &queued, plain).empty(), "all_remaining_directories_queued");
        Check(FreshInstallStatus(root, queued, item, plain) == 3010, "pending_empty_directory_delete_blocks_reinstall");
        Check(FreshInstallStatus(root, { (fixture / L"temp.dll").wstring(), L"!\\??\\" + (root / L"x64\\KeyKeyTSF.dll").wstring() },
            item, plain) == 3010, "pending_replacement_blocks_reinstall");
        Check(FreshInstallStatus(root, { root.wstring() + L"-other", L"" }, item, plain) == 0, "unrelated_queue_does_not_block");
        const fs::path sentinel = root / L"easy" / L"保留.cin";
        WriteNew(sentinel, Bytes("keep"));
        Check(FreshInstallStatus(root, none, item, plain) == 145 && item == L"easy\\保留.cin", "names_existing_file_on_reinstall");
        Check(RemainingProgramItem(root, &queued, plain) == L"easy\\保留.cin" &&
            ReadBytes(sentinel, 30) == Bytes("keep"), "foreign_file_survives_and_is_reported_even_with_pending_delete");
        RemoveFile(sentinel);
        fs::create_directory(root / L"other");
        Check(FreshInstallStatus(root, none, item, plain) == 145 && item == L"other", "unrecognized_directory_preserved");
        fs::remove(root / L"other");
        const fs::path link = root / L"effect";
        fs::remove(link);
        if (CreateSymbolicLinkW(link.c_str(), fixture.c_str(), SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
            Check(FreshInstallStatus(root, none, item, plain) == 145 && item == L"effect", "never_follow_link_at_known_directory");
            Require(RemoveDirectoryW(link.c_str()) != FALSE, "Remove test link");
        }
        else { ++skipped; std::cout << "SKIP directory symlink fixture unavailable: " << GetLastError() << '\n'; }
        Check(Fails([&] { FreshInstallStatus(root, none, item); }), "untrusted_directory_owner_rejected_by_production_check");
    }
    void SetTipValue(DWORD value)
    {
        HKEY key = nullptr;
        Require(RegCreateKeyExW(UserHive(), kUserTip, 0, nullptr, 0, KEY_ALL_ACCESS,
            nullptr, &key, nullptr) == ERROR_SUCCESS, "Create test profile");
        const LSTATUS result = RegSetValueExW(key, L"TestEnabled", 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&value), sizeof(value));
        RegCloseKey(key);
        Require(result == ERROR_SUCCESS, "Write test profile");
    }
    DWORD TipValue()
    {
        DWORD result = 0, size = sizeof(result);
        Require(RegGetValueW(UserHive(), kUserTip, L"TestEnabled", RRF_RT_REG_DWORD,
            nullptr, &result, &size) == ERROR_SUCCESS, "Read test profile");
        return result;
    }
    void WriteConfiguration(const InputMethodConfiguration& configuration)
    {
        InputMethodConfiguration current;
        const HRESULT old = CinTableStorage::ReadManagedInputConfiguration(&current);
        Require(old == S_OK || old == S_FALSE, "Read test configuration");
        Require(SUCCEEDED(CinTableStorage::WriteManagedInputConfiguration(configuration,
            old == S_OK ? &current : nullptr)), "Write test configuration");
    }

    void SetManagerMask(unsigned mask)
    {
        HKEY key = nullptr;
        Require(RegCreateKeyExW(UserHive(), kUserTip, 0, nullptr, 0, KEY_ALL_ACCESS,
            nullptr, &key, nullptr) == ERROR_SUCCESS, "Create test method preferences");
        const DWORD value = mask;
        const LSTATUS saved = RegSetValueExW(key, L"ManagerEnabledMask", 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&value), sizeof(value));
        RegCloseKey(key);
        Require(saved == ERROR_SUCCESS, "Write test enabled-method mask");
    }

    std::wstring ManagerTransaction(unsigned value)
    {
        const wchar_t hex[] = L"0123456789ABCDEF";
        std::wstring transaction(32, L'0');
        for (size_t index = transaction.size(); value && index; value >>= 4)
            transaction[--index] = hex[value & 15];
        return transaction;
    }

    void RunMethodManagerTests(const fs::path& fixture, const fs::path& source,
        const std::vector<BYTE>& sourceBytes, const std::vector<BYTE>& sentinel)
    {
        const fs::path root = fixture / L"manager-install";
        fs::create_directories(root);
        g_testRoot = fixture / L"manager-personal";
        CinTableStorage::SetTestManagedDirectory(g_testRoot.wstring());
        Require(InstallLayout::EnsurePersonalDirectories(g_testRoot), "Create manager personal fixture");
        InputMethodConfiguration original;
        original.selected = InputMethod::Generic;
        original.versions[0] = std::wstring(32, L'A');
        original.versions[1] = std::wstring(32, L'B');
        original.versions[2] = std::wstring(32, L'C');
        std::vector<fs::path> retainedFiles;
        std::vector<std::vector<BYTE>> retainedBytes;
        for (unsigned index = 0; index < 3; ++index) {
            const auto method = static_cast<InputMethod>(index);
            Require(CinTableStorage::ImportTable(method, original.versions[index], source.c_str()),
                "Seed independent retained method table");
            const fs::path version = g_testRoot / InstallLayout::MethodDirectory(method) / original.versions[index];
            for (const wchar_t* name : { L"active.cin.enc", L"active.key.dpapi" }) {
                retainedFiles.push_back(version / name);
                retainedBytes.push_back(ReadBytes(version / name, 4096));
            }
        }
        const fs::path sound = g_testRoot / L"effect" / L"manager-custom.wav";
        const fs::path custom = g_testRoot / L"user" / L"custom-settings.txt";
        const fs::path otherAccount = fixture / L"other-account";
        fs::create_directories(otherAccount);
        WriteNew(sound, sentinel);
        WriteNew(custom, sentinel);
        WriteNew(otherAccount / L"dictionary.cin.enc", sentinel);
        WriteNew(otherAccount / L"sound.wav", sentinel);
        Require(WritePrivateProfileStringW(L"OpenTPM", L"MethodManager", L"1", (root / L"installation.ini").c_str()) &&
            WritePrivateProfileStringW(L"OpenTPM", L"AvailableMethods", L"7", (root / L"installation.ini").c_str()),
            "Create explicit managed activation root");
        for (unsigned mask = 0; mask < 8; ++mask) {
            const auto activation = ManagerTransaction(0x80 + mask);
            WriteConfiguration(original);
            SetManagerMask(7);
            Prepare(activation, mask, L"-", false, true);
            ActivateProfiles(activation, mask, root);
            Check(EnabledMethods() == mask, "initial_activation_from_temporary_helper_disables_unselected_profiles");
            Rollback(activation);
            Check(EnabledMethods() == 7, "initial_activation_rollback_restores_original_user_state");
        }
        HKEY otherAccountKey = nullptr;
        Require(RegCreateKeyExW(UserHive(), L"OtherAccount", 0, nullptr, 0, KEY_ALL_ACCESS,
            nullptr, &otherAccountKey, nullptr) == ERROR_SUCCESS, "Create isolated other-account preferences");
        DWORD otherEnabled = 6;
        const LSTATUS otherSaved = RegSetValueExW(otherAccountKey, L"Enabled", 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&otherEnabled), sizeof(otherEnabled));
        RegCloseKey(otherAccountKey);
        Require(otherSaved == ERROR_SUCCESS, "Seed isolated other-account preferences");

        for (unsigned before = 0; before < 8; ++before) {
            for (unsigned after = 0; after < 8; ++after) {
                WriteConfiguration(original);
                SetManagerMask(before);
                const auto old = ReadBytes(ConfigurationPath(), 256);
                const std::wstring transaction = ManagerTransaction(0x100 + before * 8 + after);
                const bool addedGeneric = !(before & 4) && (after & 4);
                g_testProfileWriteCount = 0;
                PrepareMethods(transaction, root, before, after, addedGeneric ? source.wstring() : L"-");
                if (before == after) {
                    Check(Missing(MethodPendingPath()) && Missing(TransactionPath(transaction)),
                        "manager_noop_creates_no_transaction_or_pending_marker");
                    Check(g_testProfileWriteCount == 0 && EnabledMethods() == before &&
                        ReadBytes(ConfigurationPath(), 256) == old, "manager_noop_performs_no_profile_or_configuration_write");
                    continue;
                }
                Check(!Missing(MethodPendingPath()) && !Missing(TransactionPath(transaction)),
                    "manager_change_persists_recovery_before_profile_writes");
                ApplyMethods(transaction, root);
                Check(EnabledMethods() == after, "all_64_masks_apply_only_the_current_user_desired_state");
                Check(g_testProfileWriteCount > 0 && g_testProfileWriteCount <= 3,
                    "manager_profile_writes_are_bounded_to_our_three_methods");
                InputMethodConfiguration current;
                Require(CinTableStorage::ReadManagedInputConfiguration(&current) == S_OK,
                    "Read managed configuration after method change");
                Check(current.selected == original.selected && current.versions[0] == original.versions[0] &&
                    current.versions[1] == original.versions[1], "manager_preserves_selected_method_and_other_method_bindings");
                Check(current.versions[2] == (addedGeneric ? transaction : original.versions[2]),
                    "generic_table_import_occurs_only_when_generic_is_newly_added");
                if (addedGeneric) {
                    std::wstring table;
                    Check(CinTableStorage::ReadManagedTable(InputMethod::Generic, transaction, &table),
                        "new_generic_method_has_a_readable_private_table");
                }
                CommitMethods(transaction, root);
                Check(Missing(MethodPendingPath()) && Missing(TransactionPath(transaction)),
                    "manager_commit_removes_recovery_records");
                Check(EnabledMethods() == after, "manager_commit_retains_desired_current_user_state");
                for (size_t index = 0; index < retainedFiles.size(); ++index)
                    Check(ReadBytes(retainedFiles[index], 4096) == retainedBytes[index],
                        "method_changes_preserve_all_prior_encrypted_tables_and_keys");
                Check(ReadBytes(sound, 128) == sentinel && ReadBytes(custom, 128) == sentinel,
                    "method_changes_preserve_shared_sound_and_personal_settings");
                Check(ReadBytes(otherAccount / L"dictionary.cin.enc", 128) == sentinel &&
                    ReadBytes(otherAccount / L"sound.wav", 128) == sentinel,
                    "method_changes_preserve_other_account_files");
                otherEnabled = 0;
                DWORD size = sizeof(otherEnabled);
                Check(RegGetValueW(UserHive(), L"OtherAccount", L"Enabled", RRF_RT_REG_DWORD,
                    nullptr, &otherEnabled, &size) == ERROR_SUCCESS && otherEnabled == 6,
                    "method_changes_preserve_other_account_preferences");
                Check(ReadBytes(source, 1024) == sourceBytes, "method_changes_never_modify_original_cin");
            }
        }

        WriteConfiguration(original);
        SetManagerMask(2);
        const auto old = ReadBytes(ConfigurationPath(), 256);
        g_testProfileWriteCount = 0;
        Check(Fails([&] { PrepareMethods(ManagerTransaction(0x200), root, 1, 3, L"-"); }),
            "stale_expected_enabled_mask_is_rejected");
        Check(EnabledMethods() == 2 && g_testProfileWriteCount == 0 && Missing(MethodPendingPath()) &&
            ReadBytes(ConfigurationPath(), 256) == old, "stale_request_preserves_actual_user_state");

        SetManagerMask(1);
        const auto first = ManagerTransaction(0x201), second = ManagerTransaction(0x202);
        PrepareMethods(first, root, 1, 3, L"-");
        Check(Fails([&] { PrepareMethods(second, root, 1, 3, L"-"); }), "second_manager_transaction_is_refused");
        Check(!Missing(MethodPendingPath()) && !Missing(TransactionPath(first)) && Missing(TransactionPath(second)),
            "second_request_does_not_replace_first_recovery_record");
        Check(Fails([&] { ApplyMethods(first, fixture / L"another-install"); }), "transaction_cannot_switch_installation_root");
        RollbackMethods(first, root);
        Check(EnabledMethods() == 1 && Missing(MethodPendingPath()) && ReadBytes(ConfigurationPath(), 256) == old,
            "prepared_unapplied_transaction_can_be_cancelled");

        const auto failed = ManagerTransaction(0x203);
        PrepareMethods(failed, root, 1, 6, source.wstring());
        g_testProfileFailureAfter = 1;
        g_testProfilePartialFailure = true;
        Check(Fails([&] { ApplyMethods(failed, root); }), "partial_profile_api_failure_is_reported");
        g_testProfileFailureAfter = -1;
        g_testProfilePartialFailure = false;
        RollbackMethods(failed, root);
        Check(EnabledMethods() == 1 && ReadBytes(ConfigurationPath(), 256) == old && Missing(MethodPendingPath()),
            "partial_profile_failure_restores_original_mask_and_configuration");
        Check(!fs::exists(g_testRoot / L"generic" / failed), "failed_generic_add_removes_only_its_new_table_version");

        const auto blocked = ManagerTransaction(0x204);
        PrepareMethods(blocked, root, 1, 3, L"-");
        ApplyMethods(blocked, root);
        g_testProfileFailureAfter = 0;
        g_testProfilePartialFailure = true;
        Check(Fails([&] { RollbackMethods(blocked, root); }), "profile_rollback_failure_is_reported");
        g_testProfileFailureAfter = -1;
        g_testProfilePartialFailure = false;
        Check(!Missing(MethodPendingPath()) && !Missing(TransactionPath(blocked)),
            "failed_profile_rollback_retains_recovery_for_retry");
        RollbackMethods(blocked, root);
        Check(EnabledMethods() == 1 && Missing(MethodPendingPath()) && ReadBytes(ConfigurationPath(), 256) == old,
            "profile_rollback_can_retry_after_transient_failure");

        const auto concurrent = ManagerTransaction(0x205);
        PrepareMethods(concurrent, root, 1, 3, L"-");
        ApplyMethods(concurrent, root);
        SetManagerMask(5);
        Check(Fails([&] { RollbackMethods(concurrent, root); }), "external_method_change_prevents_destructive_restore");
        Check(EnabledMethods() == 5 && !Missing(MethodPendingPath()) && !Missing(TransactionPath(concurrent)),
            "external_method_state_and_recovery_record_are_preserved");
        SetManagerMask(3);
        RollbackMethods(concurrent, root);
        Check(EnabledMethods() == 1 && Missing(MethodPendingPath()), "manual_retry_resolves_known_transaction_state");

        const auto retained = ManagerTransaction(0x206);
        PrepareMethods(retained, root, 1, 5, L"-");
        ApplyMethods(retained, root);
        CommitMethods(retained, root);
        InputMethodConfiguration current;
        Require(CinTableStorage::ReadManagedInputConfiguration(&current) == S_OK, "Read reused Generic binding");
        Check(current.versions[2] == original.versions[2] && !fs::exists(g_testRoot / L"generic" / retained),
            "readding_generic_without_new_source_reuses_retained_readable_table");
        Check(Missing(MethodPendingPath()) && Missing(TransactionPath(retained)), "reused_generic_commit_cleans_transaction");
        WriteConfiguration(original);
        SetManagerMask(1);
        current = original;
        current.versions[2] = std::wstring(32, L'F');
        WriteConfiguration(current);
        Check(Fails([&] { PrepareMethods(ManagerTransaction(0x207), root, 1, 5, L"-"); }),
            "new_generic_method_without_source_or_retained_table_is_rejected");
        Check(EnabledMethods() == 1 && Missing(MethodPendingPath()), "missing_generic_table_does_not_change_enabled_profiles");
        WriteConfiguration(original);

        const fs::path invalidSource = fixture / L"manager-invalid.cin";
        WriteNew(invalidSource, Bytes("not a valid CIN table"));
        const auto invalidAdd = ManagerTransaction(0x208);
        g_testProfileWriteCount = 0;
        Check(Fails([&] { PrepareMethods(invalidAdd, root, 1, 5, invalidSource.wstring()); }),
            "invalid_new_generic_source_aborts_manager_prepare");
        Check(Missing(MethodPendingPath()) && Missing(TransactionPath(invalidAdd)) &&
            !fs::exists(g_testRoot / L"generic" / invalidAdd), "invalid_generic_prepare_cleans_only_its_own_recovery_and_version");
        Check(EnabledMethods() == 1 && g_testProfileWriteCount == 0 && ReadBytes(ConfigurationPath(), 256) == old,
            "invalid_generic_source_preserves_profiles_and_configuration");

        const auto staleApply = ManagerTransaction(0x209);
        PrepareMethods(staleApply, root, 1, 3, L"-");
        SetManagerMask(5);
        g_testProfileWriteCount = 0;
        Check(Fails([&] { ApplyMethods(staleApply, root); }), "external_change_between_prepare_and_apply_is_rejected");
        Check(EnabledMethods() == 5 && g_testProfileWriteCount == 0 && !Missing(MethodPendingPath()),
            "stale_apply_preserves_external_state_and_recovery");
        Check(Fails([&] { RollbackMethods(ManagerTransaction(0x20A), root); }),
            "foreign_transaction_cannot_remove_pending_recovery");
        Check(!Missing(MethodPendingPath()) && !Missing(TransactionPath(staleApply)),
            "foreign_transaction_preserves_actual_pending_owner");
        SetManagerMask(1);
        RollbackMethods(staleApply, root);

        const auto commitRetry = ManagerTransaction(0x20B);
        PrepareMethods(commitRetry, root, 1, 3, L"-");
        ApplyMethods(commitRetry, root);
        HANDLE heldJournal = CreateFileW(TransactionPath(commitRetry).c_str(), GENERIC_READ,
            FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        Require(heldJournal != INVALID_HANDLE_VALUE, "Hold manager journal against cleanup");
        const bool cleanupFailed = Fails([&] { CommitMethods(commitRetry, root); });
        CloseHandle(heldJournal);
        Check(cleanupFailed && EnabledMethods() == 3 && !Missing(MethodPendingPath()) &&
            !Missing(TransactionPath(commitRetry)), "commit_cleanup_failure_retains_applied_state_and_retry_record");
        CommitMethods(commitRetry, root);
        Check(EnabledMethods() == 3 && Missing(MethodPendingPath()) && Missing(TransactionPath(commitRetry)),
            "commit_cleanup_can_retry_without_undoing_applied_state");
        WriteConfiguration(original);
        SetManagerMask(1);
        for (size_t index = 0; index < retainedFiles.size(); ++index)
            Check(ReadBytes(retainedFiles[index], 4096) == retainedBytes[index], "failure_paths_preserve_retained_method_data");
        Check(ReadBytes(source, 1024) == sourceBytes && ReadBytes(sound, 128) == sentinel &&
            ReadBytes(otherAccount / L"dictionary.cin.enc", 128) == sentinel,
            "manager_failure_and_retry_preserve_external_source_shared_sound_and_other_account");
    }

    void RunPersonalMigrationTests(const fs::path& fixture, const fs::path& source,
        const std::vector<BYTE>& sourceBytes)
    {
        const fs::path parent = fixture / L"personal-migration";
        fs::create_directory(parent);
        g_testRoot = parent / L"o_tpm";
        const fs::path legacy = LegacyPersonalRoot();
        Require(InstallLayout::EnsurePersonalDirectories(legacy), "Create legacy personal fixture");
        CinTableStorage::SetTestManagedDirectory(legacy.wstring());
        const std::wstring version(32, L'7');
        for (InputMethod method : { InputMethod::Easy, InputMethod::Cangjie, InputMethod::Generic })
            Require(CinTableStorage::ImportTable(method, L"", source.c_str()), "Create legacy encrypted dictionary");
        Require(CinTableStorage::ImportTable(InputMethod::Generic, version, source.c_str()), "Create versioned legacy dictionary");
        InputMethodConfiguration original;
        original.selected = InputMethod::Generic;
        original.versions[2] = version;
        WriteConfiguration(original);
        const auto audio = Bytes("legacy audio file");
        WriteNew(legacy / L"effect" / L"custom.mp3", audio);
        const auto stream = Bytes("audio metadata");
        WriteNew(legacy / L"effect" / L"custom.mp3:metadata", stream);
        Require(SetFileAttributesW((legacy / L"effect" / L"custom.mp3").c_str(), FILE_ATTRIBUTE_READONLY),
            "Mark the isolated migration source read-only");
        std::vector<std::vector<BYTE>> originals;
        for (const auto& path : { legacy / L"easy" / L"active.cin.enc", legacy / L"easy" / L"active.key.dpapi" })
            originals.push_back(ReadBytes(path, 1024 * 1024));
        CinTableStorage::SetTestManagedDirectory(g_testRoot.wstring());
        const std::wstring transaction(32, L'6');
        Prepare(transaction, 7, L"-", false, true);
        Check(fs::is_directory(g_testRoot) && fs::is_directory(legacy), "upgrade_publishes_new_root_and_retains_legacy_root");
        for (InputMethod method : { InputMethod::Easy, InputMethod::Cangjie, InputMethod::Generic }) {
            std::wstring table;
            Check(CinTableStorage::ReadManagedTable(method, L"", &table), "migrated_encrypted_dictionary_remains_readable");
        }
        std::wstring versioned;
        Check(CinTableStorage::ReadManagedTable(InputMethod::Generic, version, &versioned),
            "versioned_dictionary_and_dpapi_key_are_migrated_together");
        InputMethodConfiguration current;
        Check(CinTableStorage::ReadManagedInputConfiguration(&current) == S_OK &&
            current.selected == original.selected && current.versions[2] == version,
            "upgrade_preserves_method_selection_and_version_binding");
        Check(ReadBytes(g_testRoot / L"effect" / L"custom.mp3", 128) == audio &&
            ReadBytes(legacy / L"effect" / L"custom.mp3", 128) == audio, "upgrade_copies_audio_without_removing_source");
        Check(ReadBytes(g_testRoot / L"effect" / L"custom.mp3:metadata", 128) == stream &&
            (GetFileAttributesW((g_testRoot / L"effect" / L"custom.mp3").c_str()) & FILE_ATTRIBUTE_READONLY),
            "migration_preserves_named_streams_and_read_only_audio");
        Check(ReadBytes(g_testRoot / L"easy" / L"active.cin.enc", 1024 * 1024) == originals[0] &&
            ReadBytes(g_testRoot / L"easy" / L"active.key.dpapi", 1024 * 1024) == originals[1],
            "encrypted_pair_is_copied_byte_for_byte_without_plaintext_export");
        Check(!fs::exists(g_testRoot / L"easy" / L"active.cin"), "migration_creates_no_plaintext_managed_dictionary");
        Rollback(transaction);
        Check(ReadBytes(g_testRoot / L"effect" / L"custom.mp3", 128) == audio,
            "installer_rollback_preserves_completed_personal_data_migration");
        MigratePersonalData(std::wstring(32, L'5'));
        Check(ReadBytes(g_testRoot / L"easy" / L"active.cin.enc", 1024 * 1024) == originals[0],
            "reinstall_does_not_overwrite_existing_new_root");
        RemovePersonalData();
        Check(!fs::exists(g_testRoot) && !fs::exists(legacy),
            "explicit_personal_removal_cleans_new_and_legacy_roots_to_prevent_resurrection");
        Check(ReadBytes(source, 1024) == sourceBytes, "migration_and_removal_preserve_external_cin_source");

        const fs::path badParent = fixture / L"invalid-personal-migration";
        fs::create_directory(badParent);
        g_testRoot = badParent / L"o_tpm";
        CinTableStorage::SetTestManagedDirectory(g_testRoot.wstring());
        const fs::path invalid = LegacyPersonalRoot();
        Require(InstallLayout::EnsurePersonalDirectories(invalid), "Create invalid legacy fixture");
        WriteNew(invalid / L"easy" / L"active.cin.enc", Bytes("invalid ciphertext"));
        WriteNew(invalid / L"easy" / L"active.key.dpapi", Bytes("invalid protected key"));
        const std::wstring rejected(32, L'8');
        Check(Fails([&] { MigratePersonalData(rejected); }), "invalid_dictionary_pair_blocks_migration");
        Check(!fs::exists(g_testRoot) && !fs::exists(invalid / L".otpm-mig") &&
            !fs::exists(badParent / (L".o_tpm-migration-" + rejected)),
            "failed_migration_never_publishes_partial_new_root_and_cleans_owned_staging");
        Check(ReadBytes(invalid / L"easy" / L"active.key.dpapi", 128) == Bytes("invalid protected key"),
            "failed_migration_preserves_legacy_files");
    }
}

#include "OpenTPMPersonalCleanupTest.h"
#include "OpenTPMMigrationRecoveryTest.h"
#include "OpenTPMUpgradeTest.h"

int wmain(int count, wchar_t* arguments[])
{
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized)) return 1;
    if (count > 1 && !wcscmp(arguments[1], L"--upgrade-fixture")) {
        const int result = RunUpgradeFixture(count, arguments);
        CoUninitialize();
        return result;
    }
    if (count == 3 && (!wcscmp(arguments[1], L"--crash-migration") || !wcscmp(arguments[1], L"--crash-published"))) {
        const int result = CrashMigrationChild(arguments[2], !wcscmp(arguments[1], L"--crash-published"));
        CoUninitialize();
        return result;
    }
    if (count == 2 && !wcscmp(arguments[1], L"--scheduler-contract")) {
        int result = 1;
        try { result = RunCleanupSchedulerContract(); }
        catch (const std::exception& error) { std::cerr << error.what() << '\n'; }
        CoUninitialize();
        return result;
    }
    wchar_t temporary[MAX_PATH] = {}, identifier[40] = {};
    GUID guid;
    if (!GetTempPathW(MAX_PATH, temporary) || FAILED(CoCreateGuid(&guid)) ||
        !StringFromGUID2(guid, identifier, ARRAYSIZE(identifier))) return 1;
    const fs::path fixture = fs::path(temporary) / (std::wstring(L"OpenTPM-SetupTest-") + identifier);
    const std::wstring registry = std::wstring(L"Software\\OpenTPM\\SetupTests\\") + identifier;
    HKEY testHive = nullptr;
    try {
        Require(CreateDirectoryW(fixture.c_str(), nullptr) != FALSE, "Create test fixture");
        RunRemainingRemovalTests(fixture);
        RunReinstallTests(fixture);
        Require(RegCreateKeyExW(HKEY_CURRENT_USER, registry.c_str(), 0, nullptr, 0,
            KEY_ALL_ACCESS, nullptr, &testHive, nullptr) == ERROR_SUCCESS, "Create isolated registry");
        g_testHive = testHive;
        g_testRoot = fixture / L"personal";
        CinTableStorage::SetTestManagedDirectory(g_testRoot.wstring());
        const std::wstring transaction1(32, L'A'), transaction2(32, L'B'),
            transaction3(32, L'C'), transaction4(32, L'D'), transaction5(32, L'E');
        const fs::path source = fixture / L"source.cin";
        const fs::path invalid = fixture / L"invalid.cin";
        const auto sourceBytes = Bytes("%ename setup-test\n%cname setup-test\n%selkey 1234567890\n%keyname begin\na A\n%keyname end\n%chardef begin\na A\n%chardef end\n");
        WriteNew(source, sourceBytes);
        WriteNew(invalid, Bytes("not a valid input table"));
        Require(InstallLayout::EnsurePersonalDirectories(g_testRoot), "Create test personal layout");
        const fs::path sound = g_testRoot / L"effect" / L"my-sound.wav";
        const fs::path cangjie = g_testRoot / L"cnscj" / L"personal.txt";
        const fs::path easy = g_testRoot / L"easy" / L"personal.txt";
        const fs::path common = g_testRoot / L"user" / L"custom.txt";
        const auto sentinel = Bytes("preserve personal data");
        for (const auto& path : { sound, cangjie, easy, common }) WriteNew(path, sentinel);
        RunUserInputRemovalTests(fixture);
        InputMethodConfiguration original;
        original.selected = InputMethod::Cangjie;
        WriteConfiguration(original);
        const auto old = ReadBytes(ConfigurationPath(), 256);
        SetTipValue(42);

        Prepare(transaction1, 1, L"-");
        Check(!Missing(TransactionPath(transaction1)), "journal_precedes_commit");
        SetTipValue(7);
        Rollback(transaction1);
        Check(ReadBytes(ConfigurationPath(), 256) == old, "configuration_restored_byte_for_byte");
        Check(TipValue() == 42, "personal_profile_preferences_restored");
        Check(Missing(TransactionPath(transaction1)), "rollback_removes_journal");
        Check(!Fails([&] { Rollback(transaction1); }), "rollback_is_idempotent");
        for (const auto& path : { sound, cangjie, easy, common })
            Check(ReadBytes(path, 128) == sentinel, "other_method_and_common_customizations_preserved");

        Prepare(transaction2, 5, source.wstring());
        std::wstring table;
        Check(CinTableStorage::ReadManagedTable(InputMethod::Generic, transaction2, &table), "generic_import_is_readable");
        Check(fs::exists(g_testRoot / L"generic" / transaction2 / L"active.key.dpapi"), "generic_key_is_paired");
        Check(!fs::exists(g_testRoot / L"generic" / transaction2 / L"active.cin"), "no_plaintext_user_table_written");
        Check(ReadBytes(source, 1024) == sourceBytes, "original_cin_preserved_after_import");
        Rollback(transaction2);
        Check(!fs::exists(g_testRoot / L"generic" / transaction2), "failed_install_removes_only_new_generic_version");
        Check(ReadBytes(ConfigurationPath(), 256) == old, "generic_rollback_restores_original_selection");
        Check(ReadBytes(source, 1024) == sourceBytes, "original_cin_preserved_after_rollback");
        Check(ReadBytes(sound, 128) == sentinel && ReadBytes(cangjie, 128) == sentinel,
            "generic_rollback_preserves_sounds_and_cangjie_customizations");

        const std::wstring lockedTransaction(32, L'6');
        Prepare(lockedTransaction, 1, L"-");
        const auto prepared = ReadBytes(ConfigurationPath(), 256);
        InputMethodConfiguration preparedConfiguration;
        Require(CinTableStorage::ReadManagedInputConfiguration(&preparedConfiguration) == S_OK,
            "Read configuration before lock contention");
        {
            ConfigurationLock held(ConfigurationPath());
            Check(Fails([&] { Rollback(lockedTransaction); }), "rollback_refuses_a_busy_shared_configuration_lock");
            Check(ReadBytes(ConfigurationPath(), 256) == prepared && !Missing(TransactionPath(lockedTransaction)),
                "lock_contention_preserves_configuration_and_recovery_journal");
            Check(CinTableStorage::WriteManagedInputConfiguration(original, &preparedConfiguration) ==
                HRESULT_FROM_WIN32(ERROR_BUSY), "rollback_lock_excludes_the_real_configuration_writer");
            Check(!RemoveUnusedConfigurationLock(ConfigurationPath()) &&
                !Missing(ConfigurationPath().wstring() + L".lock"), "live_lock_identity_is_not_unlinked");
        }
        Rollback(lockedTransaction);
        Check(ReadBytes(ConfigurationPath(), 256) == old && Missing(TransactionPath(lockedTransaction)),
            "rollback_can_retry_after_lock_contention_ends");

        const std::wstring adminTransaction(32, L'7');
        g_adminBackup = true;
        SaveTip(adminTransaction);
        SetTipValue(43);
        g_adminBackup = false;
        SaveTip(adminTransaction);
        SetTipValue(44);
        g_adminBackup = true;
        RestoreTip(adminTransaction);
        Check(TipValue() == 42, "administrator_preferences_have_an_independent_snapshot");
        RemoveBackupKey(adminTransaction);
        g_adminBackup = false;
        RestoreTip(adminTransaction);
        Check(TipValue() == 43, "original_user_snapshot_survives_administrator_snapshot_cleanup");
        RemoveBackupKey(adminTransaction);
        SetTipValue(42);

        Check(Fails([&] { Prepare(transaction3, 4, invalid.wstring()); }), "invalid_cin_aborts_setup");
        Check(Missing(TransactionPath(transaction3)), "failed_prepare_cleans_its_journal");
        Check(ReadBytes(ConfigurationPath(), 256) == old && TipValue() == 42,
            "failed_prepare_preserves_preferences");

        Prepare(transaction4, 4, source.wstring());
        const auto committed = ReadBytes(ConfigurationPath(), 256);
        Commit(transaction4);
        Check(Missing(TransactionPath(transaction4)), "commit_releases_rollback_record");
        Check(!Fails([&] { Rollback(transaction4); }), "committed_transaction_is_not_undone");
        Check(ReadBytes(ConfigurationPath(), 256) == committed &&
            fs::exists(g_testRoot / L"generic" / transaction4 / L"active.cin.enc"), "committed_dictionary_is_retained");
        Check(ReadBytes(sound, 128) == sentinel && ReadBytes(easy, 128) == sentinel,
            "commit_preserves_other_customizations");

        Prepare(transaction5, 1, L"-");
        InputMethodConfiguration concurrent;
        Require(CinTableStorage::ReadManagedInputConfiguration(&concurrent) == S_OK, "Read concurrent fixture");
        concurrent.versions[1] = std::wstring(32, L'F');
        WriteConfiguration(concurrent);
        const auto changed = ReadBytes(ConfigurationPath(), 256);
        Check(Fails([&] { Rollback(transaction5); }), "concurrent_user_change_blocks_destructive_restore");
        Check(ReadBytes(ConfigurationPath(), 256) == changed && !Missing(TransactionPath(transaction5)),
            "concurrent_change_and_recovery_record_are_preserved");
        Check(Fails([&] { (void)TransactionPath(L"..\\outside"); }), "traversal_transaction_rejected");
        Check(Fails([&] { Prepare(std::wstring(32, L'G'), 1, L"-"); }), "non_hex_transaction_rejected");
        Check(Fails([&] { Prepare(std::wstring(32, L'1'), 8, L"-"); }), "invalid_method_mask_rejected");
        for (const auto& path : { sound, cangjie, easy, common })
            Check(ReadBytes(path, 128) == sentinel, "all_personal_files_still_intact");

        // A fresh install failure must not leave newly-created personal directories.
        g_testRoot = fixture / L"fresh-personal";
        CinTableStorage::SetTestManagedDirectory(g_testRoot.wstring());
        Prepare(std::wstring(32, L'2'), 4, source.wstring());
        Rollback(std::wstring(32, L'2'));
        Check(!fs::exists(g_testRoot), "fresh_install_rollback_removes_empty_directories");

        g_testRoot = fixture / L"creation-failure";
        CinTableStorage::SetTestManagedDirectory(g_testRoot.wstring());
        g_testDirectoryFailureAt = 3;
        Check(Fails([&] { Prepare(std::wstring(32, L'8'), 1, L"-"); }), "partial_directory_creation_aborts_prepare");
        g_testDirectoryFailureAt = -1;
        Check(!fs::exists(g_testRoot), "partial_directory_creation_removes_only_its_new_empty_directories");

        Require(CreateDirectoryW(g_testRoot.c_str(), nullptr) != FALSE, "Create preexisting personal root");
        WriteNew(g_testRoot / L"custom.txt", sentinel);
        g_testDirectoryFailureAt = 3;
        Check(Fails([&] { Prepare(std::wstring(32, L'8'), 1, L"-"); }), "partial_creation_in_existing_root_aborts_prepare");
        g_testDirectoryFailureAt = -1;
        Check(ReadBytes(g_testRoot / L"custom.txt", 128) == sentinel &&
            !fs::exists(g_testRoot / L"user") && !fs::exists(g_testRoot / L"effect"),
            "partial_creation_preserves_preexisting_root_and_files");

        g_testRoot = fixture / L"journal-failure";
        CinTableStorage::SetTestManagedDirectory(g_testRoot.wstring());
        g_testJournalWriteFailure = true;
        Check(Fails([&] { Prepare(std::wstring(32, L'9'), 1, L"-"); }), "journal_durability_failure_aborts_prepare");
        g_testJournalWriteFailure = false;
        Check(!fs::exists(g_testRoot), "failed_journal_write_leaves_no_incomplete_file_or_new_directories");

        g_testRoot = fixture / L"fresh-personal";
        CinTableStorage::SetTestManagedDirectory(g_testRoot.wstring());

        for (unsigned index = 0; index != 3; ++index) {
            InputMethod method = InputMethod::Easy;
            Check(InputMethodFromProfile(kInputMethodProfiles[index], &method) &&
                static_cast<unsigned>(method) == index, "windows_profile_maps_to_its_own_table");
        }
        InputMethod unmapped = InputMethod::Easy;
        Check(!InputMethodFromProfile(GUID_NULL, &unmapped), "foreign_windows_profile_is_ignored");

        Require(count == 2, "Pass the freshly built x64 TSF DLL for factory-table tests");
        const fs::path factory = fixture / L"factory";
        fs::create_directories(factory / L"x64");
        fs::create_directories(factory / L"easy");
        const fs::path factoryDll = factory / L"x64" / L"KeyKeyTSF.dll";
        fs::copy_file(arguments[1], factoryDll);
        HANDLE exclusive = CreateFileW(factoryDll.c_str(), GENERIC_WRITE | DELETE, 0, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        Require(exclusive != INVALID_HANDLE_VALUE, "Fixture DLL permits exclusive write before loading");
        CloseHandle(exclusive);
        WriteNew(factory / L"easy" / L"default.cin", sourceBytes);
        Require(WritePrivateProfileStringW(L"OpenTPM", L"Methods", L"1", (factory / L"installation.ini").c_str()) != FALSE,
            "Create factory manifest");
        g_moduleInstance = LoadLibraryW(factoryDll.c_str());
        Require(g_moduleInstance != nullptr, "Load fixture DLL without registering it");
        exclusive = CreateFileW(factoryDll.c_str(), GENERIC_WRITE | DELETE, 0, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        Check(exclusive == INVALID_HANDLE_VALUE, "loaded_dll_reproduces_old_exclusive_write_preflight_failure");
        if (exclusive != INVALID_HANDLE_VALUE) CloseHandle(exclusive);
        Check(!Fails([&] { CheckUninstallFile(factoryDll); }), "loaded_dll_passes_safe_uninstall_file_preflight");
        Check(Fails([&] { CheckUninstallFile(factory / L"x64"); }), "uninstall_file_preflight_rejects_directory");
        const fs::path linkedDll = factory / L"linked.dll";
        if (CreateSymbolicLinkW(linkedDll.c_str(), factoryDll.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
            Check(Fails([&] { CheckUninstallFile(linkedDll); }), "uninstall_file_preflight_rejects_reparse_file");
            DeleteFileW(linkedDll.c_str());
        } else {
            ++skipped;
            std::cout << "SKIP file symlink fixture unavailable: " << GetLastError() << '\n';
        }
        RunPendingRemovalTests();
        Check(CinTableStorage::ReadManagedTable(InputMethod::Easy, L"", &table), "factory_table_loads_without_personal_pair");
        Check(!CinTableStorage::ReadManagedTable(InputMethod::Easy, std::wstring(32, L'3'), &table),
            "missing_explicit_private_version_never_falls_back");
        Require(InstallLayout::EnsurePersonalDirectories(g_testRoot), "Create private table fixture");
        WriteNew(g_testRoot / L"easy" / L"active.cin.enc", Bytes("broken pair"));
        Check(!CinTableStorage::ReadManagedTable(InputMethod::Easy, L"", &table),
            "partial_or_corrupt_private_pair_never_falls_back");
        RemoveFile(g_testRoot / L"easy" / L"active.cin.enc");
        Require(WritePrivateProfileStringW(L"OpenTPM", L"Methods", L"2", (factory / L"installation.ini").c_str()) != FALSE,
            "Change factory manifest");
        Check(!CinTableStorage::ReadManagedTable(InputMethod::Easy, L"", &table), "uninstalled_method_cannot_use_bundled_table");
        Require(WritePrivateProfileStringW(L"OpenTPM", L"Methods", L"1", (factory / L"installation.ini").c_str()) &&
            WritePrivateProfileStringW(L"OpenTPM", L"MethodManager", L"1", (factory / L"installation.ini").c_str()) &&
            WritePrivateProfileStringW(L"OpenTPM", L"AvailableMethods", L"7", (factory / L"installation.ini").c_str()),
            "Create manager-compatible manifest");
        Check(InstallLayout::InitialMethods(g_moduleInstance) == 1 && InstallLayout::InstalledMethods(g_moduleInstance) == 7,
            "manager_capability_registers_all_methods_without_changing_initial_user_selection");
        Require(WritePrivateProfileStringW(L"OpenTPM", L"AvailableMethods", L"8", (factory / L"installation.ini").c_str()),
            "Write invalid available-method mask");
        Check(InstallLayout::InstalledMethods(g_moduleInstance) == 0, "invalid_available_method_mask_fails_closed");
        Require(WritePrivateProfileStringW(L"OpenTPM", L"MethodManager", nullptr, (factory / L"installation.ini").c_str()) &&
            WritePrivateProfileStringW(L"OpenTPM", L"AvailableMethods", nullptr, (factory / L"installation.ini").c_str()) &&
            WritePrivateProfileStringW(L"OpenTPM", L"Methods", L"2", (factory / L"installation.ini").c_str()),
            "Restore legacy manifest");
        Check(InstallLayout::InstalledMethods(g_moduleInstance) == 2, "legacy_manifest_retains_its_original_method_mask");
        FreeLibrary(g_moduleInstance);
        g_moduleInstance = GetModuleHandleW(nullptr);

        WriteNew(g_testRoot / L"effect" / L"custom.wav", sentinel);
        RemovePersonalData();
        Check(!fs::exists(g_testRoot), "explicit_personal_removal_is_bounded_to_test_user_root");
        Check(ReadBytes(source, 1024) == sourceBytes, "personal_removal_preserves_original_cin_outside_managed_root");
        RunMethodManagerTests(fixture, source, sourceBytes, sentinel);
        RunPersonalMigrationTests(fixture, source, sourceBytes);
        RunInterruptedMigrationTests(fixture, identifier, source, sourceBytes);
        RunPersonalCleanupTests(fixture);
        RunUpgradeTests(fixture, arguments[1]);
    }
    catch (const std::exception& error) { ++failures; std::cerr << "TEST ERROR " << error.what() << '\n'; }

    CinTableStorage::SetTestManagedDirectory(L"");
    if (testHive) RegCloseKey(testHive);
    g_testHive = nullptr;
    // Both cleanup targets were created from this process's GUID under fixed test parents.
    if (registry.find(L"Software\\OpenTPM\\SetupTests\\{") == 0)
        RegDeleteTreeW(HKEY_CURRENT_USER, registry.c_str());
    if (fixture.parent_path() == fs::path(temporary) &&
        fixture.filename().wstring().find(L"OpenTPM-SetupTest-{") == 0 && InstallLayout::SafeDirectory(fixture)) {
        std::error_code error;
        fs::remove_all(fixture, error);
        if (error) { ++failures; std::cerr << "Fixture cleanup failed\n"; }
    }
    CoUninitialize();
    std::cout << "User setup rollback: cases=" << cases << " failures=" << failures << " skipped=" << skipped << '\n';
    return failures ? 1 : 0;
}
