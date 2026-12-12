#include "TsfErrorSound.h"
#include "CompositionHintWindow.h"
#include "CinTableEngine.h"
#include "CinTableStorage.h"
#include <objbase.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

HINSTANCE g_moduleInstance = nullptr;
namespace fs = std::filesystem;
namespace
{
    std::vector<std::wstring> played;
    DWORD playbackThread = 0;
    HANDLE decodeReady = nullptr, decodeContinue = nullptr;
    void RecordPlayback(const std::wstring& path)
    { played.push_back(path); playbackThread = GetCurrentThreadId(); }
    void PauseBeforeDecode()
    { SetEvent(decodeReady); WaitForSingleObject(decodeContinue, 5000); }
}
namespace KeyKeyTSF
{
    bool CinTableStorage::GetManagedTablePath(std::wstring*) { return false; }
    bool CinTableStorage::ImportTable(const wchar_t*) { return false; }
    bool CinTableStorage::ReadManagedTable(std::wstring*, CinTableRevision*) { return false; }
    struct CompositionHintWindowTestAccess
    {
        static bool Create(CompositionHintWindow* hint)
        {
            hint->m_window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP,
                0, 0, 200, 40, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            return hint->m_window != nullptr;
        }
        static bool Hidden(const CompositionHintWindow& hint)
        { return !IsWindowVisible(hint.m_window); }
    };
}

