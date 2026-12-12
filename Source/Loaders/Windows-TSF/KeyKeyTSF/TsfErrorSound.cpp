#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "TsfErrorSound.h"
#if defined(OPENTPM_STANDARD_INSTALL)
#include "OpenTPMInstallLayout.h"
extern HINSTANCE g_moduleInstance;
#endif

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <new>
#include <vector>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <wrl/wrappers/corewrappers.h>

namespace
{
    using Microsoft::WRL::ComPtr;
    const wchar_t kSettings[] = L"Software\\OpenTPM\\StoreTest";
    const wchar_t kDefaultName[] = L"Windows Critical Stop.wav";
    const DWORD kMaximumBytes = 4 * 1024 * 1024;
    const DWORD kMaximumSeconds = 10;
    const DWORD kAudioStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
    const DWORD kAllStreams = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);
    volatile LONG g_generation = 0;
    volatile LONG g_playing = 0;
#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
    std::wstring g_testDirectory;
    std::wstring g_testRegistry;
    void (*g_testPlayback)(const std::wstring&) = nullptr;
    bool g_testBackground = false;
    bool g_testMediaUnavailable = false;
    void (*g_testBeforeDecode)() = nullptr;
    HANDLE g_testWorker = nullptr;
    HRESULT (*g_testPicker)(IFileOpenDialog*) = nullptr;
    std::wstring g_testSelection;
    HRESULT g_testCopyFailure = S_OK;
