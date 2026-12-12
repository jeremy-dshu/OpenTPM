#ifndef OPENTPM_STANDARD_INSTALL
#define OPENTPM_STANDARD_INSTALL
#endif
#include "TsfErrorSound.cpp"
#include "CinTableStorage.h"
#include <fstream>
#include <iostream>

HINSTANCE g_moduleInstance = nullptr;

namespace
{
    namespace fs = std::filesystem;
    unsigned checks = 0, failures = 0;
    std::wstring played;
    void Check(bool condition, const char* name)
    {
        ++checks;
        if (!condition) { ++failures; std::cerr << "FAILED " << name << '\n'; }
    }
    void RecordPlayback(const std::wstring& path) { played = path; }
    HRESULT CancelPicker(IFileOpenDialog*) { return HRESULT_FROM_WIN32(ERROR_CANCELLED); }
    HRESULT AcceptPicker(IFileOpenDialog*) { return S_OK; }
    std::vector<BYTE> Bytes(const fs::path& path)
    {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot read fixture audio");
        const DWORD size = GetFileSize(file, nullptr);
        std::vector<BYTE> bytes(size);
        DWORD read = 0;
        const BOOL success = ReadFile(file, bytes.data(), size, &read, nullptr);
        CloseHandle(file);
        if (!success || read != size) throw std::runtime_error("Incomplete fixture audio");
        return bytes;
    }
}

