// Isolated Shell copy/settings tests. No registration, installed files, or audio playback.
#include "TsfErrorSound.h"
#include <shlobj.h>
#include <winioctl.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;
namespace
{
    unsigned cases = 0, failures = 0;
    unsigned pickerCalls = 0;
    bool pickerConfiguration = false;
    bool libraryPicker = false;
    HRESULT pickerResult = HRESULT_FROM_WIN32(ERROR_CANCELLED);
    unsigned warnings = 0;
    void Check(bool passed, const char* name)
    {
        ++cases;
        if (!passed) ++failures;
        std::printf("case=%s passed=%d\n", name, passed);
    }
    std::string Bytes(const fs::path& path)
    {
        std::ifstream stream(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), {});
    }
    bool Junction(const fs::path& path, const fs::path& target)
    {
        fs::create_directory(path);
        struct {
            DWORD tag;
            WORD size, reserved, substituteOffset, substituteLength, printOffset, printLength;
            wchar_t name[MAX_PATH + 16];
        } data = {};
        const std::wstring name = L"\\??\\" + target.wstring();
        if (name.size() + 2 > ARRAYSIZE(data.name)) return false;
        data.tag = IO_REPARSE_TAG_MOUNT_POINT;
        data.substituteLength = static_cast<WORD>(name.size() * sizeof(wchar_t));
        data.printOffset = data.substituteLength + sizeof(wchar_t);
        data.size = 8 + data.substituteLength + 2 * sizeof(wchar_t);
        wcscpy_s(data.name, name.c_str());
        HANDLE directory = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        DWORD returned = 0;
        const bool created = directory != INVALID_HANDLE_VALUE && DeviceIoControl(directory,
            FSCTL_SET_REPARSE_POINT, &data, data.size + 8, nullptr, 0, &returned, nullptr);
        if (directory != INVALID_HANDLE_VALUE) CloseHandle(directory);
        return created;
    }
    HRESULT PickSound(IFileOpenDialog* dialog)
    {
        ++pickerCalls;
        IShellItem* folder = nullptr;
        PWSTR selected = nullptr, desktop = nullptr;
        FILEOPENDIALOGOPTIONS options = {};
        const DWORD expected = FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST |
            FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT;
        const bool expectedFolder = libraryPicker ||
            SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktop));
        const std::wstring initial = libraryPicker ? KeyKeyTSF::ErrorSound::Directory() :
            desktop ? desktop : L"";
        pickerConfiguration = expectedFolder && SUCCEEDED(dialog->GetOptions(&options)) &&
            (options & expected) == expected && SUCCEEDED(dialog->GetFolder(&folder)) &&
            SUCCEEDED(folder->GetDisplayName(SIGDN_FILESYSPATH, &selected)) &&
            !_wcsicmp(selected, initial.c_str());
        CoTaskMemFree(selected);
        CoTaskMemFree(desktop);
        if (folder) folder->Release();
        return pickerResult;
    }
    LRESULT CALLBACK CloseWarning(int code, WPARAM wParam, LPARAM lParam)
    {
        if (code == HCBT_ACTIVATE) {
            const HWND window = reinterpret_cast<HWND>(wParam);
            wchar_t title[32] = {};
            GetWindowTextW(window, title, ARRAYSIZE(title));
            if (!wcscmp(title, L"OpenTPM")) {
                ++warnings;
                PostMessageW(window, WM_COMMAND, IDOK, 0);
            }
        }
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }
    bool Probe(const std::wstring& directory, const std::wstring& registry,
        const std::wstring& name, bool enabled)
    {
        wchar_t executable[32768] = {};
        if (!GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable))) return false;
        std::wstring command = L"\"" + std::wstring(executable) + L"\" --probe \"" +
            directory + L"\" \"" + registry + L"\" \"" + name + L"\" " + (enabled ? L"1" : L"0");
        STARTUPINFOW startup = { sizeof(startup) };
        PROCESS_INFORMATION process = {};
        if (!CreateProcessW(executable, &command[0], nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) return false;
        CloseHandle(process.hThread);
        DWORD result = 2;
        const DWORD wait = WaitForSingleObject(process.hProcess, 5000);
        if (wait == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &result);
        else { TerminateProcess(process.hProcess, 2); WaitForSingleObject(process.hProcess, 1000); }
        CloseHandle(process.hProcess);
        return wait == WAIT_OBJECT_0 && result == 0;
    }
}