#endif

    struct MediaFunctions
    {
        HMODULE platform = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        HMODULE reader = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        decltype(&MFStartup) startup = platform ? reinterpret_cast<decltype(&MFStartup)>(GetProcAddress(platform, "MFStartup")) : nullptr;
        decltype(&MFShutdown) shutdown = platform ? reinterpret_cast<decltype(&MFShutdown)>(GetProcAddress(platform, "MFShutdown")) : nullptr;
        decltype(&MFCreateMediaType) createType = platform ? reinterpret_cast<decltype(&MFCreateMediaType)>(GetProcAddress(platform, "MFCreateMediaType")) : nullptr;
        decltype(&MFCreateWaveFormatExFromMFMediaType) waveFormat = platform ? reinterpret_cast<decltype(&MFCreateWaveFormatExFromMFMediaType)>(GetProcAddress(platform, "MFCreateWaveFormatExFromMFMediaType")) : nullptr;
        decltype(&MFCreateSourceReaderFromURL) createReader = reader ? reinterpret_cast<decltype(&MFCreateSourceReaderFromURL)>(GetProcAddress(reader, "MFCreateSourceReaderFromURL")) : nullptr;
        ~MediaFunctions()
        {
            if (reader) FreeLibrary(reader);
            if (platform) FreeLibrary(platform);
        }
        bool Available() const
        {
#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
            if (g_testMediaUnavailable) return false;
#endif
            return startup && shutdown && createType && waveFormat && createReader;
        }
    };

    const wchar_t* SettingsKey()
    {
#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
        if (!g_testRegistry.empty()) return g_testRegistry.c_str();
#endif
        return kSettings;
    }

    bool ValidName(const std::wstring& name)
    {
        if (name.empty() || name.size() >= MAX_PATH ||
            name.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos ||
            name.find(L"..") != std::wstring::npos ||
            name.find(L'\0') != std::wstring::npos)
            return false;
        const size_t dot = name.rfind(L'.');
        return dot != std::wstring::npos &&
            (!_wcsicmp(name.c_str() + dot, L".wav") ||
             !_wcsicmp(name.c_str() + dot, L".mp3"));
    }

    std::wstring SoundPath(const std::wstring& name)
    {
#if defined(OPENTPM_STANDARD_INSTALL)
        if (!_wcsicmp(name.c_str(), kDefaultName)) {
            const auto root = KeyKeyTSF::InstallLayout::ProgramRoot(g_moduleInstance);
            return root.empty() ? L"" : (root / L"effect" / name).wstring();
        }
#endif
        const std::wstring directory = KeyKeyTSF::ErrorSound::Directory();
        return directory.empty() ? L"" : directory + L"\\" + name;
    }

    bool SafePath(const std::wstring& path, bool cloudSource = false)
    {
        // Only selected source files may use cloud placeholders. The protected
        // sound folder and its ancestors must never use any reparse point.
        for (std::filesystem::path current(path); !current.empty();) {
            const DWORD attributes = GetFileAttributesW(current.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) return false;
            if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                if (!cloudSource) return false;
                Microsoft::WRL::Wrappers::FileHandle entry(CreateFileW(current.c_str(),
                    FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_EXISTING,
                    FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
                FILE_ATTRIBUTE_TAG_INFO tag = {};
                if (!entry.IsValid() || !GetFileInformationByHandleEx(entry.Get(),
                    FileAttributeTagInfo, &tag, sizeof(tag)) ||
                    (tag.ReparseTag & ~IO_REPARSE_TAG_CLOUD_MASK) != IO_REPARSE_TAG_CLOUD)
                    return false;
            }
            const auto parent = current.parent_path();
            if (parent == current) break;
            current = parent;
        }
        return true;
    }

    bool WriteSetting(const wchar_t* name, DWORD type, const void* value, DWORD size)
    {
        HKEY key = nullptr;
        LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, SettingsKey(), 0, nullptr,
            0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &key, nullptr);
        if (status != ERROR_SUCCESS) return false;
        status = RegSetValueExW(key, name, 0, type,
            static_cast<const BYTE*>(value), size);
        RegCloseKey(key);
        return status == ERROR_SUCCESS;
    }

    bool DecodePcm(const MediaFunctions& media, const std::wstring& path, std::vector<BYTE>* wave)
    {
        ComPtr<IMFSourceReader> reader;
        if (FAILED(media.createReader(path.c_str(), nullptr, &reader)))
            return false;
        ComPtr<IMFMediaType> native;
        GUID subtype = {};
        if (FAILED(reader->GetNativeMediaType(kAudioStream,
            0, &native)) || FAILED(native->GetGUID(MF_MT_SUBTYPE, &subtype)))
            return false;
        if (!_wcsicmp(path.c_str() + path.rfind(L'.'), L".mp3") &&
            subtype != MFAudioFormat_MP3)
            return false;

        ComPtr<IMFMediaType> pcm;
        if (FAILED(reader->SetStreamSelection(kAllStreams, FALSE)) ||
            FAILED(reader->SetStreamSelection(kAudioStream, TRUE)) ||
            FAILED(media.createType(&pcm)) ||
            FAILED(pcm->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) ||
            FAILED(pcm->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM)) ||
            FAILED(pcm->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16)) ||
            FAILED(reader->SetCurrentMediaType(kAudioStream,
                nullptr, pcm.Get())) ||
            FAILED(reader->GetCurrentMediaType(kAudioStream, &pcm)))
            return false;
        WAVEFORMATEX* format = nullptr;
        UINT32 formatSize = 0;
        if (FAILED(media.waveFormat(pcm.Get(), &format, &formatSize, 0)))
            return false;
        const WAVEFORMATEX description = *format;
        CoTaskMemFree(format);
        if (description.wFormatTag != WAVE_FORMAT_PCM ||
            !description.nChannels || description.nChannels > 2 ||
            !description.nSamplesPerSec || description.nSamplesPerSec > 192000 ||
            description.wBitsPerSample != 16 ||
            description.nBlockAlign != description.nChannels * 2 ||
            description.nAvgBytesPerSec != description.nSamplesPerSec * description.nBlockAlign)
            return false;

        const DWORD maximumPcm = static_cast<DWORD>(std::min<ULONGLONG>(
            kMaximumBytes - 44, static_cast<ULONGLONG>(description.nAvgBytesPerSec) * kMaximumSeconds));
        wave->assign(44, 0);
        bool ended = false;
        for (unsigned int count = 0; count < 8192; ++count) {
            DWORD flags = 0;
            LONGLONG timestamp = 0;
            ComPtr<IMFSample> sample;
            if (FAILED(reader->ReadSample(kAudioStream,
                0, nullptr, &flags, &timestamp, &sample)) ||
                (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)))
                return false;
            if (sample) {
                ComPtr<IMFMediaBuffer> buffer;
                BYTE* data = nullptr;
                DWORD size = 0;
                if (FAILED(sample->ConvertToContiguousBuffer(&buffer)) ||
                    FAILED(buffer->Lock(&data, nullptr, &size)))
                    return false;
                if (size > maximumPcm - (wave->size() - 44)) {
                    buffer->Unlock();
                    return false;
                }
                try { wave->insert(wave->end(), data, data + size); }
                catch (...) { buffer->Unlock(); throw; }
                buffer->Unlock();
            }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { ended = true; break; }
        }
        if (!ended || wave->size() == 44 || (wave->size() - 44) % description.nBlockAlign)
            return false;
        const DWORD riffSize = static_cast<DWORD>(wave->size() - 8);
        const DWORD fmtSize = 16;
        const DWORD dataSize = static_cast<DWORD>(wave->size() - 44);
        std::memcpy(wave->data(), "RIFF", 4);
        std::memcpy(wave->data() + 4, &riffSize, 4);
        std::memcpy(wave->data() + 8, "WAVEfmt ", 8);
        std::memcpy(wave->data() + 16, &fmtSize, 4);
        std::memcpy(wave->data() + 20, &description, 16);
        std::memcpy(wave->data() + 36, "data", 4);
        std::memcpy(wave->data() + 40, &dataSize, 4);
        return true;
    }

    bool DecodeSound(const std::wstring& path, std::vector<BYTE>* wave, bool cloudSource = false)
    {
        wave->clear();
        if (!ValidName(std::filesystem::path(path).filename().wstring()) || !SafePath(path, cloudSource))
            return false;
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
            nullptr, OPEN_EXISTING, cloudSource ? FILE_ATTRIBUTE_NORMAL : FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER size = {};
        BYTE header[12] = {};
        DWORD read = 0;
        const bool valid = GetFileType(file) == FILE_TYPE_DISK && GetFileSizeEx(file, &size) &&
            size.QuadPart > 12 && size.QuadPart <= kMaximumBytes &&
            ReadFile(file, header, sizeof(header), &read, nullptr) && read == sizeof(header) &&
            (!_wcsicmp(path.c_str() + path.rfind(L'.'), L".wav")
                ? (!std::memcmp(header, "RIFF", 4) && !std::memcmp(header + 8, "WAVE", 4))
                : (!std::memcmp(header, "ID3", 3) ||
                    (header[0] == 0xff && (header[1] & 0xe0) == 0xe0 &&
                        ((header[1] >> 1) & 3) == 1)));
        bool decoded = false;
        const HRESULT initialized = valid ? CoInitializeEx(nullptr, COINIT_MULTITHREADED) : E_FAIL;
        if (SUCCEEDED(initialized) || initialized == RPC_E_CHANGED_MODE) {
            MediaFunctions media;
            if (media.Available() && SUCCEEDED(media.startup(MF_VERSION, MFSTARTUP_FULL))) {
                try { decoded = DecodePcm(media, path, wave); }
                catch (const std::bad_alloc&) { decoded = false; }
                media.shutdown();
            }
            if (SUCCEEDED(initialized)) CoUninitialize();
        }
        CloseHandle(file);
        if (!decoded) wave->clear();
        return decoded;
    }

    class SoundCopySink final : public Microsoft::WRL::RuntimeClass<
        Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IFileOperationProgressSink>
    {
    public:
        std::wstring path;
        HRESULT result = E_FAIL;
        STDMETHODIMP StartOperations() override { return S_OK; }
        STDMETHODIMP FinishOperations(HRESULT) override { return S_OK; }
        STDMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return E_NOTIMPL; }
        STDMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
        STDMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return E_NOTIMPL; }
        STDMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
        STDMETHODIMP PreCopyItem(DWORD flags, IShellItem*, IShellItem*, LPCWSTR) override
        {
            // Fail closed if the Shell ever proposes replacement instead of a new copy.
            return (flags & TSF_OVERWRITE_EXIST) ? HRESULT_FROM_WIN32(ERROR_FILE_EXISTS) : S_OK;
        }
        STDMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR,
            HRESULT copied, IShellItem* created) override
        {
            result = copied;
            if (SUCCEEDED(result)) {
                PWSTR name = nullptr;
                result = created ? created->GetDisplayName(SIGDN_FILESYSPATH, &name) : E_FAIL;
                if (SUCCEEDED(result)) path = name;
                CoTaskMemFree(name);
            }
            return S_OK;
        }
        STDMETHODIMP PreDeleteItem(DWORD, IShellItem*) override { return E_NOTIMPL; }
        STDMETHODIMP PostDeleteItem(DWORD, IShellItem*, HRESULT, IShellItem*) override { return S_OK; }
        STDMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return E_NOTIMPL; }
        STDMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
        STDMETHODIMP UpdateProgress(UINT, UINT) override { return S_OK; }
        STDMETHODIMP ResetTimer() override { return S_OK; }
        STDMETHODIMP PauseTimer() override { return S_OK; }
        STDMETHODIMP ResumeTimer() override { return S_OK; }
    };

    HRESULT ChooseSound(HWND owner, bool chinese, bool existing)
    {
        ComPtr<IFileOpenDialog> dialog;
        HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&dialog));
        ComPtr<IShellItem> folder;
        const std::wstring directory = KeyKeyTSF::ErrorSound::Directory();
        if (SUCCEEDED(hr)) {
            if (existing) hr = directory.empty() || !SafePath(directory) ? E_INVALIDARG :
                SHCreateItemFromParsingName(directory.c_str(), nullptr, IID_PPV_ARGS(&folder));
            else hr = SHCreateItemInKnownFolder(FOLDERID_Desktop, 0, nullptr,
                IID_PPV_ARGS(&folder));
        }
        if (SUCCEEDED(hr)) hr = dialog->SetFolder(folder.Get());
        const COMDLG_FILTERSPEC types[] = {
            { chinese ? L"\x97f3\x6548\x6a94\x6848 (*.wav; *.mp3)" : L"Sound files (*.wav; *.mp3)", L"*.wav;*.mp3" },
            { L"WAV (*.wav)", L"*.wav" }, { L"MP3 (*.mp3)", L"*.mp3" }
        };
        if (SUCCEEDED(hr)) hr = dialog->SetFileTypes(ARRAYSIZE(types), types);
        if (SUCCEEDED(hr)) hr = dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST |
            FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT);
        if (SUCCEEDED(hr)) hr = dialog->SetTitle(existing ?
            (chinese ? L"OpenTPM - \u9078\u64c7\u97f3\u6548\u6a94" : L"OpenTPM - Select Sound File") :
            (chinese ? L"OpenTPM - \u65b0\u589e\u97f3\u6548\u6a94" : L"OpenTPM - Add Sound File"));
        if (SUCCEEDED(hr)) {
#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
            hr = g_testPicker ? g_testPicker(dialog.Get()) : dialog->Show(owner);
#else
            hr = dialog->Show(owner);
#endif
        }
        std::wstring path;
        if (SUCCEEDED(hr)) {
#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
            if (g_testPicker) path = g_testSelection;
            else
#endif
            {
                ComPtr<IShellItem> selected;
                hr = dialog->GetResult(&selected);
                PWSTR selectedPath = nullptr;
                if (SUCCEEDED(hr)) hr = selected->GetDisplayName(SIGDN_FILESYSPATH, &selectedPath);
                if (SUCCEEDED(hr)) path = selectedPath;
                CoTaskMemFree(selectedPath);
            }
        }
        if (SUCCEEDED(hr)) {
            if (existing) {
                const std::filesystem::path selected(path);
                // Select only a direct child of the protected sound folder.
                // SetFileName validates it without copying or changing Enabled.
                hr = !selected.is_absolute() ||
                    _wcsicmp(selected.parent_path().c_str(), directory.c_str()) ? E_INVALIDARG :
                    KeyKeyTSF::ErrorSound::SetFileName(selected.filename().wstring()) ? S_OK : E_FAIL;
            }
            else hr = KeyKeyTSF::ErrorSound::Import(owner, path);
        }
        return hr;
    }

    struct Playback
    {
        std::wstring path;
        LONG generation;
        HMODULE module;
    };

    DWORD WINAPI PlayOnWorker(void* parameter)
    {
        auto* playback = static_cast<Playback*>(parameter);
        const HMODULE module = playback->module;
        try {
#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
            if (g_testBeforeDecode) g_testBeforeDecode();
#endif
            std::vector<BYTE> wave;
            if (DecodeSound(playback->path, &wave) && KeyKeyTSF::ErrorSound::Enabled() &&
                InterlockedCompareExchange(&g_generation, 0, 0) == playback->generation) {
                // Synchronous only on this worker: the buffer remains alive until
                // playback ends. Do not interrupt another sound in the host.
#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
                if (g_testPlayback) g_testPlayback(playback->path);
#else
                PlaySoundW(reinterpret_cast<LPCWSTR>(wave.data()), nullptr,
                    SND_MEMORY | SND_SYNC | SND_NODEFAULT | SND_NOSTOP);
#endif
            }
        }
        catch (const std::bad_alloc&) { /* Optional audio must not fail typing. */ }
        delete playback;
        InterlockedExchange(&g_playing, 0);
#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
        (void)module;
        return 0;
#else
        FreeLibraryAndExitThread(module, 0);
#endif
    }
}