int wmain(int count, wchar_t* arguments[])
{
    using namespace KeyKeyTSF;
    if (count != 2 || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 2;
    wchar_t temporary[MAX_PATH] = {}, windows[MAX_PATH] = {}, identifier[40] = {};
    GUID identity = {};
    if (!GetTempPathW(ARRAYSIZE(temporary), temporary) ||
        !GetWindowsDirectoryW(windows, ARRAYSIZE(windows)) || FAILED(CoCreateGuid(&identity)) ||
        !StringFromGUID2(identity, identifier, ARRAYSIZE(identifier))) return 2;
    const fs::path fixture = fs::path(temporary) / (std::wstring(L"OpenTPM-SoundPathTest-") + identifier);
    const std::wstring registry = std::wstring(L"Software\\OpenTPM\\SoundPathTests\\") + identifier;
    try {
        if (!CreateDirectoryW(fixture.c_str(), nullptr)) throw std::runtime_error("Fixture already exists");
        const fs::path personal = fixture / L"LocalAppData" / L"OpenTPM";
        fs::create_directories(personal / L"effect");
        const fs::path audioRoot = fixture / L"LocalAppData" / L"o_tpm";
        const fs::path expected = fixture / L"LocalAppData" / L"o_tpm";
        Check(audioRoot == expected, "audio_root_is_o_tpm");
        Check(InstallLayout::EnsurePersonalDirectories(audioRoot), "new_audio_and_dictionary_directories_are_created");
        Check(InstallLayout::PersonalRoot().filename() == L"o_tpm", "production_personal_root_is_o_tpm");
        Check(ErrorSound::Directory() == (InstallLayout::PersonalRoot() / L"effect").wstring(),
            "production_audio_directory_uses_unified_root_before_test_override");
        const fs::path destination = audioRoot / L"effect";
        const fs::path cin = fixture / L"external.cin";
        const std::string table = "%ename path-test\n%cname path-test\n%selkey 1234567890\n%keyname begin\na A\n%keyname end\n%chardef begin\na A\n%chardef end\n";
        { std::ofstream output(cin, std::ios::binary); output << table; }
        CinTableStorage::SetTestManagedDirectory(audioRoot.wstring());
        for (InputMethod method : { InputMethod::Easy, InputMethod::Cangjie, InputMethod::Generic }) {
            Check(CinTableStorage::ImportTable(method, L"", cin.c_str()), "cin_import_uses_new_managed_root");
            std::wstring encrypted, key, content;
            Check(CinTableStorage::GetManagedTablePath(method, L"", &encrypted) &&
                CinTableStorage::GetManagedKeyPath(method, L"", &key) &&
                fs::path(encrypted) == audioRoot / InstallLayout::MethodDirectory(method) / L"active.cin.enc" &&
                fs::path(key) == audioRoot / InstallLayout::MethodDirectory(method) / L"active.key.dpapi",
                "dictionary_and_key_paths_use_o_tpm_for_each_method");
            Check(CinTableStorage::ReadManagedTable(method, L"", &content) &&
                content == std::wstring(table.begin(), table.end()) &&
                !fs::exists(fs::path(encrypted).parent_path() / L"active.cin"),
                "imported_dictionary_decrypts_without_creating_plaintext_managed_copy");
        }
        const fs::path program = fixture / L"Program";
#if defined(_WIN64)
        const fs::path architecture = program / L"x64";
#else
        const fs::path architecture = program / L"x86";
#endif
        fs::create_directories(architecture);
        fs::create_directory(program / L"effect");
        const fs::path dll = architecture / L"KeyKeyTSF.dll";
        fs::copy_file(arguments[1], dll);
        g_moduleInstance = LoadLibraryW(dll.c_str());
        if (!g_moduleInstance) throw std::runtime_error("Cannot load isolated production DLL");
        const fs::path defaultSound = program / L"effect" / L"Windows Critical Stop.wav";
        fs::copy_file(fs::path(windows) / L"Media" / defaultSound.filename(), defaultSound);
        const auto original = Bytes(defaultSound);
        const fs::path source = fixture / L"user-selected.wav";
        fs::copy_file(defaultSound, source);
        ErrorSound::SetTestStorage(destination.wstring(), registry);
        ErrorSound::SetTestPlayback(RecordPlayback);
        Check(ErrorSound::SetEnabled(false), "user_disabled_state_saved_in_isolated_registry");
        ErrorSound::SetTestPicker(AcceptPicker, source.wstring());
        Check(ErrorSound::ChooseFile(nullptr, true) == S_OK,
            "changing_audio_through_picker_performs_real_shell_copy_without_showing_picker");
        const std::wstring first = ErrorSound::FileName();
        Check(Bytes(destination / first) == original && Bytes(source) == original,
            "chosen_audio_is_copied_to_o_tpm_effect_and_source_is_unchanged");
        Check(!fs::exists(personal / L"effect" / first), "new_import_never_writes_legacy_sound_directory");
        Check(!ErrorSound::Enabled(), "changing_audio_preserves_disabled_setting");
        ErrorSound::SetTestPicker(AcceptPicker, source.wstring());
        Check(ErrorSound::ChooseFile(nullptr, true) == S_OK && ErrorSound::FileName() != first
            && Bytes(destination / first) == original, "same_filename_creates_new_copy_without_overwriting");
        const std::wstring selected = ErrorSound::FileName();
        ErrorSound::SetTestPicker(CancelPicker);
        Check(ErrorSound::ChooseFile(nullptr, true) == S_OK && ErrorSound::FileName() == selected,
            "cancelled_change_preserves_previous_managed_copy");
        fs::remove(source);
        Check(ErrorSound::SetEnabled(true), "enable_isolated_playback_probe");
        ErrorSound sound;
        sound.Update(true);
        Check(played == (destination / selected).wstring() && Bytes(played) == original,
            "playback_reads_managed_copy_after_external_source_is_removed");
        sound.Reset();
        Check(ErrorSound::UseDefault(), "default_audio_remains_available_from_program_directory");
        sound.Update(true);
        Check(played == defaultSound.wstring() && Bytes(defaultSound) == original,
            "default_playback_still_reads_unchanged_program_effect_directory");
        ErrorSound::SetTestPlayback(nullptr);
        ErrorSound::SetTestPicker(nullptr);
        ErrorSound::SetTestStorage({}, {});
        CinTableStorage::SetTestManagedDirectory({});
    }
    catch (const std::exception& error) { ++failures; std::cerr << error.what() << '\n'; }
    if (g_moduleInstance) { FreeLibrary(g_moduleInstance); g_moduleInstance = nullptr; }
    if (registry.find(L"Software\\OpenTPM\\SoundPathTests\\{") == 0)
        RegDeleteTreeW(HKEY_CURRENT_USER, registry.c_str());
    if (fixture.parent_path() == fs::path(temporary) &&
        fixture.filename().wstring().find(L"OpenTPM-SoundPathTest-{") == 0 && InstallLayout::SafeDirectory(fixture)) {
        std::error_code error;
        fs::remove_all(fixture, error);
        if (error) ++failures;
    }
    CoUninitialize();
    std::cout << "Production sound path: cases=" << checks << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
