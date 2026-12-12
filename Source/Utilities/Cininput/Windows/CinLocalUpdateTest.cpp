#include "CinLocalUpdate.h"
#include "CinInputConfiguration.h"
#include "CinTableEngine.h"

#if !defined(KEYKEY_CIN_LOCAL_UPDATE_TEST) || !defined(KEYKEY_TSF_STORAGE_TEST)
#error Local update tests require isolated settings and table storage.
#endif

#include <objbase.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

HINSTANCE g_moduleInstance = nullptr;

namespace
{
    using namespace KeyKeyTSF;
    int cases = 0, failures = 0, skipped = 0;
    std::wstring settings;
    InputMethodConfiguration callbackConfiguration;
    LSTATUS callbackStatus = ERROR_SUCCESS;
    unsigned callbackCalls = 0;

    void Check(bool passed, const char* name)
    {
        ++cases;
        std::printf("%s %s\n", passed ? "PASS" : "FAIL", name);
        if (!passed) ++failures;
    }

    HRESULT DiagnoseUpdate(InputMethod method, const wchar_t* path,
        CinTableImportError* importError, const char* stage)
    {
        const HRESULT result = UpdateLocalCin(method, path, importError);
        std::printf("update_stage=%s method=%u hr=0x%08lX import_error=%u last_error=%lu\n",
            stage, static_cast<unsigned>(method), static_cast<unsigned long>(result),
            static_cast<unsigned>(*importError), GetLastError());
        return result;
    }

    bool WriteBytes(const std::filesystem::path& path, const std::string& bytes)
    {
        std::ofstream file(path, std::ios::binary);
        file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        return file.good();
    }