namespace KeyKeyTSF
{
    bool ErrorSound::Enabled()
    {
        DWORD value = 1, size = sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER, SettingsKey(), L"ErrorSoundEnabled",
            RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &value, &size) != ERROR_SUCCESS ||
            value != 0;
    }

    bool ErrorSound::SetEnabled(bool enabled)
    {
        const DWORD value = enabled ? 1 : 0;
        if (!WriteSetting(L"ErrorSoundEnabled", REG_DWORD, &value, sizeof(value)))
            return false;
        if (!enabled) InterlockedIncrement(&g_generation);
        return true;
    }

    std::wstring ErrorSound::Directory()
    {
#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
        if (!g_testDirectory.empty()) return g_testDirectory;
#endif
#if defined(OPENTPM_STANDARD_INSTALL)
        const auto root = InstallLayout::PersonalRoot();
        return root.empty() ? L"" : (root / L"effect").wstring();
#else
        // Query the native registry view so both Win32/x64 use Program Files,
        // not two different sound folders under Program Files (x86).
        wchar_t path[MAX_PATH] = {};
        DWORD size = sizeof(path);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion",
            L"ProgramFilesDir", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
            nullptr, path, &size) != ERROR_SUCCESS)
            return {};
        return std::wstring(path) + L"\\OpenTPM\\soundeffect";