int wmain(int argc, wchar_t** argv)
{
    using KeyKeyTSF::ErrorSound;
    const std::wstring prefix = L"Software\\OpenTPM\\Tests\\SoundImport-";
    if (argc == 6 && !wcscmp(argv[1], L"--probe")) {
        if (std::wstring(argv[3]).find(prefix) != 0 ||
            (wcscmp(argv[5], L"0") && wcscmp(argv[5], L"1"))) return 2;
        ErrorSound::SetTestStorage(argv[2], argv[3]);
        return ErrorSound::FileName() == argv[4] &&
            ErrorSound::Enabled() == !wcscmp(argv[5], L"1") ? 0 : 1;
    }
    if ((argc != 2 && argc != 3) || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 2;
    wchar_t temp[MAX_PATH] = {}, windows[MAX_PATH] = {};
    if (!GetTempPathW(MAX_PATH, temp) || !GetWindowsDirectoryW(windows, MAX_PATH)) return 2;
    const std::wstring suffix = std::to_wstring(GetCurrentProcessId()) + L"-" +
        std::to_wstring(GetTickCount64());
    const fs::path root = fs::path(temp) / (L"OpenTPM-SoundImportTest-" + suffix);
    const fs::path source = root / L"source", destination = root / L"soundeffect";
    const std::wstring registry = prefix + suffix;
    if (fs::exists(root)) return 2;
    fs::create_directories(source);
    fs::create_directory(destination);
    const fs::path defaultSound = destination / L"Windows Critical Stop.wav";
    fs::copy_file(fs::path(windows) / L"Media\\Windows Critical Stop.wav", defaultSound);
    fs::copy_file(defaultSound, source / defaultSound.filename());
    fs::copy_file(argv[1], source / L"自訂提示音.mp3");
    fs::copy_file(defaultSound, source / L"wrong.mp3");
    const std::string originalDefault = Bytes(defaultSound);
    ErrorSound::SetTestStorage(destination.wstring(), registry);
    Check(ErrorSound::Enabled() && ErrorSound::IsDefault(), "initial_sound_is_enabled_and_default");
    Check(!ErrorSound::HasCustomFiles(), "default_only_library_disables_selection");
    fs::copy_file(defaultSound, destination / L"notes.txt");
    fs::create_directory(destination / L"folder.wav");
    Check(!ErrorSound::HasCustomFiles(), "non_audio_files_and_directories_do_not_enable_selection");
    fs::remove(destination / L"notes.txt");
    fs::remove(destination / L"folder.wav");

    ErrorSound::SetTestPicker(PickSound);
    for (bool chinese : { false, true }) {
        Check(ErrorSound::ChooseFile(nullptr, chinese) == S_OK && pickerConfiguration,
            "picker_starts_at_actual_desktop_and_requires_existing_audio_file");
        Check(ErrorSound::Enabled() && ErrorSound::IsDefault(), "picker_cancel_preserves_settings");
    }
    Check(pickerCalls == 2, "both_localized_picker_paths_checked_without_ui_or_uac");
    libraryPicker = true;
    for (bool chinese : { false, true }) {
        Check(ErrorSound::ChooseFile(nullptr, chinese, true) == S_OK && pickerConfiguration,
            "library_picker_starts_in_protected_sound_folder_with_existing_file_options");
        Check(ErrorSound::Enabled() && ErrorSound::IsDefault(), "library_cancel_preserves_default_and_switch");
    }
    ErrorSound::SetTestPicker(nullptr);

    Check(ErrorSound::SetEnabled(false), "disabled_before_custom_import");
    const fs::path mp3 = source / L"自訂提示音.mp3";
    Check(ErrorSound::Import(nullptr, mp3.wstring()) == S_OK, "actual_shell_copy_imports_valid_mp3");
    const std::wstring firstName = ErrorSound::FileName();
    Check(!ErrorSound::Enabled() && !ErrorSound::IsDefault() &&
        Bytes(destination / firstName) == Bytes(mp3), "custom_sound_changes_file_but_never_enables_sound");
    Check(ErrorSound::HasCustomFiles(), "imported_custom_audio_enables_library_selection");
    Check(Probe(destination.wstring(), registry, firstName, false), "disabled_custom_selection_persists_in_new_process");
    const std::string firstBytes = Bytes(destination / firstName);
    Check(ErrorSound::Import(nullptr, mp3.wstring()) == S_OK &&
        ErrorSound::FileName() != firstName && Bytes(destination / firstName) == firstBytes &&
        !ErrorSound::Enabled(), "same_filename_gets_new_copy_without_overwriting_or_enabling");
    Check(ErrorSound::UseDefault() && ErrorSound::IsDefault() && !ErrorSound::Enabled(),
        "restore_default_preserves_disabled_state");
    Check(Bytes(destination / firstName) == firstBytes, "restore_default_keeps_custom_file");
    Check(ErrorSound::Import(nullptr, (source / defaultSound.filename()).wstring()) == S_OK &&
        !ErrorSound::IsDefault() && Bytes(defaultSound) == originalDefault && !ErrorSound::Enabled(),
        "custom_file_named_like_default_cannot_overwrite_default");
    const std::wstring disabledName = ErrorSound::FileName();
    Check(ErrorSound::SetEnabled(true) && ErrorSound::FileName() == disabledName,
        "enable_does_not_change_custom_file_selection");
    Check(ErrorSound::Import(nullptr, mp3.wstring()) == S_OK && ErrorSound::Enabled(),
        "custom_import_preserves_enabled_state");
    const std::wstring currentName = ErrorSound::FileName();
    Check(!ErrorSound::IsDefault() && Probe(destination.wstring(), registry, currentName, true),
        "enabled_custom_selection_persists_in_new_process");
    for (bool enabled : { false, true }) {
        Check(ErrorSound::SetEnabled(enabled), "set_switch_before_cancelled_copy");
        for (const HRESULT failed : { HRESULT_FROM_WIN32(ERROR_CANCELLED), E_ACCESSDENIED }) {
            ErrorSound::SetTestCopyFailure(failed);
            Check(ErrorSound::Import(nullptr, mp3.wstring()) == failed &&
                ErrorSound::FileName() == currentName && ErrorSound::Enabled() == enabled,
                "cancelled_or_failed_copy_preserves_previous_settings");
        }
    }
    ErrorSound::SetTestCopyFailure(S_OK);
    Check(FAILED(ErrorSound::Import(nullptr, (source / L"wrong.mp3").wstring())) &&
        ErrorSound::FileName() == currentName && ErrorSound::Enabled(),
        "disguised_audio_is_rejected_before_copy_and_preserves_settings");
    Check(FAILED(ErrorSound::Import(nullptr, L"relative.wav")) &&
        FAILED(ErrorSound::Import(nullptr, L"missing.wav")), "non_absolute_import_paths_rejected");
    Check(ErrorSound::UseDefault() && ErrorSound::Enabled() && ErrorSound::IsDefault(),
        "restore_default_preserves_enabled_state");

    const auto entryCount = std::distance(fs::directory_iterator(destination), fs::directory_iterator());
    pickerResult = S_OK;
    ErrorSound::SetTestCopyFailure(E_ACCESSDENIED);
    for (bool enabled : { false, true }) {
        for (bool chinese : { false, true }) {
            Check(ErrorSound::SetEnabled(enabled), "set_switch_before_library_selection");
            ErrorSound::SetTestPicker(PickSound, (destination / firstName).wstring());
            Check(ErrorSound::ChooseFile(nullptr, chinese, true) == S_OK && pickerConfiguration &&
                ErrorSound::FileName() == firstName && ErrorSound::Enabled() == enabled,
                "existing_unicode_audio_selected_without_copy_or_enable_change");
            Check(Probe(destination.wstring(), registry, firstName, enabled),
                "library_selection_persists_in_new_process");
            Check(std::distance(fs::directory_iterator(destination), fs::directory_iterator()) == entryCount &&
                Bytes(destination / firstName) == firstBytes && Bytes(defaultSound) == originalDefault,
                "library_selection_preserves_file_count_and_existing_bytes");
            pickerResult = HRESULT_FROM_WIN32(ERROR_CANCELLED);
            Check(ErrorSound::ChooseFile(nullptr, chinese, true) == S_OK &&
                ErrorSound::FileName() == firstName && ErrorSound::Enabled() == enabled,
                "library_cancel_preserves_custom_source_and_switch");
            pickerResult = S_OK;
            ErrorSound::SetTestPicker(PickSound, defaultSound.wstring());
            Check(ErrorSound::ChooseFile(nullptr, chinese, true) == S_OK &&
                ErrorSound::IsDefault() && ErrorSound::Enabled() == enabled,
                "selecting_actual_default_file_uses_default_source_without_switch_change");
        }
    }
    ErrorSound::SetTestPicker(PickSound, (destination / firstName).wstring());
    Check(ErrorSound::ChooseFile(nullptr, true, true) == S_OK, "restore_custom_before_invalid_selection");
    fs::copy_file(source / L"wrong.mp3", destination / L"wrong.mp3");
    const HHOOK warningHook = SetWindowsHookExW(WH_CBT, CloseWarning, nullptr, GetCurrentThreadId());
    if (!warningHook) return 2;
    for (const auto& invalid : { mp3, destination / L"wrong.mp3", destination / L"missing.wav",
        destination / L"..\\source\\自訂提示音.mp3", destination / L"Windows Critical Stop.wav:stream" }) {
        ErrorSound::SetTestPicker(PickSound, invalid.wstring());
        Check(FAILED(ErrorSound::ChooseFile(nullptr, true, true)) && ErrorSound::FileName() == firstName &&
            ErrorSound::Enabled(), "invalid_or_outside_library_selection_preserves_previous_settings");
    }
    fs::remove(destination / L"wrong.mp3");
    Check(warnings == 5, "invalid_library_selection_shows_warning_without_requesting_copy");
    Check(ErrorSound::UseDefault(), "restore_default_after_library_tests");
    ErrorSound::SetTestPicker(nullptr);
    ErrorSound::SetTestCopyFailure(S_OK);
    const fs::path junction = root / L"redirected";
    const bool linked = Junction(junction, source);
    Check(linked, "owned_source_junction_created_without_elevation");
    Check(linked && FAILED(ErrorSound::Import(nullptr,
        (junction / defaultSound.filename()).wstring())) && ErrorSound::IsDefault() &&
        ErrorSound::Enabled(), "source_junction_rejected_without_changing_settings");
    ErrorSound::SetTestStorage(junction.wstring(), registry);
    Check(!ErrorSound::HasCustomFiles(), "redirected_library_is_not_offered_for_selection");
    Check(FAILED(ErrorSound::ChooseFile(nullptr, true, true)) && ErrorSound::IsDefault() &&
        ErrorSound::Enabled(), "redirected_library_picker_rejected_without_changing_settings");
    ErrorSound::SetTestStorage(destination.wstring(), registry);
    UnhookWindowsHookEx(warningHook);
    Check(fs::remove(junction), "only_owned_junction_removed_without_touching_target");
    if (argc == 3) {
        const fs::path desktopSound(argv[2]);
        // Match modern TSF hosts instead of relying on the test EXE's cloud-file
        // compatibility mode, which can disguise OneDrive reparse attributes.
        const auto compatibility = reinterpret_cast<CHAR (NTAPI*)(CHAR)>(GetProcAddress(
            GetModuleHandleW(L"ntdll.dll"), "RtlSetThreadPlaceholderCompatibilityMode"));
        const CHAR previous = compatibility ? compatibility(2) : static_cast<CHAR>(-1);
        Check(previous >= 0, "test_thread_explicitly_exposes_cloud_placeholders");
        Check((GetFileAttributesW(desktopSound.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) != 0,
            "actual_onedrive_source_exposes_reparse_attribute");
        const std::string desktopBytes = Bytes(desktopSound);
        Check(!desktopBytes.empty() && ErrorSound::Import(nullptr, desktopSound.wstring()) == S_OK &&
            !ErrorSound::IsDefault() && ErrorSound::Enabled() &&
            Bytes(destination / ErrorSound::FileName()) == desktopBytes &&
            Bytes(desktopSound) == desktopBytes, "actual_onedrive_desktop_sound_imported_without_modifying_source");
        Check(ErrorSound::UseDefault() && ErrorSound::IsDefault() && ErrorSound::Enabled(),
            "restore_default_after_onedrive_import");
        Check(previous >= 0 && compatibility(previous) >= 0, "test_thread_cloud_mode_restored");
    }
    Check(Bytes(defaultSound) == originalDefault && Bytes(mp3) == firstBytes,
        "default_and_original_source_files_preserved_byte_for_byte");

    const LSTATUS removed = RegDeleteKeyExW(HKEY_CURRENT_USER, registry.c_str(), KEY_WOW64_64KEY, 0);
    Check(removed == ERROR_SUCCESS, "only_isolated_settings_removed");
    ErrorSound::SetTestStorage({}, {});
    for (const fs::path& folder : { source, destination }) {
        for (const auto& entry : fs::directory_iterator(folder)) fs::remove(entry.path());
        fs::remove(folder);
    }
    Check(fs::remove(root), "only_owned_test_files_removed");
    CoUninitialize();
    std::printf("sound_import_cases=%u failures=%u actual_audio_played=0 protected_files_modified=0\n", cases, failures);
    return failures ? 1 : 0;
}