    std::string ReadBytes(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file),
            std::istreambuf_iterator<char>());
    }

    LSTATUS WriteValue(const wchar_t* name, DWORD type, const void* value, DWORD bytes)
    {
        HKEY key = nullptr;
        LSTATUS result = RegCreateKeyExW(HKEY_CURRENT_USER, settings.c_str(), 0,
            nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &key, nullptr);
        if (result == ERROR_SUCCESS) {
            result = RegSetValueExW(key, name, 0, type,
                static_cast<const BYTE*>(value), bytes);
            RegCloseKey(key);
        }
        return result;
    }

    LSTATUS WriteRaw(const std::wstring& text)
    {
        return WriteValue(L"InputMethods", REG_SZ, text.c_str(),
            static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t)));
    }

    std::wstring ReadLegacyRaw()
    {
        wchar_t text[256] = {};
        DWORD size = sizeof(text);
        if (RegGetValueW(HKEY_CURRENT_USER, settings.c_str(), L"InputMethods",
            RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, text, &size) != ERROR_SUCCESS)
            return L"<unavailable>";
        return text;
    }

    bool WriteConfiguration(const InputMethodConfiguration& configuration)
    {
        return WriteInputConfiguration(settings.c_str(), configuration) == S_OK;
    }

    std::wstring ReadRaw()
    {
        InputMethodConfiguration configuration;
        std::wstring text;
        return ReadInputConfiguration(settings.c_str(), &configuration) == S_OK &&
            FormatInputConfiguration(configuration, &text) ? text : L"<unavailable>";
    }

    InputMethodConfiguration ReadConfiguration()
    {
        InputMethodConfiguration configuration;
        Check(ParseInputConfiguration(ReadRaw(), &configuration),
            "published_configuration_has_valid_shared_format");
        return configuration;
    }

    bool Same(const InputMethodConfiguration& left, const InputMethodConfiguration& right)
    {
        return left.selected == right.selected &&
            left.versions[0] == right.versions[0] &&
            left.versions[1] == right.versions[1] &&
            left.versions[2] == right.versions[2];
    }

    bool TableContains(InputMethod method, const std::wstring& version,
        const wchar_t* expected)
    {
        std::wstring table;
        return CinTableStorage::ReadManagedTable(method, version, &table) &&
            table.find(expected) != std::wstring::npos;
    }

    size_t DirectoryCount(const std::filesystem::path& tables)
    {
        size_t count = 0;
        for (const auto& entry : std::filesystem::directory_iterator(tables))
            if (entry.is_directory()) ++count;
        return count;
    }

    void ChangeConfiguration()
    {
        ++callbackCalls;
        callbackStatus = WriteConfiguration(callbackConfiguration) ?
            ERROR_SUCCESS : ERROR_INVALID_DATA;
    }

    void ChangeOtherPreference()
    {
        ++callbackCalls;
        const DWORD value = 91;
        callbackStatus = WriteValue(L"ConcurrentPreference", REG_DWORD,
            &value, sizeof(value));
    }

    bool BoundCandidate(const InputMethodConfiguration& configuration,
        const wchar_t* expected)
    {
        std::wstring table;
        CinTableEngine engine;
        EngineState state;
        return CinTableStorage::ReadManagedTable(InputMethod::Easy,
            configuration.versions[0], &table) && engine.ReloadTable(table) &&
            engine.Activate() && engine.HandleKey('a', 0, &state) &&
            engine.HandleKey(VK_SPACE, 0, &state) && state.candidateVisible &&
            engine.HandleKey('1', 0, &state) && state.committedText == expected;
    }

    bool IndependentReader(const std::filesystem::path& tables,
        const std::wstring& readerSettings, const InputMethodConfiguration& expected,
        const wchar_t* candidate)
    {
        wchar_t executable[32768] = {};
        const DWORD length = GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable));
        std::wstring formatted;
        if (!length || length == ARRAYSIZE(executable) ||
            !FormatInputConfiguration(expected, &formatted)) return false;
        std::wstring command = L"\"" + std::wstring(executable) + L"\" /read-binding \"" +
            tables.wstring() + L"\" \"" + readerSettings + L"\" \"" + formatted +
            L"\" \"" + candidate + L"\"";
        STARTUPINFOW startup = { sizeof(startup) };
        PROCESS_INFORMATION process = {};
        if (!CreateProcessW(executable, command.data(), nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) return false;
        CloseHandle(process.hThread);
        const DWORD waited = WaitForSingleObject(process.hProcess, 10000);
        DWORD result = 1;
        if (waited == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &result);
        else {
            // This is only the test's own child, never a real input-method host.
            TerminateProcess(process.hProcess, 1);
            WaitForSingleObject(process.hProcess, 1000);
        }
        CloseHandle(process.hProcess);
        return waited == WAIT_OBJECT_0 && result == 0;
    }

    int ReadBindingChild(int argc, wchar_t** argv)
    {
        namespace fs = std::filesystem;
        if (argc != 6) return 2;
        const fs::path tables(argv[2]);
        const std::wstring key(argv[3]);
        if (!tables.is_absolute() || tables.filename() != L"Tables" ||
            tables.parent_path().filename().wstring().find(L"OpenTPM-CinLocalUpdate-") != 0 ||
            key.find(L"Software\\OpenTPM\\Tests\\CinLocalUpdate\\") != 0) return 2;
        CinTableStorage::SetTestManagedDirectory(tables.wstring());
        InputMethodConfiguration expected, actual;
        return ParseInputConfiguration(argv[4], &expected) &&
            ReadInputConfiguration(key.c_str(), &actual) == S_OK && Same(actual, expected) &&
            BoundCandidate(actual, argv[5]) ? 0 : 1;
    }

    void ParserTests()
    {
        InputMethodConfiguration parsed;
        Check(ParseInputConfiguration(L"0 - - -", &parsed) &&
            parsed.selected == InputMethod::Easy && parsed.versions[0].empty() &&
            parsed.versions[1].empty() && parsed.versions[2].empty(),
            "codec_keeps_default_binding_format");
        const std::wstring version(32, L'A');
        Check(ParseInputConfiguration(L" \t2 " + version + L" - " + version + L"\r\n",
            &parsed) && parsed.selected == InputMethod::Generic &&
            parsed.versions[0] == version && parsed.versions[1].empty() &&
            parsed.versions[2] == version, "codec_keeps_three_binding_and_whitespace_semantics");
        std::wstring formatted;
        Check(FormatInputConfiguration(parsed, &formatted) &&
            formatted == L"2 " + version + L" - " + version,
            "codec_formats_existing_registry_wire_shape");
        for (const auto& invalid : std::vector<std::wstring>{ L"", L"3 - - -",
                L"0 - -", L"0 - - - extra", L"0 invalid - -",
                L"0 " + std::wstring(32, L'a') + L" - -",
                L"0 " + std::wstring(31, L'A') + L" - -" }) {
            const auto before = parsed;
            Check(!ParseInputConfiguration(invalid, &parsed) && Same(before, parsed),
                "codec_rejects_malformed_without_changing_result");
        }
        parsed.selected = static_cast<InputMethod>(3);
        formatted = L"unchanged";
        Check(!FormatInputConfiguration(parsed, &formatted) && formatted == L"unchanged",
            "codec_rejects_invalid_method_without_changing_output");
        parsed.selected = InputMethod::Easy;
        parsed.versions[0] = L"invalid";
        Check(!FormatInputConfiguration(parsed, &formatted) && formatted == L"unchanged",
            "codec_rejects_invalid_version_without_changing_output");
        Check(!ParseInputConfiguration(L"0 - - -", nullptr) &&
            !FormatInputConfiguration(InputMethodConfiguration{}, nullptr),
            "codec_rejects_null_outputs");
    }
}