#endif
    }

    std::wstring ErrorSound::FileName()
    {
        wchar_t name[MAX_PATH] = {};
        DWORD size = sizeof(name);
        if (RegGetValueW(HKEY_CURRENT_USER, SettingsKey(), L"ErrorSoundFileName",
            RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, name, &size) == ERROR_SUCCESS && ValidName(name))
            return name;
        return kDefaultName;
    }

    bool ErrorSound::SetFileName(const std::wstring& name)
    {
        if (!ValidName(name)) return false;
        const std::wstring directory = Directory();
        std::vector<BYTE> wave;
        if (directory.empty() || !DecodeSound(SoundPath(name), &wave))
            return false;
        if (!WriteSetting(L"ErrorSoundFileName", REG_SZ, name.c_str(),
            static_cast<DWORD>((name.size() + 1) * sizeof(wchar_t))))
            return false;
        InterlockedIncrement(&g_generation);
        return true;
    }

    bool ErrorSound::IsDefault()
    { return !_wcsicmp(FileName().c_str(), kDefaultName); }

    bool ErrorSound::UseDefault()
    { return SetFileName(kDefaultName); }

    bool ErrorSound::HasCustomFiles()
    {
        const std::wstring directory = Directory();
        if (directory.empty() || !SafePath(directory)) return false;
        WIN32_FIND_DATAW entry = {};
        HANDLE search = FindFirstFileW((directory + L"\\*").c_str(), &entry);
        if (search == INVALID_HANDLE_VALUE) return false;
        bool found = false;
        do {
            found = !(entry.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
                ValidName(entry.cFileName) && _wcsicmp(entry.cFileName, kDefaultName);
        } while (!found && FindNextFileW(search, &entry));
        FindClose(search);
        return found;
    }

    HRESULT ErrorSound::Import(HWND owner, const std::wstring& source)
    {
#if defined(OPENTPM_STANDARD_INSTALL) && !defined(KEYKEY_TSF_ERROR_SOUND_TEST)
        if (!InstallLayout::EnsurePersonalDirectories()) return E_ACCESSDENIED;
#endif
        const std::wstring directory = Directory();
        if (source.find(L'\0') != std::wstring::npos ||
            !std::filesystem::path(source).is_absolute() || directory.empty() ||
            !SafePath(directory) || !SafePath(source, true))
            return E_INVALIDARG;
        // Keep the selected file read-only during validation and the UAC/copy flow.
        Microsoft::WRL::Wrappers::FileHandle file(CreateFileW(source.c_str(), GENERIC_READ,
            FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file.IsValid()) return HRESULT_FROM_WIN32(GetLastError());
        std::vector<BYTE> wave;
        if (!DecodeSound(source, &wave, true)) return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
        if (FAILED(g_testCopyFailure)) return g_testCopyFailure;
#endif
        ComPtr<IShellItem> selected, destination;
        ComPtr<IFileOperation> operation;
        HRESULT hr = SHCreateItemFromParsingName(source.c_str(), nullptr, IID_PPV_ARGS(&selected));
        if (SUCCEEDED(hr)) hr = SHCreateItemFromParsingName(directory.c_str(), nullptr,
            IID_PPV_ARGS(&destination));
        if (SUCCEEDED(hr)) hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL,
            IID_PPV_ARGS(&operation));
        if (SUCCEEDED(hr)) hr = operation->SetOwnerWindow(owner);
        DWORD flags = FOF_RENAMEONCOLLISION |
            FOFX_PRESERVEFILEEXTENSIONS | FOF_NOCOPYSECURITYATTRIBS | FOFX_NOCOPYHOOKS |
            FOF_SILENT | FOF_NOERRORUI | FOFX_EARLYFAILURE;
#if !defined(OPENTPM_STANDARD_INSTALL)
        flags |= FOFX_SHOWELEVATIONPROMPT | FOFX_REQUIREELEVATION;
#endif
        if (SUCCEEDED(hr)) hr = operation->SetOperationFlags(flags);
        auto sink = Microsoft::WRL::Make<SoundCopySink>();
        if (!sink) return E_OUTOFMEMORY;
        std::wstring copyName;
#if defined(OPENTPM_STANDARD_INSTALL)
        if (!_wcsicmp(std::filesystem::path(source).filename().c_str(), kDefaultName))
            copyName = L"custom-" + std::wstring(kDefaultName);
#endif
        if (SUCCEEDED(hr)) hr = operation->CopyItem(selected.Get(), destination.Get(),
            copyName.empty() ? nullptr : copyName.c_str(), sink.Get());
        if (SUCCEEDED(hr)) hr = operation->PerformOperations();
        BOOL aborted = TRUE;
        if (SUCCEEDED(hr)) hr = operation->GetAnyOperationsAborted(&aborted);
        if (FAILED(hr)) return hr;
        if (aborted) return HRESULT_FROM_WIN32(ERROR_CANCELLED);
        if (FAILED(sink->result)) return sink->result;
        const std::filesystem::path copied(sink->path);
        if (_wcsicmp(copied.parent_path().c_str(), directory.c_str())) return E_UNEXPECTED;
        // Neither selecting a custom sound nor restoring the default changes Enabled.
        return SetFileName(copied.filename().wstring()) ? S_OK : E_FAIL;
    }

    HRESULT ErrorSound::ChooseFile(HWND owner, bool chinese, bool existing)
    {
        const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        HRESULT hr = initialized;
        if (SUCCEEDED(initialized)) {
            hr = ChooseSound(owner, chinese, existing);
            CoUninitialize();
        }
        if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return S_OK;
        if (FAILED(hr)) {
            if (existing) MessageBoxW(owner, chinese ?
                L"\u7121\u6cd5\u66f4\u63db\u97f3\u6548\u3002\n\u8acb\u9078\u64c7 OpenTPM \u97f3\u6548\u76ee\u9304\u4e2d\u7684\u6709\u6548 WAV \u6216 MP3 \u6a94\u6848\uff084 MB\u300110 \u79d2\u4ee5\u5167\uff09\u3002\n\u539f\u672c\u7684\u97f3\u6548\u8a2d\u5b9a\u672a\u8b8a\u66f4\u3002" :
                L"The sound could not be changed.\nChoose a valid WAV or MP3 in the OpenTPM sound folder (up to 4 MB and 10 seconds).\nYour previous sound setting has not changed.",
                L"OpenTPM", MB_OK | MB_ICONWARNING);
            else
            MessageBoxW(owner, chinese ?
                L"\x7121\x6cd5\x66f4\x63db\x97f3\x6548\x3002\n\x8acb\x9078\x64c7\x6709\x6548\x7684 WAV \x6216 MP3 \x6a94\x6848\uff084 MB\u300110 \x79d2\x4ee5\x5167\xff09\xff0c\x4e26\x5141\x8a31\x7cfb\x7d71\x7684\x8907\x88fd\x6388\x6b0a\x3002\n\x539f\x672c\x7684\x97f3\x6548\x8a2d\x5b9a\x672a\x8b8a\x66f4\x3002" :
                L"The sound could not be changed.\nChoose a valid WAV or MP3 (up to 4 MB and 10 seconds), and authorize the file copy.\nYour previous sound setting has not changed.",
                L"OpenTPM", MB_OK | MB_ICONWARNING);
        }
        return hr;
    }

    void ErrorSound::Update(bool compositionError)
    {
        if (!compositionError) { Reset(); return; }
        if (m_error) return;
        m_error = true;
        if (!Enabled()) return;
        try {
            const std::wstring directory = Directory();
            if (directory.empty()) return;
            const std::wstring path = SoundPath(FileName());
            m_generation = InterlockedIncrement(&g_generation);
#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
            if (!g_testBackground) {
                if (g_testPlayback) g_testPlayback(path);
                return;
            }
#endif
            auto* playback = new (std::nothrow) Playback{ path, m_generation, nullptr };
            if (!playback) return;
            if (InterlockedCompareExchange(&g_playing, 1, 0)) { delete playback; return; }
#if !defined(KEYKEY_TSF_ERROR_SOUND_TEST)
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                reinterpret_cast<LPCWSTR>(&PlayOnWorker), &playback->module)) {
                delete playback;
                InterlockedExchange(&g_playing, 0);
                return;
            }
#endif
            HANDLE worker = CreateThread(nullptr, 0, PlayOnWorker, playback, 0, nullptr);
            if (worker) {
#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
                g_testWorker = worker;
#else
                CloseHandle(worker);
#endif
            }
            else {
                if (playback->module) FreeLibrary(playback->module);
                delete playback;
                InterlockedExchange(&g_playing, 0);
            }
        }
        catch (const std::bad_alloc&) { /* Optional audio must not fail typing. */ }
    }

    void ErrorSound::Reset()
    {
        m_error = false;
        if (m_generation) {
            InterlockedCompareExchange(&g_generation, m_generation + 1, m_generation);
            m_generation = 0;
        }
    }