int wmain(int argc, wchar_t** argv)
{
    using KeyKeyTSF::ErrorSound;
    using KeyKeyTSF::CompositionHintWindowTestAccess;
    if (argc != 2) return 2;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) return 2;
    wchar_t temp[MAX_PATH] = {};
    wchar_t windows[MAX_PATH] = {};
    if (!GetTempPathW(MAX_PATH, temp) || !GetWindowsDirectoryW(windows, MAX_PATH)) return 2;
    const fs::path directory = fs::path(temp) /
        (L"OpenTPM-ErrorSoundTest-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
            std::to_wstring(GetTickCount64()));
    const std::wstring registry = L"Software\\OpenTPM\\ErrorSoundTest-" +
        std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    HKEY existing = nullptr;
    if (fs::exists(directory) || RegOpenKeyExW(HKEY_CURRENT_USER, registry.c_str(),
        0, KEY_READ | KEY_WOW64_64KEY, &existing) == ERROR_SUCCESS) {
        if (existing) RegCloseKey(existing);
        return 2;
    }
    fs::create_directory(directory);
    const fs::path defaultFile = directory / L"Windows Critical Stop.wav";
    fs::copy_file(fs::path(windows) / L"Media\\Windows Critical Stop.wav", defaultFile);
    fs::copy_file(argv[1], directory / L"silent.mp3");
    fs::copy_file(defaultFile, directory / L"disguised.mp3");
    fs::copy_file(argv[1], directory / L"disguised.wav");
    const fs::path corrupt = directory / L"corrupt.mp3";
    HANDLE file = CreateFileW(corrupt.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    DWORD written = 0;
    const char junk[] = "not a valid sound file";
    if (file == INVALID_HANDLE_VALUE || !WriteFile(file, junk, sizeof(junk), &written, nullptr)) return 2;
    CloseHandle(file);
    const fs::path large = directory / L"oversized.wav";
    file = CreateFileW(large.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    LARGE_INTEGER length = {};
    length.QuadPart = 4 * 1024 * 1024 + 1;
    if (file == INVALID_HANDLE_VALUE || !SetFilePointerEx(file, length, nullptr, FILE_BEGIN) ||
        !SetEndOfFile(file)) return 2;
    CloseHandle(file);

    unsigned int cases = 0, failures = 0;
    const auto check = [&](bool passed, const char* name) {
        ++cases;
        std::printf("case=%s passed=%d\n", name, passed);
        if (!passed) ++failures;
    };
    const std::wstring nativeDirectory = ErrorSound::Directory();
    check(nativeDirectory.find(L"\\OpenTPM\\soundeffect") != std::wstring::npos &&
        nativeDirectory.find(L"Program Files (x86)") == std::wstring::npos,
        "both_architectures_use_native_program_files");
    ErrorSound::SetTestStorage(directory.wstring(), registry);
    ErrorSound::SetTestPlayback(RecordPlayback);
    check(ErrorSound::HasCustomFiles(), "wav_and_mp3_library_entries_enable_selection");
    check(ErrorSound::Enabled(), "default_enabled_without_configuration");
    check(ErrorSound::FileName() == L"Windows Critical Stop.wav", "default_windows_stop_filename");

    KeyKeyTSF::CinTableEngine engine;
    check(engine.ReloadTable(L"%ename synthetic\n%selkey asdfghjkl;\n%keyname begin\n"
        L"a 日\nb 月\nx 木\n%keyname end\n%chardef begin\nab 明\n%chardef end\n"),
        "synthetic_cin_loaded");
    engine.Activate();
    KeyKeyTSF::EngineState state;
    KeyKeyTSF::CompositionHintWindow hint;
    if (!CompositionHintWindowTestAccess::Create(&hint)) return 2;
    RECT anchor = { 10, 80, 11, 100 };
    const auto updateHint = [&] {
        hint.Update(state.compositionText, anchor, nullptr, state.compositionError);
    };
    engine.HandleKey('a', 0, &state);
    updateHint();
    check(played.empty(), "valid_prefix_is_silent");
    engine.HandleKey('x', 0, &state);
    updateHint();
    check(state.compositionError && played.size() == 1, "first_red_error_plays_once");
    engine.HandleKey('x', 0, &state);
    updateHint();
    anchor.left += 50;
    updateHint();
    check(played.size() == 1, "continued_error_and_window_movement_do_not_repeat");
    engine.HandleKey(VK_BACK, 0, &state);
    updateHint();
    check(played.size() == 1, "backspace_still_invalid_is_silent");
    engine.HandleKey(VK_BACK, 0, &state);
    updateHint();
    check(!state.compositionError && played.size() == 1, "backspace_recovery_is_silent");
    engine.HandleKey('x', 0, &state);
    updateHint();
    check(played.size() == 2, "new_error_after_recovery_plays_once");
    engine.HandleKey(VK_ESCAPE, 0, &state);
    updateHint();
    check(state.compositionText.empty() && played.size() == 2, "escape_clears_without_sound");
    engine.HandleKey('a', 0, &state);
    engine.HandleKey('x', 0, &state);
    updateHint();
    hint.Hide();
    updateHint();
    check(played.size() == 4, "hide_resets_error_episode");
    check(CompositionHintWindowTestAccess::Hidden(hint), "synthetic_hint_never_shown");

    check(ErrorSound::SetEnabled(false) && !ErrorSound::Enabled(), "disabled_setting_persists");
    hint.Hide();
    updateHint();
    check(played.size() == 4, "disabled_error_is_silent");
    check(ErrorSound::SetEnabled(true) && ErrorSound::Enabled(), "enabled_setting_persists");
    updateHint();
    check(played.size() == 4, "enabling_during_same_error_does_not_replay");
    hint.Hide();
    updateHint();
    check(played.size() == 5, "enabled_next_episode_plays");

    std::vector<BYTE> wave;
    check(ErrorSound::DecodeForTest(defaultFile.wstring(), &wave) && wave.size() > 44 &&
        !std::memcmp(wave.data(), "RIFF", 4) && !std::memcmp(wave.data() + 8, "WAVE", 4),
        "actual_windows_wav_decodes_to_pcm_without_playback");
    check(ErrorSound::DecodeForTest((directory / L"silent.mp3").wstring(), &wave) &&
        wave.size() > 44 && !std::memcmp(wave.data(), "RIFF", 4),
        "actual_synthetic_mp3_decodes_to_pcm_without_playback");
    check(ErrorSound::SetFileName(L"silent.mp3") && ErrorSound::FileName() == L"silent.mp3",
        "valid_mp3_selection_persists");
    hint.Hide();
    updateHint();
    check(played.size() == 6 && played.back() == (directory / L"silent.mp3").wstring(),
        "selected_mp3_is_requested");
    check(!ErrorSound::SetFileName(L"corrupt.mp3"), "corrupt_mp3_is_rejected");
    check(ErrorSound::FileName() == L"silent.mp3", "failed_selection_preserves_previous_setting");
    check(!ErrorSound::SetFileName(L"disguised.mp3"), "wav_renamed_mp3_is_rejected");
    check(!ErrorSound::SetFileName(L"disguised.wav"), "mp3_renamed_wav_is_rejected");
    check(!ErrorSound::SetFileName(L"oversized.wav"), "oversized_file_is_rejected");
    check(!ErrorSound::SetFileName(L"missing.wav"), "missing_file_is_rejected");
    check(!ErrorSound::SetFileName(L"..\\outside.wav"), "parent_path_is_rejected");
    check(!ErrorSound::SetFileName(L"C:\\outside.mp3"), "absolute_path_is_rejected");
    check(!ErrorSound::SetFileName(L"\\\\server\\outside.mp3"), "network_path_is_rejected");
    check(!ErrorSound::SetFileName(L"alternate.wav:stream"), "alternate_data_stream_is_rejected");
    check(!ErrorSound::SetFileName(L"execute.exe"), "non_audio_extension_is_rejected");
    check(!ErrorSound::SetFileName(std::wstring(L"silent.mp3\0bad", 14)), "embedded_null_is_rejected");
    check(ErrorSound::SetFileName(L"Windows Critical Stop.wav"), "default_sound_can_be_restored");

    ErrorSound::SetTestBackground(true);
    hint.Hide();
    const ULONGLONG started = GetTickCount64();
    updateHint();
    check(GetTickCount64() - started < 1000, "keyboard_update_does_not_wait_for_decoder");
    check(ErrorSound::WaitForTestPlayback(10000) && played.size() == 7 &&
        playbackThread != GetCurrentThreadId(), "wav_decodes_and_requests_playback_on_worker");
    check(ErrorSound::SetFileName(L"silent.mp3"), "background_mp3_selection_valid");
    hint.Hide();
    updateHint();
    check(ErrorSound::WaitForTestPlayback(10000) && played.size() == 8 &&
        playbackThread != GetCurrentThreadId(), "mp3_decodes_and_requests_playback_on_worker");

    decodeReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    decodeContinue = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!decodeReady || !decodeContinue) return 2;
    ErrorSound::SetTestBackground(true, PauseBeforeDecode);
    hint.Hide();
    updateHint();
    check(WaitForSingleObject(decodeReady, 5000) == WAIT_OBJECT_0, "cancel_case_worker_started");
    hint.Hide();
    SetEvent(decodeContinue);
    check(ErrorSound::WaitForTestPlayback(10000) && played.size() == 8,
        "hide_cancels_pending_background_sound");
    ResetEvent(decodeReady);
    ResetEvent(decodeContinue);
    updateHint();
    check(WaitForSingleObject(decodeReady, 5000) == WAIT_OBJECT_0, "disable_case_worker_started");
    check(ErrorSound::SetEnabled(false), "disable_during_pending_decode_persists");
    SetEvent(decodeContinue);
    check(ErrorSound::WaitForTestPlayback(10000) && played.size() == 8,
        "disabled_pending_background_sound_does_not_play");
    ResetEvent(decodeReady);
    ResetEvent(decodeContinue);
    hint.Hide();
    check(ErrorSound::SetEnabled(true), "reenabled_before_toggle_case");
    updateHint();
    check(WaitForSingleObject(decodeReady, 5000) == WAIT_OBJECT_0, "toggle_case_worker_started");
    check(ErrorSound::SetEnabled(false) && ErrorSound::SetEnabled(true),
        "disable_reenable_during_pending_decode_persists");
    SetEvent(decodeContinue);
    check(ErrorSound::WaitForTestPlayback(10000) && played.size() == 8,
        "reenabling_does_not_revive_cancelled_background_sound");
    CloseHandle(decodeReady);
    CloseHandle(decodeContinue);
    ErrorSound::SetTestBackground(true);
    check(ErrorSound::SetEnabled(true), "restore_enabled_for_missing_media_case");
    ErrorSound::SetTestMediaUnavailable(true);
    const size_t beforeMissingMedia = played.size();
    hint.Hide();
    updateHint();
    check(ErrorSound::WaitForTestPlayback(10000) && played.size() == beforeMissingMedia && state.compositionError,
        "missing_media_support_is_silent_and_keeps_error_state");
    ErrorSound::SetTestMediaUnavailable(false);
    ErrorSound::SetTestBackground(false);

    hint.Hide();
    ErrorSound::SetTestPlayback(nullptr);
    HKEY parent = nullptr;
    const LONG opened = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\OpenTPM", 0,
        KEY_READ | KEY_WRITE | DELETE | KEY_WOW64_64KEY, &parent);
    const std::wstring leaf = registry.substr(registry.rfind(L'\\') + 1);
    check(opened == ERROR_SUCCESS && RegDeleteTreeW(parent, leaf.c_str()) == ERROR_SUCCESS,
        "only_owned_test_registry_key_removed");
    if (parent) RegCloseKey(parent);
    for (const auto& path : { defaultFile, directory / L"silent.mp3", directory / L"disguised.mp3",
        directory / L"disguised.wav", corrupt, large })
        fs::remove(path);
    check(fs::remove(directory), "only_owned_test_files_removed");
    ErrorSound::SetTestStorage({}, {});
    CoUninitialize();
    std::printf("error_sound_cases=%u failures=%u actual_audio_played=0\n", cases, failures);
    return failures ? 1 : 0;
}