int wmain(int argc, wchar_t** argv)
{
    using namespace KeyKeyTSF;
    namespace fs = std::filesystem;
    if (argc > 1) return wcscmp(argv[1], L"/read-binding") ? 2 :
        ReadBindingChild(argc, argv);
    ParserTests();
    Check(GetLocalCinUpdateAvailability(InputMethod::Easy) == E_ACCESSDENIED,
        "test_build_without_settings_override_cannot_access_live_settings");
    GUID identifier;
    wchar_t unique[40] = {}, temporary[MAX_PATH] = {};
    if (FAILED(CoCreateGuid(&identifier)) ||
        !StringFromGUID2(identifier, unique, ARRAYSIZE(unique)) ||
        !GetTempPathW(ARRAYSIZE(temporary), temporary)) return 1;
    const fs::path root = fs::path(temporary) / (L"OpenTPM-CinLocalUpdate-" + std::wstring(unique));
    const fs::path tables = root / L"Tables";
    if (!CreateDirectoryW(root.c_str(), nullptr) ||
        !CreateDirectoryW(tables.c_str(), nullptr)) return 1;
    settings = L"Software\\OpenTPM\\Tests\\CinLocalUpdate\\" + std::wstring(unique);
    std::fwprintf(stderr, L"isolated_directory=%ls\nisolated_settings=HKCU\\%ls\n",
        root.c_str(), settings.c_str());
    SetLocalCinUpdateTestSettings(settings);
    CinTableStorage::SetTestManagedDirectory(tables.wstring());
    const fs::path original = root / L"original.cin", replacement = root / L"replacement.cin";
    const std::string originalBytes = "%selkey 1234567890\n%chardef begin\na Original\n%chardef end\n";
    const std::string replacementBytes = "%selkey 1234567890\n%chardef begin\na Replacement\n%chardef end\n";
    Check(WriteBytes(original, originalBytes) && WriteBytes(replacement, replacementBytes),
        "create_only_synthetic_sources");
    Check(FAILED(GetLocalCinUpdateAvailability(InputMethod::Easy)) &&
        FAILED(GetLocalCinUpdateAvailability(InputMethod::Cangjie)),
        "absent_methods_are_unavailable");
    CinTableImportError importError = CinTableImportError::None;
    Check(FAILED(UpdateLocalCin(InputMethod::Easy, replacement.c_str(), &importError)),
        "cannot_update_an_uninstalled_method");
    for (auto method : { InputMethod::Easy, InputMethod::Cangjie, InputMethod::Generic })
        Check(CinTableStorage::ImportTable(method, L"", original.c_str(), &importError),
            "bootstrap_isolated_default_table");
    Check(SupportsLocalCinUpdate(InputMethod::Easy) && SupportsLocalCinUpdate(InputMethod::Cangjie) &&
        !SupportsLocalCinUpdate(InputMethod::Generic) &&
        !SupportsLocalCinUpdate(static_cast<InputMethod>(3)),
        "local_update_scope_is_only_easy_and_cangjie");

    InputMethodConfiguration configuration;
    configuration.selected = InputMethod::Generic;
    const auto bootstrapDirectories = DirectoryCount(tables);
    Check(WriteRaw(L"malformed") == ERROR_SUCCESS &&
        FAILED(UpdateLocalCin(InputMethod::Easy, replacement.c_str(), &importError)) &&
        ReadLegacyRaw() == L"malformed" && DirectoryCount(tables) == bootstrapDirectories,
        "malformed_legacy_settings_fail_closed_before_migration");
    const DWORD wrongType = 2;
    Check(WriteValue(L"InputMethods", REG_DWORD, &wrongType, sizeof(wrongType)) == ERROR_SUCCESS &&
        FAILED(UpdateLocalCin(InputMethod::Easy, replacement.c_str(), &importError)) &&
        DirectoryCount(tables) == bootstrapDirectories,
        "wrong_legacy_registry_value_type_is_rejected_before_migration");
    std::wstring legacySeed;
    Check(FormatInputConfiguration(configuration, &legacySeed) &&
        WriteRaw(legacySeed) == ERROR_SUCCESS,
        "seed_legacy_generic_selection_for_first_update_migration");
    const DWORD preference = 73;
    Check(WriteValue(L"UnrelatedPreference", REG_DWORD, &preference, sizeof(preference)) == ERROR_SUCCESS,
        "seed_unrelated_preference");
    for (auto method : { InputMethod::Easy, InputMethod::Cangjie }) {
        const unsigned index = static_cast<unsigned>(method);
        const auto before = configuration;
        Check(GetLocalCinUpdateAvailability(method) == S_OK,
            "existing_default_method_is_updatable");
        Check(DiagnoseUpdate(method, replacement.c_str(), &importError, "default") == S_OK &&
            importError == CinTableImportError::None, "default_binding_update_succeeds");
        configuration = ReadConfiguration();
        auto expected = before;
        expected.versions[index] = configuration.versions[index];
        Check(Same(configuration, expected) && !configuration.versions[index].empty() &&
            ValidTableVersion(configuration.versions[index]),
            "new_guid_binding_preserves_generic_selection_and_other_slots");
        Check(TableContains(method, configuration.versions[index], L"Replacement") &&
            TableContains(method, before.versions[index], L"Original"),
            "new_binding_uses_replacement_and_preserves_default_encrypted_pair");
    }
    const auto firstUpdated = configuration;
    Check(ReadLegacyRaw() == legacySeed,
        "successful_update_does_not_write_a_private_registry_version");
    Check(WriteRaw(L"0 - - -") == ERROR_SUCCESS && Same(ReadConfiguration(), firstUpdated),
        "shared_binding_overrides_stale_host_registry_after_update");
    const std::wstring readerSettings = settings + L"\\OtherHost";
    const auto writerSettings = settings;
    settings = readerSettings;
    const bool seededReader = WriteRaw(L"1 - - -") == ERROR_SUCCESS;
    settings = writerSettings;
    Check(seededReader && IndependentReader(tables, readerSettings, firstUpdated, L"Replacement"),
        "independent_reader_uses_shared_new_table_despite_different_host_registry");
    for (auto method : { InputMethod::Easy, InputMethod::Cangjie }) {
        const unsigned index = static_cast<unsigned>(method);
        const auto before = configuration;
        Check(DiagnoseUpdate(method, original.c_str(), &importError, "nonempty") == S_OK,
            "nonempty_immutable_binding_update_succeeds");
        configuration = ReadConfiguration();
        auto expected = before;
        expected.versions[index] = configuration.versions[index];
        Check(Same(configuration, expected) && !configuration.versions[index].empty() &&
            configuration.versions[index] != before.versions[index],
            "nonempty_binding_is_replaced_by_another_immutable_guid");
        Check(TableContains(method, configuration.versions[index], L"Original") &&
            TableContains(method, before.versions[index], L"Replacement"),
            "prior_immutable_pair_remains_readable");
    }
    const auto stable = configuration;
    const auto stableText = ReadRaw();
    const auto stableDirectories = DirectoryCount(tables);
    Check(UpdateLocalCin(InputMethod::Generic, replacement.c_str(), &importError) == E_INVALIDARG &&
        ReadRaw() == stableText && DirectoryCount(tables) == stableDirectories &&
        TableContains(InputMethod::Generic, L"", L"Original"),
        "generic_update_is_rejected_without_any_table_or_binding_change");

    Check(IndependentReader(tables, readerSettings, stable, L"Original"),
        "independent_reader_sees_replacement_of_shared_version");
    Check(WriteRaw(L"malformed") == ERROR_SUCCESS && Same(ReadConfiguration(), stable),
        "malformed_host_registry_cannot_override_present_shared_binding");
    fs::path bindingFile;
    for (const auto& entry : fs::directory_iterator(tables))
        if (entry.path().filename().wstring().find(L"InputMethods-") == 0 &&
            entry.path().extension() == L".dat") bindingFile = entry.path();
    const auto bindingBytes = ReadBytes(bindingFile);
    Check(!bindingFile.empty() && !bindingBytes.empty(), "locate_only_isolated_shared_binding");
    Check(WriteBytes(bindingFile, "malformed") &&
        FAILED(UpdateLocalCin(InputMethod::Easy, replacement.c_str(), &importError)) &&
        ReadRaw() == L"<unavailable>" && DirectoryCount(tables) == stableDirectories,
        "malformed_shared_binding_fails_closed_without_legacy_fallback_or_new_table");
    Check(WriteBytes(bindingFile, bindingBytes) && Same(ReadConfiguration(), stable),
        "restore_only_isolated_valid_shared_binding");
    const fs::path badUtf8 = root / L"bad-utf8.cin", invalid = root / L"invalid.cin";
    const fs::path longLine = root / L"long-line.cin", wrongExtension = root / L"wrong.txt";
    const fs::path empty = root / L"empty.cin", directorySource = root / L"directory.cin";
    Check(WriteBytes(badUtf8, std::string("\xff", 1)) && WriteBytes(invalid, "%chardef begin\nbroken\n") &&
        WriteBytes(longLine, "%chardef begin\na " + std::string(64 * 1024, 'x') + "\n%chardef end\n") &&
        WriteBytes(wrongExtension, replacementBytes) && WriteBytes(empty, "") &&
        CreateDirectoryW(directorySource.c_str(), nullptr), "create_invalid_synthetic_sources");
    for (const auto& source : { badUtf8, invalid, longLine, wrongExtension, empty,
            directorySource, root / L"missing.cin" }) {
        Check(FAILED(UpdateLocalCin(InputMethod::Easy, source.c_str(), &importError)) &&
            importError == CinTableImportError::InvalidSource && ReadRaw() == stableText &&
            DirectoryCount(tables) == stableDirectories,
            "invalid_source_rejected_without_changing_bindings_or_leaving_new_directory");
    }
    Check(UpdateLocalCin(InputMethod::Easy, nullptr, &importError) == E_INVALIDARG &&
        UpdateLocalCin(InputMethod::Easy, L"", &importError) == E_INVALIDARG && ReadRaw() == stableText,
        "null_and_empty_sources_are_rejected");
    const fs::path link = root / L"source-link.cin";
    if (CreateSymbolicLinkW(link.c_str(), replacement.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
        Check(FAILED(UpdateLocalCin(InputMethod::Easy, link.c_str(), &importError)) &&
            importError == CinTableImportError::InvalidSource && ReadRaw() == stableText &&
            DirectoryCount(tables) == stableDirectories,
            "reparse_point_source_rejected_without_publishing");
        Check(DeleteFileW(link.c_str()) != FALSE, "remove_only_owned_test_symlink");
    }
    else {
        ++skipped;
        std::printf("SKIP reparse_point_source_fixture_unavailable error=%lu\n", GetLastError());
    }

    callbackConfiguration = stable;
    callbackConfiguration.selected = InputMethod::Cangjie;
    callbackConfiguration.versions[1] = firstUpdated.versions[1];
    callbackCalls = 0;
    SetLocalCinUpdateTestBeforePublish(ChangeConfiguration);
    Check(DiagnoseUpdate(InputMethod::Easy, replacement.c_str(), &importError, "merge_other") == S_OK &&
        callbackCalls == 1 && callbackStatus == ERROR_SUCCESS,
        "publish_merges_latest_unrelated_configuration_change");
    SetLocalCinUpdateTestBeforePublish(nullptr);
    configuration = ReadConfiguration();
    callbackConfiguration.versions[0] = configuration.versions[0];
    Check(Same(configuration, callbackConfiguration) &&
        TableContains(InputMethod::Easy, configuration.versions[0], L"Replacement"),
        "latest_selected_method_and_other_binding_are_not_overwritten");

    const auto beforeConflict = configuration;
    const auto conflictDirectories = DirectoryCount(tables);
    callbackConfiguration = beforeConflict;
    callbackConfiguration.versions[0] = stable.versions[0];
    callbackCalls = 0;
    SetLocalCinUpdateTestBeforePublish(ChangeConfiguration);
    Check(UpdateLocalCin(InputMethod::Easy, original.c_str(), &importError) ==
        HRESULT_FROM_WIN32(ERROR_RETRY) &&
        callbackCalls == 1 && callbackStatus == ERROR_SUCCESS,
        "changed_target_binding_rejects_update");
    SetLocalCinUpdateTestBeforePublish(nullptr);
    Check(Same(ReadConfiguration(), callbackConfiguration) &&
        DirectoryCount(tables) == conflictDirectories,
        "conflicting_target_wins_and_unpublished_guid_is_cleaned_up");

    Check(WriteConfiguration(stable), "seed_guarded_publication_conflict_test");
    callbackConfiguration = stable;
    callbackConfiguration.selected = InputMethod::Easy;
    callbackConfiguration.versions[1] = firstUpdated.versions[1];
    callbackCalls = 0;
    SetLocalCinUpdateTestBeforeCommit(ChangeConfiguration);
    Check(UpdateLocalCin(InputMethod::Easy, replacement.c_str(), &importError) ==
        HRESULT_FROM_WIN32(ERROR_RETRY) &&
        callbackCalls == 1 && callbackStatus == ERROR_SUCCESS,
        "input_methods_change_before_guarded_publication_returns_retry");
    SetLocalCinUpdateTestBeforeCommit(nullptr);
    Check(Same(ReadConfiguration(), callbackConfiguration) &&
        DirectoryCount(tables) == conflictDirectories,
        "guarded_conflict_preserves_concurrent_writer_and_removes_unpublished_pair");
    Check(WriteConfiguration(stable), "seed_unrelated_preference_conflict_test");
    callbackCalls = 0;
    SetLocalCinUpdateTestBeforeCommit(ChangeOtherPreference);
    Check(UpdateLocalCin(InputMethod::Easy, replacement.c_str(), &importError) == S_OK &&
        callbackCalls == 1 && callbackStatus == ERROR_SUCCESS &&
        DirectoryCount(tables) == conflictDirectories + 1,
        "unrelated_preference_write_does_not_block_target_update");
    SetLocalCinUpdateTestBeforeCommit(nullptr);
    configuration = ReadConfiguration();
    auto preferenceUpdateExpected = stable;
    preferenceUpdateExpected.versions[0] = configuration.versions[0];
    Check(Same(configuration, preferenceUpdateExpected) &&
        !configuration.versions[0].empty() && configuration.versions[0] != stable.versions[0] &&
        TableContains(InputMethod::Easy, configuration.versions[0], L"Replacement"),
        "preference_concurrency_preserves_selection_and_only_updates_target_binding");
    DWORD actual = 0, size = sizeof(actual);
    Check(RegGetValueW(HKEY_CURRENT_USER, settings.c_str(), L"UnrelatedPreference",
        RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &actual, &size) == ERROR_SUCCESS &&
        actual == preference, "existing_personal_preference_is_unchanged");
    actual = 0;
    size = sizeof(actual);
    Check(RegGetValueW(HKEY_CURRENT_USER, settings.c_str(), L"ConcurrentPreference",
        RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &actual, &size) == ERROR_SUCCESS &&
        actual == 91, "concurrent_preference_write_is_retained");

    const auto currentForCas = configuration;
    const auto textForCas = ReadRaw();
    auto desiredForCas = currentForCas;
    desiredForCas.versions[1] = firstUpdated.versions[1];
    auto staleForCas = currentForCas;
    staleForCas.selected = InputMethod::Easy;
    Check(WriteInputConfiguration(settings.c_str(), desiredForCas, &staleForCas) ==
        HRESULT_FROM_WIN32(ERROR_RETRY) && ReadRaw() == textForCas,
        "shared_writer_rejects_stale_expected_configuration_without_overwrite");
    Check(WriteInputConfiguration(settings.c_str(), desiredForCas, &currentForCas) == S_OK &&
        Same(ReadConfiguration(), desiredForCas),
        "shared_writer_accepts_current_expected_and_preserves_all_other_fields");
    actual = 0;
    size = sizeof(actual);
    Check(RegGetValueW(HKEY_CURRENT_USER, settings.c_str(), L"UnrelatedPreference",
        RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &actual, &size) == ERROR_SUCCESS &&
        actual == preference, "shared_writer_does_not_overwrite_other_settings");
    Check(ReadBytes(original) == originalBytes && ReadBytes(replacement) == replacementBytes,
        "external_original_sources_are_byte_for_byte_unchanged");
    bool encryptedOnly = true;
    for (const auto& entry : fs::recursive_directory_iterator(tables))
        if (entry.is_regular_file() && entry.path().extension() == L".cin") encryptedOnly = false;
    Check(encryptedOnly, "managed_store_never_contains_plaintext_cin_files");
    Check(RegDeleteTreeW(HKEY_CURRENT_USER, settings.c_str()) == ERROR_SUCCESS,
        "remove_only_unique_test_registry_subtree");
    SetLocalCinUpdateTestSettings(L"");
    CinTableStorage::SetTestManagedDirectory(L"");
    std::printf("cases=%d failures=%d skipped=%d\n", cases, failures, skipped);
    return failures ? 1 : 0;
}