#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
    void ErrorSound::SetTestStorage(const std::wstring& directory, const std::wstring& registrySubkey)
    { g_testDirectory = directory; g_testRegistry = registrySubkey; }
    void ErrorSound::SetTestPlayback(void (*callback)(const std::wstring&))
    { g_testPlayback = callback; }
    void ErrorSound::SetTestBackground(bool enabled, void (*beforeDecode)())
    { g_testBackground = enabled; g_testBeforeDecode = beforeDecode; }
    bool ErrorSound::WaitForTestPlayback(DWORD timeout)
    {
        if (!g_testWorker || WaitForSingleObject(g_testWorker, timeout) != WAIT_OBJECT_0)
            return false;
        CloseHandle(g_testWorker);
        g_testWorker = nullptr;
        return true;
    }
    void ErrorSound::SetTestMediaUnavailable(bool unavailable)
    { g_testMediaUnavailable = unavailable; }
    bool ErrorSound::DecodeForTest(const std::wstring& path, std::vector<BYTE>* wave)
    { return DecodeSound(path, wave); }
    void ErrorSound::SetTestPicker(HRESULT (*callback)(IFileOpenDialog*), const std::wstring& selection)
    { g_testPicker = callback; g_testSelection = selection; }
    void ErrorSound::SetTestCopyFailure(HRESULT result)
    { g_testCopyFailure = result; }
#endif
}
