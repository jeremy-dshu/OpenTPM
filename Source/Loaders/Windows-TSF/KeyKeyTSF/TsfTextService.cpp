#include "TsfTextService.h"
#include "TsfKeyRouting.h"
#include "TsfSecureMemory.h"
#include "TsfInputScopeResolver.h"
#include "TsfFunctionMenu.h"
#if defined(OPENTPM_STANDARD_INSTALL)
#include "OpenTPMInstallLayout.h"
#endif

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <new>
#include <oleauto.h>
#include <shellapi.h>
#if defined(KEYKEY_TSF_SCOPE_DIAGNOSTICS)
#include <shlobj.h>
#endif
#include <strsafe.h>
#include <wrl/implements.h>

#if defined(KEYKEY_TSF_FUNCTION_MENU_TEST)
// The isolated menu test must never launch the user's mail application.
HINSTANCE WINAPI OpenTPMTestShellExecuteW(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
#define ShellExecuteW OpenTPMTestShellExecuteW
#endif

#if defined(_MSC_VER)
#pragma warning(push)
// OpenVanilla legacy headers emit C4100, C4189, C4244, C4245, and C4706 under /W4.
#pragma warning(disable : 4100 4189 4244 4245 4706)
#endif
#include <OpenVanilla.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

using namespace OpenVanilla;

namespace
{
    using KeyKeyTSF::PopupLocationState;
    // Absolute offsets from the first unreliable position, shared by hint and list.
    constexpr UINT kPopupRecheckOffsetsMs[] = { 80, 160 };
    constexpr unsigned kPopupRecheckCount = ARRAYSIZE(kPopupRecheckOffsetsMs);
    constexpr UINT kPopupLastRecheckMs = kPopupRecheckOffsetsMs[kPopupRecheckCount - 1];
    constexpr UINT kPopupPositionInvalidated = WM_APP + 1;
    thread_local KeyKeyTextService* g_popupMouseTarget = nullptr;
}


extern HINSTANCE g_moduleInstance;

const CLSID CLSID_KeyKeyTextService =
{ 0x6fecf2a5, 0x8d2d, 0x41c1, { 0x9a, 0xb4, 0xf6, 0xa4, 0x6d, 0xee, 0x54, 0xd7 } };

const GUID GUID_KeyKeyTraditionalChineseProfile =
{ 0xf0cb6b4b, 0xf0b7, 0x4b49, { 0xa4, 0x4c, 0x6d, 0xe1, 0xc4, 0x1f, 0xe2, 0x8e } };

namespace
{
    const GUID kKeyKeyGlobalChineseMode =
    { 0xeacb9adb, 0x4b46, 0x4d58, { 0x97, 0x95, 0xf7, 0xcb, 0xf4, 0x08, 0xc2, 0x0c } };
    const GUID kKeyKeySimplifiedOutput =
    { 0xe6c1aa52, 0xa112, 0x4f41, { 0x95, 0xd9, 0x46, 0xfb, 0xa0, 0xf2, 0x65, 0xeb } };
    const GUID kKeyKeyTraditionalOutput =
    { 0x02fe5dcd, 0x0193, 0x4572, { 0x8c, 0xe6, 0x85, 0xc8, 0x7d, 0x76, 0x60, 0x76 } };
    const TF_PRESERVEDKEY kSimplifiedOutputKey =
    { VK_OEM_4, TF_MOD_CONTROL | TF_MOD_ALT | TF_MOD_SHIFT };
    const TF_PRESERVEDKEY kTraditionalOutputKey =
    { VK_OEM_6, TF_MOD_CONTROL | TF_MOD_ALT | TF_MOD_SHIFT };
    const wchar_t kSimplifiedOutputKeyDescription[] =
        L"KeyKey simplified output";
    const wchar_t kTraditionalOutputKeyDescription[] =
        L"KeyKey traditional output";
}

namespace
{
    const DWORD kShiftPressTimeoutMilliseconds = 300;
    const wchar_t kMailRecipient[] = L"mailto:richard.chu216@outlook.com?subject=OpenTPM%20error%20report";

#if defined(KEYKEY_TSF_SCOPE_DIAGNOSTICS)
    // Temporary, Notepad-only diagnostics: one bounded latest-state snapshot,
    // never a key/event history, document text, candidate, scope array or address.
    SRWLOCK g_scopeDiagnosticLock = SRWLOCK_INIT;
    char g_scopeDiagnosticSnapshot[1024] = {};
    struct ScopeDiagnosticFile
    {
        HANDLE handle = INVALID_HANDLE_VALUE;
        ~ScopeDiagnosticFile()
        {
            if (handle != INVALID_HANDLE_VALUE)
                CloseHandle(handle);
        }
    } g_scopeDiagnosticFile;

    HANDLE OpenPlainDiagnosticDirectory(const wchar_t* path)
    {
        HANDLE directory = CreateFileW(path, FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (directory == INVALID_HANDLE_VALUE)
            return directory;
        BY_HANDLE_FILE_INFORMATION information = {};
        wchar_t resolved[MAX_PATH + 4] = {};
        const DWORD length = GetFinalPathNameByHandleW(directory, resolved,
            ARRAYSIZE(resolved), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (!GetFileInformationByHandle(directory, &information) ||
            (information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
            (information.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 ||
            length < 4 || length >= ARRAYSIZE(resolved) ||
            wcsncmp(resolved, L"\\\\?\\", 4) != 0 ||
            _wcsicmp(resolved + 4, path) != 0) {
            CloseHandle(directory);
            return INVALID_HANDLE_VALUE;
        }
        return directory;
    }

    void WriteScopeDiagnosticSnapshot(const char* snapshot)
    {
        wchar_t executable[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameW(nullptr, executable,
            ARRAYSIZE(executable));
        const wchar_t* name = wcsrchr(executable, L'\\');
        if (!length || length >= ARRAYSIZE(executable) || !name ||
            _wcsicmp(name + 1, L"Notepad.exe") != 0)
            return;

        AcquireSRWLockExclusive(&g_scopeDiagnosticLock);
        if (strcmp(g_scopeDiagnosticSnapshot, snapshot) == 0) {
            ReleaseSRWLockExclusive(&g_scopeDiagnosticLock);
            return;
        }
        wchar_t directory[MAX_PATH] = {};
        wchar_t parent[MAX_PATH] = {};
        wchar_t filePath[MAX_PATH] = {};
        HANDLE directories[3] = { INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE,
            INVALID_HANDLE_VALUE };
        bool ready = g_scopeDiagnosticFile.handle != INVALID_HANDLE_VALUE;
        if (!ready && SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA,
            nullptr, SHGFP_TYPE_CURRENT, parent))) {
            directories[0] = OpenPlainDiagnosticDirectory(parent);
            ready = directories[0] != INVALID_HANDLE_VALUE;
        }
        if (ready && g_scopeDiagnosticFile.handle == INVALID_HANDLE_VALUE) {
            ready = SUCCEEDED(StringCchPrintfW(directory, ARRAYSIZE(directory),
                L"%s\\OpenTPM", parent));
            if (ready) {
                CreateDirectoryW(directory, nullptr);
                directories[1] = OpenPlainDiagnosticDirectory(directory);
                ready = directories[1] != INVALID_HANDLE_VALUE;
            }
        }
        if (ready && g_scopeDiagnosticFile.handle == INVALID_HANDLE_VALUE) {
            StringCchCopyW(parent, ARRAYSIZE(parent), directory);
            ready = SUCCEEDED(StringCchPrintfW(directory, ARRAYSIZE(directory),
                L"%s\\ScopeDiagnostics", parent));
            if (ready) {
                CreateDirectoryW(directory, nullptr);
                directories[2] = OpenPlainDiagnosticDirectory(directory);
                ready = directories[2] != INVALID_HANDLE_VALUE;
            }
        }
        if (ready && g_scopeDiagnosticFile.handle == INVALID_HANDLE_VALUE)
            ready = SUCCEEDED(StringCchPrintfW(filePath, ARRAYSIZE(filePath),
                L"%s\\scope-state-v2-%lu.txt", directory, GetCurrentProcessId()));
        if (ready && g_scopeDiagnosticFile.handle == INVALID_HANDLE_VALUE) {
            // Never overwrite a pre-existing file. Keep this verified handle
            // until DLL unload; later snapshots cannot follow a swapped path.
            HANDLE file = CreateFileW(filePath, GENERIC_WRITE, FILE_SHARE_READ,
                nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL |
                FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (file != INVALID_HANDLE_VALUE) {
                BY_HANDLE_FILE_INFORMATION information = {};
                if (GetFileInformationByHandle(file, &information) &&
                    (information.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0 &&
                    information.nNumberOfLinks == 1)
                    g_scopeDiagnosticFile.handle = file;
                else
                    CloseHandle(file);
            }
        }
        for (HANDLE directoryHandle : directories) {
            if (directoryHandle != INVALID_HANDLE_VALUE)
                CloseHandle(directoryHandle);
        }
        HANDLE file = g_scopeDiagnosticFile.handle;
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            const DWORD bytes = static_cast<DWORD>(strlen(snapshot));
            if (SetFilePointer(file, 0, nullptr, FILE_BEGIN) != INVALID_SET_FILE_POINTER &&
                WriteFile(file, snapshot, bytes, &written, nullptr) &&
                written == bytes && SetEndOfFile(file)) {
                StringCchCopyA(g_scopeDiagnosticSnapshot,
                    ARRAYSIZE(g_scopeDiagnosticSnapshot), snapshot);
            }
        }
        ReleaseSRWLockExclusive(&g_scopeDiagnosticLock);
    }
#endif

    bool IsFirefoxHost()
    {
        static const bool firefox = [] {
            wchar_t path[32768] = {};
            const DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
            if (!length || length >= ARRAYSIZE(path)) return false;
            const wchar_t* name = wcsrchr(path, L'\\');
            return _wcsicmp(name ? name + 1 : path, L"firefox.exe") == 0;
        }();
        return firefox;
    }

#if defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
    SRWLOCK g_shiftDiagnosticLock = SRWLOCK_INIT;
    bool g_shiftDiagnosticFileInitialized = false;
    const ULONGLONG g_commitDiagnosticSession = GetTickCount64();
    thread_local unsigned int g_commitDiagnosticDepth = 0;

    // Firefox-only and explicitly armed. Arguments are numbers and fixed event
    // names, never keys, text, candidates, URLs, window names or COM addresses.
    void WriteShiftDiagnosticEvent(const char* eventName, bool isActive,
        bool shiftPending, bool shiftWasUsed, bool traceAdvised,
        bool chineseMode, long long argument1, long long argument2)
    {
        if (!IsFirefoxHost()) return;
        wchar_t localAppData[MAX_PATH] = {};
        wchar_t productDirectory[MAX_PATH] = {};
        wchar_t parentDirectory[MAX_PATH] = {};
        wchar_t directory[MAX_PATH] = {};
        wchar_t markerPath[MAX_PATH] = {};
        wchar_t logPath[MAX_PATH] = {};
        const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData,
            ARRAYSIZE(localAppData));
        if (!length || length >= ARRAYSIZE(localAppData) ||
            FAILED(StringCchPrintfW(productDirectory, ARRAYSIZE(productDirectory),
                L"%s\\o_tpm", localAppData)) ||
            FAILED(StringCchPrintfW(parentDirectory, ARRAYSIZE(parentDirectory),
                L"%s\\Diagnostics", productDirectory)) ||
            FAILED(StringCchPrintfW(directory, ARRAYSIZE(directory),
                L"%s\\FirefoxCommitTrace", parentDirectory)) ||
            FAILED(StringCchPrintfW(markerPath, ARRAYSIZE(markerPath),
                L"%s\\capture.enabled", directory))) return;
        WIN32_FILE_ATTRIBUTE_DATA marker = {};
        if (!GetFileAttributesExW(markerPath, GetFileExInfoStandard, &marker) ||
            (marker.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            return;
        FILETIME nowFileTime = {};
        GetSystemTimeAsFileTime(&nowFileTime);
        ULARGE_INTEGER now = {}, modified = {};
        now.LowPart = nowFileTime.dwLowDateTime; now.HighPart = nowFileTime.dwHighDateTime;
        modified.LowPart = marker.ftLastWriteTime.dwLowDateTime;
        modified.HighPart = marker.ftLastWriteTime.dwHighDateTime;
        if (now.QuadPart < modified.QuadPart ||
            now.QuadPart - modified.QuadPart > 180ULL * 10000000ULL) return;
        if (FAILED(StringCchPrintfW(logPath, ARRAYSIZE(logPath),
                L"%s\\commit-trace-%lu-%llu.csv", directory,
                GetCurrentProcessId(), g_commitDiagnosticSession))) return;
        LARGE_INTEGER qpc = {}, frequency = {};
        QueryPerformanceCounter(&qpc);
        QueryPerformanceFrequency(&frequency);
        const ULONGLONG utcMilliseconds = (now.QuadPart - 116444736000000000ULL) / 10000ULL;
        char line[640] = {};
        if (FAILED(StringCchPrintfA(line, ARRAYSIZE(line),
                "%llu,%lu,%lu,%s,%d,%d,%d,%d,%d,%lld,%lld,%llu,%lld,%lld\r\n",
                GetTickCount64(), GetCurrentProcessId(), GetCurrentThreadId(), eventName,
                isActive ? 1 : 0, shiftPending ? 1 : 0, shiftWasUsed ? 1 : 0,
                traceAdvised ? 1 : 0, chineseMode ? 1 : 0, argument1, argument2,
                utcMilliseconds, qpc.QuadPart, frequency.QuadPart))) return;
        AcquireSRWLockExclusive(&g_shiftDiagnosticLock);
        HANDLE file = CreateFileW(logPath, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            g_shiftDiagnosticFileInitialized ? OPEN_EXISTING : CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            BY_HANDLE_FILE_INFORMATION info = {};
            if (GetFileInformationByHandle(file, &info) &&
                !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && info.nNumberOfLinks == 1) {
                DWORD written = 0;
                if (!g_shiftDiagnosticFileInitialized) {
                    const char header[] = "time_ms,pid,tid,event,active,shift_pending,shift_used,"
                        "trace_advised,chinese_mode,arg1,arg2,utc_ms,qpc_ticks,qpc_frequency\r\n";
                    if (WriteFile(file, header, sizeof(header) - 1, &written, nullptr))
                        g_shiftDiagnosticFileInitialized = true;
                }
                LARGE_INTEGER size = {};
                if (g_shiftDiagnosticFileInitialized && GetFileSizeEx(file, &size) &&
                    size.QuadPart + std::strlen(line) <= 1024 * 1024)
                    WriteFile(file, line, static_cast<DWORD>(std::strlen(line)), &written, nullptr);
            }
            CloseHandle(file);
        }
        ReleaseSRWLockExclusive(&g_shiftDiagnosticLock);
    }

#define KEYKEY_SHIFT_DIAGNOSTIC(eventName, argument1, argument2) \
    do { \
        if (!IsSecureInputMode()) { \
            WriteShiftDiagnosticEvent(eventName, m_isActive != FALSE, \
                m_shiftDownTick != 0, m_shiftWasUsed, \
                m_keyTraceSinkCookie != TF_INVALID_COOKIE, m_chineseMode, \
                static_cast<long long>(argument1), static_cast<long long>(argument2)); \
        } \
    } while (false)
#define KEYKEY_DIAGNOSTIC_SCOPE(enter, leave) \
    DiagnosticCallbackScope diagnosticCallbackScope(this, enter, leave)
#else
#define KEYKEY_SHIFT_DIAGNOSTIC(eventName, argument1, argument2) ((void)0)
#define KEYKEY_DIAGNOSTIC_SCOPE(enter, leave) ((void)0)
#endif

    bool IsShiftKey(WPARAM virtualKey)
    {
        return virtualKey == VK_SHIFT || virtualKey == VK_LSHIFT ||
            virtualKey == VK_RSHIFT;
    }

    HRESULT CreateLangBarItemManager(ITfLangBarItemMgr** manager)
    {
        if (!manager)
            return E_INVALIDARG;
        *manager = nullptr;

        HMODULE module = GetModuleHandleW(L"msctf.dll");
        if (!module)
            module = LoadLibraryW(L"msctf.dll");
        if (!module)
            return HRESULT_FROM_WIN32(GetLastError());

        using CreateLangBarItemManagerProc = HRESULT(WINAPI*)(ITfLangBarItemMgr**);
        auto createManager = reinterpret_cast<CreateLangBarItemManagerProc>(
            GetProcAddress(module, "TF_CreateLangBarItemMgr"));
        const HRESULT hr = createManager
            ? createManager(manager)
            : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);

        return hr;
    }

    bool CandidateKeyCodeAt(const std::wstring& candidateKeys, size_t candidateIndex,
        unsigned int* keyCode)
    {
        if (!keyCode)
            return false;

        size_t offset = 0;
        for (size_t index = 0; index <= candidateIndex; ++index) {
            if (offset >= candidateKeys.size() || candidateKeys[offset] == L' ')
                return false;

            const wchar_t first = candidateKeys[offset++];
            if (first >= 0xd800 && first <= 0xdbff && offset < candidateKeys.size()) {
                const wchar_t second = candidateKeys[offset];
                if (second >= 0xdc00 && second <= 0xdfff) {
                    ++offset;
                    if (index == candidateIndex) {
                        *keyCode = 0x10000 + ((first - 0xd800) << 10) +
                            (second - 0xdc00);
                        return true;
                    }
                    continue;
                }
            }

            if (first >= 0xdc00 && first <= 0xdfff)
                return false;
            if (index == candidateIndex) {
                *keyCode = static_cast<unsigned int>(first);
                return true;
            }
        }
        return false;
    }
}

#if defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
class KeyKeyTextService::DiagnosticCallbackScope
{
public:
    DiagnosticCallbackScope(const KeyKeyTextService* service, const char* enter,
        const char* leave) : m_service(service), m_leave(leave)
    {
        ++g_commitDiagnosticDepth;
        m_service->LogDiagnosticEvent(enter, g_commitDiagnosticDepth,
            m_service->m_stateGeneration);
    }
    ~DiagnosticCallbackScope()
    {
        m_service->LogDiagnosticEvent(m_leave, g_commitDiagnosticDepth,
            m_service->m_stateGeneration);
        --g_commitDiagnosticDepth;
    }
private:
    const KeyKeyTextService* m_service;
    const char* m_leave;
};
#endif

class KeyKeyTextService::PopupLayoutSession final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, ITfEditSession>
{
public:
    PopupLayoutSession(KeyKeyTextService* service, ITfContext* context)
        : m_service(service), m_context(context) {}
    ~PopupLayoutSession()
    {
        if (m_service->m_pendingLayout == this) {
            m_service->m_pendingLayout = nullptr;
            m_service->SchedulePopupRecheck();
        }
    }
    STDMETHODIMP DoEditSession(TfEditCookie cookie) override
    {
        if (m_service->m_pendingLayout != this)
            return S_OK;
        if (!m_service->IsCurrentPopup(m_context.Get())) {
            if (m_service->m_pendingLayout == this)
                m_service->DismissNativePopup();
            return S_OK;
        }
        if (m_service->m_pendingLayout != this)
            return S_OK;
        const auto popup = m_service->m_nativePopup;
        auto policy = KeyKeyTSF::InputScopePolicy::Normal;
        KeyKeyTSF::ReadInputScopePolicyInEditSession(m_context.Get(), cookie, &policy);
        if (m_service->m_pendingLayout != this)
            return S_OK;
        if (policy == KeyKeyTSF::InputScopePolicy::Secure) {
            m_service->EnterDirectInputMode(m_context.Get(), policy);
            return S_OK;
        }
        if (policy != KeyKeyTSF::InputScopePolicy::Normal) {
            m_service->DismissNativePopup();
            return S_OK;
        }
        KeyKeyTSF::PopupAnchor anchor;
        const bool found = m_service->ResolvePopupAnchor(cookie, m_context.Get(), &anchor);
        if (m_service->m_pendingLayout != this || popup != m_service->m_nativePopup)
            return S_OK;
        bool positioned = false;
        if (found && popup == NativePopup::Candidate) {
            positioned = m_service->m_candidateWindow.Reposition(anchor.caret, anchor.owner,
                anchor.Dock(), anchor.Document());
            if (!positioned && m_service->m_pendingLayout == this)
                positioned = m_service->m_candidateWindow.Update(m_service->m_state, anchor.caret,
                    anchor.owner, anchor.Dock(), anchor.Document());
        }
        else if (found && popup == NativePopup::Hint) {
            positioned = m_service->m_compositionHintWindow.Reposition(anchor.caret, anchor.owner, anchor.Dock());
            if (!positioned && m_service->m_pendingLayout == this)
                positioned = m_service->m_compositionHintWindow.Update(m_service->m_state.compositionText,
                    anchor.caret, nullptr, m_service->m_state.compositionError, anchor.owner, anchor.Dock());
            if (positioned && m_service->m_pendingLayout == this)
                m_service->BeginErrorRecovery();
        }
        if (m_service->m_pendingLayout != this)
            return S_OK;
        if (!positioned) {
            m_service->m_candidateWindow.Hide();
            m_service->m_compositionHintWindow.Hide();
            m_service->CancelErrorRecovery();
        }
        if (m_service->m_pendingLayout == this) {
            m_service->m_pendingLayout = nullptr;
            m_service->TrackPopupLocation(positioned, anchor);
        }
        return S_OK;
    }
private:
    Microsoft::WRL::ComPtr<KeyKeyTextService> m_service;
    Microsoft::WRL::ComPtr<ITfContext> m_context;
};

// This edit session can outlive focus or deactivation. It only ends its own
// confirmed composition and never looks up the current selection or writes text.
class KeyKeyTextService::DeferredCommitEnd final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, ITfEditSession>
{
public:
    DeferredCommitEnd(ITfContext* context, ITfComposition* composition)
        : m_context(context), m_composition(composition)
    { InterlockedIncrement(&g_moduleReferenceCount); }

    ~DeferredCommitEnd() { InterlockedDecrement(&g_moduleReferenceCount); }

    ITfContext* Context() const { return m_context.Get(); }
    ITfComposition* Composition() const { return m_composition.Get(); }
    bool Attempted() const { return m_attempted; }

    void MarkEnded()
    {
        m_composition.Reset();
        m_context.Reset();
    }

    STDMETHODIMP DoEditSession(TfEditCookie cookie) override
    {
        if (!m_composition) return S_OK;
        if (m_ending) return TF_E_LOCKED;
        m_attempted = true;
        m_ending = true;
        // An owner termination callback can release the tracked composition here.
        auto composition = m_composition;
        const HRESULT result = composition->EndComposition(cookie);
        m_ending = false;
        if (SUCCEEDED(result) || result == E_UNEXPECTED || !m_composition) {
            MarkEnded();
            return S_OK;
        }
        return result;
    }

private:
    Microsoft::WRL::ComPtr<ITfContext> m_context;
    Microsoft::WRL::ComPtr<ITfComposition> m_composition;
    bool m_ending = false;
    bool m_attempted = false;
};

class KeyKeyTextService::EditSession final : public ITfEditSession
{
public:
    EditSession(KeyKeyTextService* service, ITfContext* context,
        unsigned int stateGeneration, const KeyKeyTSF::EngineState& state)
        : m_referenceCount(1), m_service(service), m_context(context)
        , m_stateGeneration(stateGeneration), m_state(state)
    {
        m_service->AddRef();
        m_context->AddRef();
    }

    STDMETHODIMP QueryInterface(REFIID iid, void** result) override
    {
        if (!result)
            return E_INVALIDARG;
        *result = nullptr;
        if (iid == IID_IUnknown || iid == IID_ITfEditSession) {
            *result = static_cast<ITfEditSession*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    STDMETHODIMP_(ULONG) AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&m_referenceCount));
    }

    STDMETHODIMP_(ULONG) Release() override
    {
        const LONG references = InterlockedDecrement(&m_referenceCount);
        if (!references)
            delete this;
        return static_cast<ULONG>(references);
    }

    STDMETHODIMP DoEditSession(TfEditCookie editCookie) override
    {
        m_executed = true;
        const HRESULT hr = m_service->ApplyEngineState(editCookie, m_context, m_state,
            m_stateGeneration, &m_textAccepted);
        m_service->LogEditSessionResult(hr);
        return hr;
    }

    bool Executed() const { return m_executed; }
    bool TextAccepted() const { return m_textAccepted; }

private:
    ~EditSession()
    {
        KeyKeyTSF::SecureClearEngineState(&m_state);
        m_context->Release();
        m_service->Release();
    }

    LONG m_referenceCount;
    KeyKeyTextService* m_service;
    ITfContext* m_context;
    unsigned int m_stateGeneration;
    KeyKeyTSF::EngineState m_state;
    bool m_executed = false;
    bool m_textAccepted = false;
};

    class KeyKeyTextService::CompositionCancellationEditSession final : public ITfEditSession
    {
    public:
        CompositionCancellationEditSession(ITfContext* context,
            ITfComposition* composition, KeyKeyTextService* reloadService,
            unsigned int generation)
            : m_referenceCount(1), m_context(context), m_composition(composition),
              m_reloadService(reloadService), m_generation(generation), m_completed(false)
        {
            m_context->AddRef();
            m_composition->AddRef();
            if (m_reloadService)
                m_reloadService->AddRef();
        }

        STDMETHODIMP QueryInterface(REFIID iid, void** result) override
        {
            if (!result)
                return E_INVALIDARG;
            *result = nullptr;
            if (iid == IID_IUnknown || iid == IID_ITfEditSession) {
                *result = static_cast<ITfEditSession*>(this);
                AddRef();
                return S_OK;
            }
            return E_NOINTERFACE;
        }

        STDMETHODIMP_(ULONG) AddRef() override
        {
            return static_cast<ULONG>(InterlockedIncrement(&m_referenceCount));
        }

        STDMETHODIMP_(ULONG) Release() override
        {
            const LONG references = InterlockedDecrement(&m_referenceCount);
            if (!references)
                delete this;
            return static_cast<ULONG>(references);
        }

#if defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
        void AllowDiagnostic(bool allowed) { m_diagnosticAllowed = allowed; }
        void TraceCancellation(const char* eventName, long long argument1, long long argument2)
        {
            if (m_diagnosticAllowed)
                WriteShiftDiagnosticEvent(eventName, false, false, false, false,
                    false, argument1, argument2);
        }
#endif
        STDMETHODIMP DoEditSession(TfEditCookie editCookie) override
        {
            ITfRange* range = nullptr;
            HRESULT hr = m_composition->GetRange(&range);
            if (hr == E_UNEXPECTED) {
                Complete(S_OK);
                return S_OK;
            }
            if (FAILED(hr)) {
                Complete(hr);
                return hr;
            }

            // Ending a composition alone preserves its range as ordinary text.
            // Remove the unconfirmed text first so a focus change cannot commit it.
#if defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
            TraceCancellation("Text.Set.Cancel.Before", 0, 0);
#endif
            hr = range->SetText(editCookie, 0, L"", 0);
#if defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
            TraceCancellation("Text.Set.Cancel.After", hr, 0);
#endif
            range->Release();
            if (FAILED(hr)) {
                Complete(hr);
                return hr;
            }

#if defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
            TraceCancellation("Composition.End.Cancel.Before", 0, 0);
#endif
            hr = m_composition->EndComposition(editCookie);
#if defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
            TraceCancellation("Composition.End.Cancel.After", hr, 0);
#endif
            hr = hr == E_UNEXPECTED ? S_OK : hr;
            Complete(hr);
            return hr;
        }

    private:
        ~CompositionCancellationEditSession()
        {
            if (!m_completed)
                Complete(E_ABORT);
            m_composition->Release();
            m_context->Release();
            if (m_reloadService)
                m_reloadService->Release();
        }

        void Complete(HRESULT result)
        {
            m_completed = true;
            if (m_reloadService)
                m_reloadService->OnReloadCancellationFinished(m_context, m_composition,
                    m_generation, result);
        }

        LONG m_referenceCount;
        ITfContext* m_context;
        ITfComposition* m_composition;
        KeyKeyTextService* m_reloadService;
        unsigned int m_generation;
        bool m_completed;
#if defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
        bool m_diagnosticAllowed = false;
#endif
    };

HRESULT KeyKeyTextService::CreateInstance(IUnknown* outer, REFIID iid, void** result)
{
    if (!result)
        return E_INVALIDARG;
    *result = nullptr;
    if (outer)
        return CLASS_E_NOAGGREGATION;

    KeyKeyTextService* service = new (std::nothrow) KeyKeyTextService();
    if (!service)
        return E_OUTOFMEMORY;

    const HRESULT hr = service->QueryInterface(iid, result);
    service->Release();
    return hr;
}

KeyKeyTextService::KeyKeyTextService()
    : m_referenceCount(1)
    , m_threadManager(nullptr)
    , m_uiElementManager(nullptr)
    , m_clientId(TF_CLIENTID_NULL)
    , m_threadManagerSinkCookie(TF_INVALID_COOKIE)
    , m_keyTraceSinkCookie(TF_INVALID_COOKIE)
    , m_inputModeCompartment(nullptr)
    , m_inputModeSinkCookie(TF_INVALID_COOKIE)
    , m_globalModeCompartment(nullptr)
    , m_globalModeSinkCookie(TF_INVALID_COOKIE)
    , m_isActive(FALSE)
    , m_isUiLessMode(false)
    , m_secureActivation(false)
    , m_candidateListUiElement(nullptr)
    , m_candidateUiElementId(TF_INVALID_UIELEMENTID)
    , m_langBarManager(nullptr)
    , m_outputStateItem(nullptr)
    , m_focusedContext(nullptr)
    , m_composition(nullptr)
    , m_activeEngine(ActiveEngine::None)
    , m_stateGeneration(0)
    , m_hasTableRevision(false)
    , m_reloadCancellationPending(false)
    , m_reloadCancellationFailed(false)
    , m_reloadCancellationGeneration(0)
    , m_shiftDownTick(0)
    , m_shiftWasUsed(false)
    , m_inputScopePolicy(KeyKeyTSF::InputScopePolicy::Normal)
    , m_chineseMode(true)
    , m_deferFirefoxCandidateEnd(IsFirefoxHost())
    , m_fullWidthMode(false)
    , m_simplifiedOutput(false)
{
    m_candidateWindow.SetSelectionHandler(CandidateSelectionHandler, this);
    m_compositionHintWindow.SetErrorRecoveryHandler(ErrorRecoveryHandler, this);
    m_candidateWindow.SetLayoutChangedHandler(PopupDisplayChangedHandler, this);
    m_compositionHintWindow.SetLayoutChangedHandler(PopupDisplayChangedHandler, this);
    m_candidateListUiElement = new (std::nothrow) KeyKeyTSF::CandidateListUIElement();
    if (m_candidateListUiElement) {
        m_candidateListUiElement->SetHandlers(CandidateSelectionHandler,
            CandidateAbortHandler, CandidateVisibilityHandler, this);
    }
    InterlockedIncrement(&g_moduleReferenceCount);
}

KeyKeyTextService::~KeyKeyTextService()
{
    Deactivate();
    if (m_candidateListUiElement) {
        m_candidateListUiElement->Release();
        m_candidateListUiElement = nullptr;
    }
    InterlockedDecrement(&g_moduleReferenceCount);
}

STDMETHODIMP KeyKeyTextService::QueryInterface(REFIID iid, void** result)
{
    if (!result)
        return E_INVALIDARG;
    *result = nullptr;

    if (iid == IID_IUnknown || iid == IID_ITfTextInputProcessorEx)
        *result = static_cast<ITfTextInputProcessorEx*>(this);
    else if (iid == IID_ITfTextInputProcessor)
        *result = static_cast<ITfTextInputProcessor*>(
            static_cast<ITfTextInputProcessorEx*>(this));
    else if (iid == IID_ITfKeyEventSink)
        *result = static_cast<ITfKeyEventSink*>(this);
    else if (iid == IID_ITfKeyTraceEventSink)
        *result = static_cast<ITfKeyTraceEventSink*>(this);
    else if (iid == IID_ITfThreadMgrEventSink)
        *result = static_cast<ITfThreadMgrEventSink*>(this);
    else if (iid == IID_ITfTextLayoutSink)
        *result = static_cast<ITfTextLayoutSink*>(this);
    else if (iid == IID_ITfCompartmentEventSink)
        *result = static_cast<ITfCompartmentEventSink*>(this);
    else if (iid == IID_ITfCompositionSink)
        *result = static_cast<ITfCompositionSink*>(this);
#if defined(OPENTPM_STANDARD_INSTALL)
    else if (iid == __uuidof(ITfActiveLanguageProfileNotifySink))
        *result = static_cast<ITfActiveLanguageProfileNotifySink*>(this);
#endif
    else
        return E_NOINTERFACE;

    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) KeyKeyTextService::AddRef()
{
    return static_cast<ULONG>(InterlockedIncrement(&m_referenceCount));
}

STDMETHODIMP_(ULONG) KeyKeyTextService::Release()
{
    const LONG references = InterlockedDecrement(&m_referenceCount);
    if (!references)
        delete this;
    return static_cast<ULONG>(references);
}

STDMETHODIMP KeyKeyTextService::Activate(ITfThreadMgr* threadManager, TfClientId clientId)
{
    return ActivateWithFlags(threadManager, clientId, 0);
}

STDMETHODIMP KeyKeyTextService::ActivateEx(ITfThreadMgr* threadManager, TfClientId clientId,
    DWORD flags)
{
    return ActivateWithFlags(threadManager, clientId, flags);
}

HRESULT KeyKeyTextService::ActivateWithFlags(ITfThreadMgr* threadManager, TfClientId clientId,
    DWORD flags)
{
    if (!m_isActive)
        m_secureActivation = (flags & TF_TMAE_SECUREMODE) != 0;
    else if ((flags & TF_TMAE_SECUREMODE) != 0)
        m_secureActivation = true;
    KEYKEY_SHIFT_DIAGNOSTIC("Activate.Begin", clientId, threadManager != nullptr);
    if (!threadManager)
        return E_INVALIDARG;
    if (m_isActive) {
        if (m_secureActivation)
            EnterDirectInputMode(m_focusedContext, KeyKeyTSF::InputScopePolicy::Secure);
        KEYKEY_SHIFT_DIAGNOSTIC("Activate.AlreadyActive", clientId, 0);
        return S_OK;
    }

    m_threadManager = threadManager;
    m_threadManager->AddRef();
    m_clientId = clientId;
#if defined(OPENTPM_STANDARD_INSTALL)
    const unsigned methods = KeyKeyTSF::InstallLayout::InstalledMethods(g_moduleInstance);
    for (unsigned index = 0; index < 3; ++index) {
        if (methods & (1u << index)) { m_profileMethod = static_cast<KeyKeyTSF::InputMethod>(index); break; }
    }
    ITfInputProcessorProfileMgr* profiles = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
        __uuidof(ITfInputProcessorProfileMgr), reinterpret_cast<void**>(&profiles)))) {
        TF_INPUTPROCESSORPROFILE active = {};
        if (SUCCEEDED(profiles->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &active)) &&
            active.clsid == CLSID_KeyKeyTextService)
            KeyKeyTSF::InputMethodFromProfile(active.guidProfile, &m_profileMethod);
        profiles->Release();
    }
#endif
    m_isUiLessMode = (flags & TF_TMF_UIELEMENTENABLEDONLY) != 0;

    if (m_candidateListUiElement) {
        [[maybe_unused]] const HRESULT uiElementHr = m_threadManager->QueryInterface(IID_ITfUIElementMgr,
            reinterpret_cast<void**>(&m_uiElementManager));
        KEYKEY_SHIFT_DIAGNOSTIC("Activate.UiElementMgr", uiElementHr,
            m_uiElementManager != nullptr);
    }

    ITfKeystrokeMgr* keyManager = nullptr;
    HRESULT hr = m_threadManager->QueryInterface(IID_ITfKeystrokeMgr,
        reinterpret_cast<void**>(&keyManager));
    if (SUCCEEDED(hr)) {
        hr = keyManager->AdviseKeyEventSink(m_clientId,
            static_cast<ITfKeyEventSink*>(this), TRUE);
        if (SUCCEEDED(hr)) {
            keyManager->PreserveKey(m_clientId, kKeyKeySimplifiedOutput,
                &kSimplifiedOutputKey, kSimplifiedOutputKeyDescription,
                ARRAYSIZE(kSimplifiedOutputKeyDescription) - 1);
            keyManager->PreserveKey(m_clientId, kKeyKeyTraditionalOutput,
                &kTraditionalOutputKey, kTraditionalOutputKeyDescription,
                ARRAYSIZE(kTraditionalOutputKeyDescription) - 1);
        }
        keyManager->Release();
    }
    KEYKEY_SHIFT_DIAGNOSTIC("Activate.KeySink", hr, 0);
    if (FAILED(hr)) {
        KEYKEY_SHIFT_DIAGNOSTIC("Activate.Fail.KeySink", hr, 0);
        Deactivate();
        return hr;
    }

    ITfSource* source = nullptr;
    hr = m_threadManager->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&source));
    if (SUCCEEDED(hr)) {
        hr = source->AdviseSink(IID_ITfThreadMgrEventSink,
            static_cast<ITfThreadMgrEventSink*>(this), &m_threadManagerSinkCookie);
        KEYKEY_SHIFT_DIAGNOSTIC("Activate.ThreadSink", hr, 0);
        if (SUCCEEDED(hr)) {
#if defined(OPENTPM_STANDARD_INSTALL)
            hr = source->AdviseSink(__uuidof(ITfActiveLanguageProfileNotifySink),
                static_cast<ITfActiveLanguageProfileNotifySink*>(this), &m_profileSinkCookie);
#endif
            const HRESULT keyTraceHr = source->AdviseSink(IID_ITfKeyTraceEventSink,
                static_cast<ITfKeyTraceEventSink*>(this), &m_keyTraceSinkCookie);
            if (FAILED(keyTraceHr))
                m_keyTraceSinkCookie = TF_INVALID_COOKIE;
            KEYKEY_SHIFT_DIAGNOSTIC("Activate.KeyTraceSink", keyTraceHr,
                m_keyTraceSinkCookie != TF_INVALID_COOKIE);
        }
        source->Release();
    }
    if (FAILED(hr)) {
        KEYKEY_SHIFT_DIAGNOSTIC("Activate.Fail.ThreadSink", hr, 0);
        Deactivate();
        return hr;
    }

    InitializeInputModeCompartment();
    InitializeGlobalModeCompartment();
    SynchronizeChineseModeAtActivation();

    if (!StartActiveEngine()) {
        KEYKEY_SHIFT_DIAGNOSTIC("Activate.Fail.Engine", 0, 0);
        Deactivate();
        return E_FAIL;
    }

    RegisterLangBarItems();

    m_isActive = TRUE;
    KEYKEY_SHIFT_DIAGNOSTIC("Activate.Active", clientId, 0);
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::Deactivate()
{
    // TSF retains any queued end sessions. Release our tracking references
    // outside the container in case a COM release calls back into this service.
    decltype(m_pendingCommitEnds) pendingEnds;
    pendingEnds.swap(m_pendingCommitEnds);
    SetNativePopup(NativePopup::None);
    ClearPopupAnchor();
    if (m_popupRecheckWindow) {
        DestroyWindow(m_popupRecheckWindow);
        UnregisterClassW(L"KeyKeyTSFPopupRecheck", g_moduleInstance);
    }
    CancelErrorRecovery();
    KEYKEY_SHIFT_DIAGNOSTIC("Deactivate.Begin", m_threadManager != nullptr, 0);
    if (!m_threadManager) {
        KEYKEY_SHIFT_DIAGNOSTIC("Deactivate.NoThreadManager", 0, 0);
        return S_OK;
    }

    // Invalidate pending state and cancel any unconfirmed document composition
    // while the TSF client id and old context are still available.
    SetFocusedContext(nullptr);

    if (m_threadManagerSinkCookie != TF_INVALID_COOKIE ||
        m_keyTraceSinkCookie != TF_INVALID_COOKIE
#if defined(OPENTPM_STANDARD_INSTALL)
        || m_profileSinkCookie != TF_INVALID_COOKIE
#endif
        ) {
        ITfSource* source = nullptr;
        if (SUCCEEDED(m_threadManager->QueryInterface(IID_ITfSource,
            reinterpret_cast<void**>(&source)))) {
            if (m_keyTraceSinkCookie != TF_INVALID_COOKIE)
                source->UnadviseSink(m_keyTraceSinkCookie);
            if (m_threadManagerSinkCookie != TF_INVALID_COOKIE)
                source->UnadviseSink(m_threadManagerSinkCookie);
#if defined(OPENTPM_STANDARD_INSTALL)
            if (m_profileSinkCookie != TF_INVALID_COOKIE) source->UnadviseSink(m_profileSinkCookie);
#endif
            source->Release();
        }
        m_threadManagerSinkCookie = TF_INVALID_COOKIE;
        m_keyTraceSinkCookie = TF_INVALID_COOKIE;
#if defined(OPENTPM_STANDARD_INSTALL)
        m_profileSinkCookie = TF_INVALID_COOKIE;
#endif
    }

    ITfKeystrokeMgr* keyManager = nullptr;
    if (SUCCEEDED(m_threadManager->QueryInterface(IID_ITfKeystrokeMgr,
        reinterpret_cast<void**>(&keyManager)))) {
        keyManager->UnpreserveKey(kKeyKeySimplifiedOutput, &kSimplifiedOutputKey);
        keyManager->UnpreserveKey(kKeyKeyTraditionalOutput, &kTraditionalOutputKey);
        keyManager->UnadviseKeyEventSink(m_clientId);
        keyManager->Release();
    }

    DeactivateActiveEngine();
    m_cinEngine.UnloadTable();
    m_preparedInputEngine.reset();
    m_hasTableRevision = false;
    ++m_reloadCancellationGeneration;
    m_reloadCancellationPending = false;
    m_reloadCancellationFailed = false;
    UnregisterLangBarItems();
    ReleaseInputModeCompartment();
    ReleaseGlobalModeCompartment();
    m_activeEngine = ActiveEngine::None;
    if (m_uiElementManager) {
        m_uiElementManager->Release();
        m_uiElementManager = nullptr;
    }
    m_threadManager->Release();
    m_threadManager = nullptr;
    m_clientId = TF_CLIENTID_NULL;
    m_isActive = FALSE;
    m_isUiLessMode = false;
    m_secureActivation = false;
    m_shiftDownTick = 0;
    m_shiftWasUsed = false;
    m_inputScopePolicy = KeyKeyTSF::InputScopePolicy::Normal;
    m_chineseMode = true;
    m_fullWidthMode = false;
    m_simplifiedOutput = false;
    KEYKEY_SHIFT_DIAGNOSTIC("Deactivate.End", 0, 0);
    return S_OK;
}

#if defined(OPENTPM_STANDARD_INSTALL)
STDMETHODIMP KeyKeyTextService::OnActivated(REFCLSID service, REFGUID profile, BOOL active)
{
    KeyKeyTSF::InputMethod method;
    if (!active || service != CLSID_KeyKeyTextService ||
        !KeyKeyTSF::InputMethodFromProfile(profile, &method)) return S_OK;
    if (method == m_profileMethod) return S_OK;
    m_profileMethod = method;
    if (!m_isActive) return S_OK;
    ClearEngineState();
    DeactivateActiveEngine();
    m_preparedInputEngine.reset();
    m_cinEngine.UnloadTable();
    m_hasTableRevision = false;
    if (m_composition) RequestCompositionCancellation(m_focusedContext, true);
    RefreshManagedTable();
    return S_OK;
}
#endif

void KeyKeyTextService::ClearEngineState()
{
    SetNativePopup(NativePopup::None);
    ClearPopupAnchor();
    KEYKEY_SHIFT_DIAGNOSTIC("Engine.Clear", m_stateGeneration, m_composition != nullptr);
    CancelErrorRecovery();
    m_errorRecoveryAttempted = false;
    ++m_stateGeneration;
    EndCandidateUiElement();
    m_candidateWindow.Hide();
    m_compositionHintWindow.Hide();
    KeyKeyTSF::SecureClearEngineState(&m_state);
}

HRESULT KeyKeyTextService::SetCompositionErrorPolicy(KeyKeyTSF::CompositionErrorPolicy policy)
{
    const HRESULT hr = KeyKeyTSF::FunctionMenu::SetErrorPolicy(policy);
    if (SUCCEEDED(hr)) {
        CancelErrorRecovery();
        m_errorRecoveryAttempted = false;
    }
    return hr;
}

void KeyKeyTextService::CancelErrorRecovery()
{
    m_compositionHintWindow.CancelErrorRecoveryTimer();
    m_errorRecoveryPending = false;
}

void KeyKeyTextService::BeginErrorRecovery()
{
    if (m_errorRecoveryPending || m_errorRecoveryAttempted || !m_isActive ||
        !m_focusedContext || IsDirectInputMode() || !m_chineseMode ||
        m_activeEngine != ActiveEngine::Cin || !m_state.compositionError)
        return;
    const auto policy = KeyKeyTSF::FunctionMenu::ErrorPolicy();
    if (policy == KeyKeyTSF::CompositionErrorPolicy::Keep ||
        !m_compositionHintWindow.StartErrorRecoveryTimer())
        return;
    m_pendingErrorPolicy = policy;
    m_errorRecoveryGeneration = m_stateGeneration;
    m_errorRecoveryPending = true;
    // A Shift tap started during the red interval must not switch modes later.
    m_shiftWasUsed = true;
}

void CALLBACK KeyKeyTextService::ErrorRecoveryHandler(void* context)
{
    auto service = static_cast<KeyKeyTextService*>(context);
    service->AddRef();
    service->OnErrorRecoveryTimer();
    service->Release();
}

void KeyKeyTextService::OnErrorRecoveryTimer()
{
    if (!m_errorRecoveryPending)
        return;
    const unsigned int generation = m_errorRecoveryGeneration;
    const auto policy = m_pendingErrorPolicy;
    CancelErrorRecovery();
    // Revalidate focus and scope on the TSF thread; never send Backspace to a host.
    if (m_threadManager)
        RefreshFocusedContext();
    if (!m_isActive || !m_focusedContext || generation != m_stateGeneration ||
        m_activeEngine != ActiveEngine::Cin || !m_chineseMode || !m_state.compositionError)
        return;
    const auto scope = GetInputScopePolicy(m_focusedContext);
    if (scope != KeyKeyTSF::InputScopePolicy::Normal) {
        EnterDirectInputMode(m_focusedContext, scope);
        return;
    }
    if (!RefreshManagedTable() || generation != m_stateGeneration)
        return;
    m_errorRecoveryAttempted = true;
    m_cinEngine.RecoverCompositionError(policy, &m_state);
    // Outside a key handler TSF requires an asynchronous edit request.
    if (FAILED(RequestCompositionUpdate(m_focusedContext, true)))
        m_compositionHintWindow.Hide();
}

bool KeyKeyTextService::DiscardErrorRecoveryKey(WPARAM virtualKey)
{
    if (m_errorRecoveryPending)
        m_compositionHintWindow.CompleteErrorRecoveryIfDue();
    if (!m_errorRecoveryPending || HasCommandModifier() ||
        (GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000))
        return false;
    switch (virtualKey) {
    case VK_BACK: case VK_TAB: case VK_RETURN: case VK_ESCAPE:
    case VK_PRIOR: case VK_NEXT: case VK_END: case VK_HOME:
    case VK_LEFT: case VK_UP: case VK_RIGHT: case VK_DOWN:
    case VK_INSERT: case VK_DELETE:
        return true;
    default:
        return IsRoutableKey(virtualKey);
    }
}

bool KeyKeyTextService::IsChineseMode() const
{
    return !IsDirectInputMode() && m_chineseMode;
}

bool KeyKeyTextService::InitializeInputModeCompartment()
{
    if (!m_threadManager || m_inputModeCompartment)
        return m_inputModeCompartment != nullptr;

    ITfCompartmentMgr* manager = nullptr;
    HRESULT hr = m_threadManager->QueryInterface(IID_ITfCompartmentMgr,
        reinterpret_cast<void**>(&manager));
    if (SUCCEEDED(hr)) {
        hr = manager->GetCompartment(GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION,
            &m_inputModeCompartment);
        manager->Release();
    }
    if (FAILED(hr)) {
        KEYKEY_SHIFT_DIAGNOSTIC("InputMode.Thread.Unavailable", hr, 0);
        return false;
    }

    ITfSource* source = nullptr;
    if (SUCCEEDED(m_inputModeCompartment->QueryInterface(IID_ITfSource,
        reinterpret_cast<void**>(&source)))) {
        const HRESULT sinkHr = source->AdviseSink(IID_ITfCompartmentEventSink,
            static_cast<ITfCompartmentEventSink*>(this), &m_inputModeSinkCookie);
        if (FAILED(sinkHr))
            m_inputModeSinkCookie = TF_INVALID_COOKIE;
        KEYKEY_SHIFT_DIAGNOSTIC("InputMode.Thread.Advise", sinkHr,
            m_inputModeSinkCookie != TF_INVALID_COOKIE);
        source->Release();
    }
    return true;
}

bool KeyKeyTextService::InitializeGlobalModeCompartment()
{
    if (!m_threadManager || m_globalModeCompartment)
        return m_globalModeCompartment != nullptr;

    ITfCompartmentMgr* manager = nullptr;
    HRESULT hr = m_threadManager->GetGlobalCompartment(&manager);
    if (SUCCEEDED(hr)) {
        hr = manager->GetCompartment(kKeyKeyGlobalChineseMode,
            &m_globalModeCompartment);
        manager->Release();
    }
    if (FAILED(hr)) {
        KEYKEY_SHIFT_DIAGNOSTIC("InputMode.Global.Unavailable", hr, 0);
        return false;
    }

    ITfSource* source = nullptr;
    if (SUCCEEDED(m_globalModeCompartment->QueryInterface(IID_ITfSource,
        reinterpret_cast<void**>(&source)))) {
        const HRESULT sinkHr = source->AdviseSink(IID_ITfCompartmentEventSink,
            static_cast<ITfCompartmentEventSink*>(this), &m_globalModeSinkCookie);
        if (FAILED(sinkHr))
            m_globalModeSinkCookie = TF_INVALID_COOKIE;
        KEYKEY_SHIFT_DIAGNOSTIC("InputMode.Global.Advise", sinkHr,
            m_globalModeSinkCookie != TF_INVALID_COOKIE);
        source->Release();
    }
    return true;
}

void KeyKeyTextService::ReleaseInputModeCompartment()
{
    if (!m_inputModeCompartment)
        return;

    if (m_inputModeSinkCookie != TF_INVALID_COOKIE) {
        ITfSource* source = nullptr;
        if (SUCCEEDED(m_inputModeCompartment->QueryInterface(IID_ITfSource,
            reinterpret_cast<void**>(&source)))) {
            source->UnadviseSink(m_inputModeSinkCookie);
            source->Release();
        }
    }
    m_inputModeSinkCookie = TF_INVALID_COOKIE;
    m_inputModeCompartment->Release();
    m_inputModeCompartment = nullptr;
}

void KeyKeyTextService::ReleaseGlobalModeCompartment()
{
    if (!m_globalModeCompartment)
        return;

    if (m_globalModeSinkCookie != TF_INVALID_COOKIE) {
        ITfSource* source = nullptr;
        if (SUCCEEDED(m_globalModeCompartment->QueryInterface(IID_ITfSource,
            reinterpret_cast<void**>(&source)))) {
            source->UnadviseSink(m_globalModeSinkCookie);
            source->Release();
        }
    }
    m_globalModeSinkCookie = TF_INVALID_COOKIE;
    m_globalModeCompartment->Release();
    m_globalModeCompartment = nullptr;
}

bool KeyKeyTextService::ReadChineseModeFromCompartment(ITfCompartment* compartment,
    bool* chineseMode, LONG* conversionMode) const
{
    if (!compartment || !chineseMode || !conversionMode)
        return false;

    VARIANT value;
    VariantInit(&value);
    const HRESULT hr = compartment->GetValue(&value);
    const bool valid = SUCCEEDED(hr) && value.vt == VT_I4;
    if (valid) {
        *conversionMode = value.lVal;
        *chineseMode = (value.lVal & TF_CONVERSIONMODE_NATIVE) != 0;
    }
    VariantClear(&value);
    return valid;
}

bool KeyKeyTextService::WriteChineseModeToCompartment(ITfCompartment* compartment,
    LONG* conversionMode)
{
    if (!compartment || !conversionMode)
        return false;

    LONG value = 0;
    bool ignoredChineseMode = false;
    ReadChineseModeFromCompartment(compartment, &ignoredChineseMode, &value);
    if (m_chineseMode)
        value |= TF_CONVERSIONMODE_NATIVE;
    else
        value &= ~static_cast<LONG>(TF_CONVERSIONMODE_NATIVE);

    VARIANT desired;
    VariantInit(&desired);
    desired.vt = VT_I4;
    desired.lVal = value;
    const HRESULT hr = compartment->SetValue(m_clientId, &desired);
    VariantClear(&desired);
    if (FAILED(hr))
        return false;
    *conversionMode = value;
    return true;
}

void KeyKeyTextService::SynchronizeChineseModeAtActivation()
{
    bool chineseMode = false;
    LONG conversionMode = 0;
    if (ReadChineseModeFromCompartment(m_inputModeCompartment,
        &chineseMode, &conversionMode)) {
        SetChineseMode(chineseMode);
        KEYKEY_SHIFT_DIAGNOSTIC("InputMode.Activate.Thread", conversionMode,
            chineseMode);
        WriteChineseModeToCompartment(m_globalModeCompartment, &conversionMode);
        return;
    }
    if (ReadChineseModeFromCompartment(m_globalModeCompartment,
        &chineseMode, &conversionMode)) {
        SetChineseMode(chineseMode);
        KEYKEY_SHIFT_DIAGNOSTIC("InputMode.Activate.Global", conversionMode,
            chineseMode);
        WriteChineseModeToCompartment(m_inputModeCompartment, &conversionMode);
        return;
    }

    WriteChineseModeToCompartment(m_inputModeCompartment, &conversionMode);
    WriteChineseModeToCompartment(m_globalModeCompartment, &conversionMode);
    KEYKEY_SHIFT_DIAGNOSTIC("InputMode.Activate.Default", conversionMode,
        m_chineseMode);
}

void KeyKeyTextService::SetChineseMode(bool chineseMode)
{
    KEYKEY_SHIFT_DIAGNOSTIC("Mode.SetChinese", chineseMode, m_chineseMode);
    if (m_chineseMode == chineseMode)
        return;

    m_chineseMode = chineseMode;
    if (!m_isActive)
        return;

    // A code that has not reached Space belongs to the previous mode and
    // must not reappear after the next Shift toggle.
    ClearEngineState();
    DeactivateActiveEngine();
    if (m_focusedContext && m_composition)
        RequestCompositionCancellation(m_focusedContext);
    if (!IsDirectInputMode())
        ActivateActiveEngine();
    if (m_outputStateItem)
        m_outputStateItem->NotifyUpdate(TF_LBI_STATUS | TF_LBI_ICON | TF_LBI_TEXT);
}

bool KeyKeyTextService::IsSimplifiedOutput() const
{
    return m_simplifiedOutput;
}

bool KeyKeyTextService::IsFullWidthMode() const
{
    return !IsDirectInputMode() && m_fullWidthMode;
}

void KeyKeyTextService::ToggleChineseModeFromLangBar()
{
    if (IsDirectInputMode() ||
        GetInputScopePolicy(m_focusedContext) != KeyKeyTSF::InputScopePolicy::Normal)
        return;
    SetChineseMode(!m_chineseMode);

    LONG conversionMode = 0;
    [[maybe_unused]] const bool threadUpdated = WriteChineseModeToCompartment(m_inputModeCompartment,
        &conversionMode);
    [[maybe_unused]] const bool globalUpdated = WriteChineseModeToCompartment(m_globalModeCompartment,
        &conversionMode);
    KEYKEY_SHIFT_DIAGNOSTIC("InputMode.Toggle", conversionMode,
        (threadUpdated ? 1 : 0) | (globalUpdated ? 2 : 0));
}

void KeyKeyTextService::ToggleSimplifiedOutputFromLangBar()
{
    SetSimplifiedOutput(!m_simplifiedOutput);
}

bool KeyKeyTextService::SetSimplifiedOutputFromLangBar(bool enabled)
{
    if (IsDirectInputMode() ||
        GetInputScopePolicy(m_focusedContext) != KeyKeyTSF::InputScopePolicy::Normal)
        return false;
    return SetSimplifiedOutput(enabled);
}

void KeyKeyTextService::OpenErrorReport()
{
    if (IsSecureInputMode() ||
        GetInputScopePolicy(m_focusedContext) == KeyKeyTSF::InputScopePolicy::Secure)
        return;
    ShellExecuteW(nullptr, L"open", kMailRecipient, nullptr, nullptr, SW_SHOWNORMAL);
}

void KeyKeyTextService::SetFocusedContext(ITfContext* context)
{
    KEYKEY_DIAGNOSTIC_SCOPE("Focus.Bind.Enter", "Focus.Bind.Leave");
    KEYKEY_SHIFT_DIAGNOSTIC("Focus.Bind.Target", context != nullptr, context == m_focusedContext);
    if (context == m_focusedContext)
        return;

    KEYKEY_SHIFT_DIAGNOSTIC("Focus.Context.Changed",
        m_focusedContext != nullptr, context != nullptr);
    ITfContext* previousContext = m_focusedContext;
    if (previousContext && m_layoutCookie != TF_INVALID_COOKIE) {
        Microsoft::WRL::ComPtr<ITfSource> source;
        if (SUCCEEDED(previousContext->QueryInterface(IID_PPV_ARGS(&source))) && source)
            source->UnadviseSink(m_layoutCookie);
        m_layoutCookie = TF_INVALID_COOKIE;
    }
    if (context)
        context->AddRef();

    // Context identity is part of both state and cancellation versions.
    // Old callbacks and cancellation retries must never bind to the next field.
    ClearEngineState();
    DeactivateActiveEngine();
    ++m_reloadCancellationGeneration;
    m_reloadCancellationPending = false;
    m_reloadCancellationFailed = false;
    m_shiftDownTick = 0;
    m_shiftWasUsed = false;
    m_preparedInputEngine.reset();
    const bool wasDirectInput = IsDirectInputMode();
    // Unknown fields use the agreed compatibility policy.
    m_inputScopePolicy = KeyKeyTSF::InputScopePolicy::Normal;
    m_focusedContext = context;
    if (context) {
        Microsoft::WRL::ComPtr<ITfSource> source;
        if (SUCCEEDED(context->QueryInterface(IID_PPV_ARGS(&source))) && source)
            source->AdviseSink(IID_ITfTextLayoutSink, static_cast<ITfTextLayoutSink*>(this), &m_layoutCookie);
    }
    if (previousContext) {
        const HRESULT cancellation = RequestCompositionCancellation(previousContext);
        KEYKEY_SHIFT_DIAGNOSTIC("Focus.Composition.Cancel", cancellation, 0);
        (void)cancellation;
    }
    if (previousContext)
        previousContext->Release();
    if (wasDirectInput && m_isActive && m_outputStateItem)
        m_outputStateItem->NotifyUpdate(TF_LBI_STATUS | TF_LBI_ICON | TF_LBI_TEXT);
}

void KeyKeyTextService::RefreshFocusedContext()
{
    ITfDocumentMgr* documentManager = nullptr;
    ITfContext* context = nullptr;
    if (m_threadManager && SUCCEEDED(m_threadManager->GetFocus(&documentManager)) &&
        documentManager) {
        documentManager->GetTop(&context);
    }
    SetFocusedContext(context);
    if (m_focusedContext) {
        const KeyKeyTSF::InputScopePolicy inputScopePolicy =
            GetInputScopePolicy(m_focusedContext);
        if (inputScopePolicy != KeyKeyTSF::InputScopePolicy::Normal)
            EnterDirectInputMode(m_focusedContext, inputScopePolicy);
        else
            ResumeEngineForTextInput();
    }
    RefreshManagedTable();
    if (context)
        context->Release();
    if (documentManager)
        documentManager->Release();
}

void KeyKeyTextService::LogFocusSnapshot(const char* eventName) const
{
#if defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
    HRESULT focusResult = E_FAIL;
    HRESULT topResult = E_FAIL;
    ITfDocumentMgr* documentManager = nullptr;
    ITfContext* context = nullptr;

    if (m_threadManager) {
        focusResult = m_threadManager->GetFocus(&documentManager);
        if (SUCCEEDED(focusResult) && documentManager) {
            topResult = documentManager->GetTop(&context);
        }
    }

    KEYKEY_SHIFT_DIAGNOSTIC(eventName, focusResult, topResult);
    if (SUCCEEDED(topResult) && context) {
        KEYKEY_SHIFT_DIAGNOSTIC(context == m_focusedContext
            ? "Focus.Snapshot.Matched" : "Focus.Snapshot.Mismatch", 0, 0);
    }
    else if (SUCCEEDED(focusResult) && documentManager) {
        KEYKEY_SHIFT_DIAGNOSTIC("Focus.Snapshot.NoTopContext", 0, 0);
    }
    else {
        KEYKEY_SHIFT_DIAGNOSTIC("Focus.Snapshot.NoDocument", 0, 0);
    }

    if (context)
        context->Release();
    if (documentManager)
        documentManager->Release();
#else
    (void)eventName;
#endif
}

void KeyKeyTextService::LogEditSessionResult([[maybe_unused]] HRESULT result)
{
    KEYKEY_SHIFT_DIAGNOSTIC("EditSession.Execute", result, 0);
}

void KeyKeyTextService::LogDiagnosticEvent([[maybe_unused]] const char* eventName,
    [[maybe_unused]] long long argument1, [[maybe_unused]] long long argument2) const
{
    KEYKEY_SHIFT_DIAGNOSTIC(eventName, argument1, argument2);
}

KeyKeyTSF::InputScopePolicy KeyKeyTextService::GetInputScopePolicy(
    ITfContext* context)
{
    if (m_secureActivation)
        return KeyKeyTSF::InputScopePolicy::Secure;
    if (!context)
        return KeyKeyTSF::InputScopePolicy::Normal;
    // A browser may reuse this context. Wait for an explicit new scope before
    // leaving a protected field. Ordinary numeric fields keep their old fallback.
    const auto fallback = context == m_focusedContext && IsSecureInputMode()
        ? KeyKeyTSF::InputScopePolicy::Secure : KeyKeyTSF::InputScopePolicy::Normal;
#if defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
    KEYKEY_SHIFT_DIAGNOSTIC("Scope.Query.Before", g_commitDiagnosticDepth, m_stateGeneration);
    KeyKeyTSF::InputScopeReadDiagnostics diagnostics;
    const KeyKeyTSF::InputScopePolicy policy = KeyKeyTSF::ReadInputScopePolicy(
        context, m_clientId, fallback, &diagnostics);
    if (policy != KeyKeyTSF::InputScopePolicy::Secure) {
        KEYKEY_SHIFT_DIAGNOSTIC("Scope.Query.After", static_cast<int>(policy), diagnostics.readResult);
        KEYKEY_SHIFT_DIAGNOSTIC("Scope.Query.Status", static_cast<int>(diagnostics.stage), diagnostics.readSucceeded);
        KEYKEY_SHIFT_DIAGNOSTIC("Scope.Query.Lock", diagnostics.requestResult, diagnostics.editResult);
        KEYKEY_SHIFT_DIAGNOSTIC("Scope.Query.PropertyValue", diagnostics.propertyResult, diagnostics.valueResult);
        KEYKEY_SHIFT_DIAGNOSTIC("Scope.Query.Selection", diagnostics.selectionResult, diagnostics.selectionFetched);
        KEYKEY_SHIFT_DIAGNOSTIC("Scope.Query.Range", diagnostics.selectionRangePresent, diagnostics.valueType);
    }
#elif defined(KEYKEY_TSF_SCOPE_DIAGNOSTICS)
    KeyKeyTSF::InputScopeReadDiagnostics diagnostics;
    const KeyKeyTSF::InputScopePolicy policy = KeyKeyTSF::ReadInputScopePolicy(
        context, m_clientId, fallback, &diagnostics);
    LogInputScopeDiagnostics(policy, diagnostics);
#else
    const KeyKeyTSF::InputScopePolicy policy = KeyKeyTSF::ReadInputScopePolicy(context, m_clientId,
        fallback);
#endif
    // A menu or language-bar query can be the first successful password read.
    if (policy == KeyKeyTSF::InputScopePolicy::Secure && context == m_focusedContext)
        EnterDirectInputMode(context, policy);
    return policy;
}

#if defined(KEYKEY_TSF_SCOPE_DIAGNOSTICS)
void KeyKeyTextService::LogInputScopeDiagnostics(KeyKeyTSF::InputScopePolicy policy,
    const KeyKeyTSF::InputScopeReadDiagnostics& diagnostics) const
{
    if (IsSecureInputMode() || policy == KeyKeyTSF::InputScopePolicy::Secure)
        return;
    char snapshot[1024] = {};
    if (SUCCEEDED(StringCchPrintfA(snapshot, ARRAYSIZE(snapshot),
        "OpenTPM scope diagnostic v2\r\n"
        "phase=before_policy_transition\r\n"
        "active=%d\r\nsecure_activation=%d\r\npolicy=%d\r\n"
        "stored_policy=%d\r\nchinese_preference=%d\r\nfullwidth_preference=%d\r\n"
        "engine=%d\r\ncin_loaded=%d\r\nhas_revision=%d\r\nrevision_present=%d\r\n"
        "cancellation_pending=%d\r\ncancellation_failed=%d\r\n"
        "stage=%d\r\nproperty_result=0x%08lX\r\nrequest_result=0x%08lX\r\n"
        "edit_result=0x%08lX\r\nread_result=0x%08lX\r\n"
        "read_succeeded=%d\r\nvalue_type=%u\r\n"
        "selection_empty_result=0x%08lX\r\nselection_is_empty=%d\r\n"
        "compartment_manager_result=0x%08lX\r\n"
        "keyboard_disabled_get_result=0x%08lX\r\n"
        "keyboard_disabled_value_result=0x%08lX\r\n"
        "keyboard_disabled_value_type=%u\r\nkeyboard_disabled=%d\r\n"
        "empty_context_get_result=0x%08lX\r\n"
        "empty_context_value_result=0x%08lX\r\n"
        "empty_context_value_type=%u\r\nempty_context=%d\r\n",
        m_isActive != FALSE, m_secureActivation, static_cast<int>(policy),
        static_cast<int>(m_inputScopePolicy), m_chineseMode, m_fullWidthMode,
        static_cast<int>(m_activeEngine), m_cinEngine.IsLoaded(),
        m_hasTableRevision, m_tableRevision.present,
        m_reloadCancellationPending, m_reloadCancellationFailed,
        static_cast<int>(diagnostics.stage),
        static_cast<unsigned long>(diagnostics.propertyResult),
        static_cast<unsigned long>(diagnostics.requestResult),
        static_cast<unsigned long>(diagnostics.editResult),
        static_cast<unsigned long>(diagnostics.readResult),
        diagnostics.readSucceeded, static_cast<unsigned int>(diagnostics.valueType),
        static_cast<unsigned long>(diagnostics.selectionEmptyResult),
        diagnostics.selectionIsEmpty,
        static_cast<unsigned long>(diagnostics.compartmentManagerResult),
        static_cast<unsigned long>(diagnostics.keyboardDisabled.getResult),
        static_cast<unsigned long>(diagnostics.keyboardDisabled.valueResult),
        static_cast<unsigned int>(diagnostics.keyboardDisabled.valueType),
        diagnostics.keyboardDisabled.state,
        static_cast<unsigned long>(diagnostics.emptyContext.getResult),
        static_cast<unsigned long>(diagnostics.emptyContext.valueResult),
        static_cast<unsigned int>(diagnostics.emptyContext.valueType),
        diagnostics.emptyContext.state)))
        WriteScopeDiagnosticSnapshot(snapshot);
}
#endif

bool KeyKeyTextService::IsDirectInputMode() const
{
    return m_secureActivation || m_inputScopePolicy != KeyKeyTSF::InputScopePolicy::Normal;
}

bool KeyKeyTextService::IsSecureInputMode() const
{
    return m_secureActivation || m_inputScopePolicy == KeyKeyTSF::InputScopePolicy::Secure;
}

void KeyKeyTextService::EnterDirectInputMode(ITfContext* context,
    KeyKeyTSF::InputScopePolicy policy)
{
    if (policy != KeyKeyTSF::InputScopePolicy::Secure)
        KEYKEY_SHIFT_DIAGNOSTIC("Mode.Direct", static_cast<int>(policy), static_cast<int>(m_inputScopePolicy));
    if (context != m_focusedContext || policy == KeyKeyTSF::InputScopePolicy::Normal ||
        m_inputScopePolicy == policy)
        return;

    // Secure and numeric-only fields bypass the legacy engine. They do not
    // share a privacy classification: only Secure suppresses diagnostics.
    m_inputScopePolicy = policy;
    ClearEngineState();
    DeactivateActiveEngine();
    m_shiftDownTick = 0;
    m_shiftWasUsed = false;
    if (context && m_composition)
        RequestCompositionCancellation(context);
    if (m_isActive && m_outputStateItem)
        m_outputStateItem->NotifyUpdate(TF_LBI_STATUS | TF_LBI_ICON | TF_LBI_TEXT);
}

bool KeyKeyTextService::ResumeEngineForTextInput()
{
    if (m_secureActivation)
        return false;
    if (IsDirectInputMode()) {
        // A previous direct-input field must not restore stale composition.
        ClearEngineState();
        m_inputScopePolicy = KeyKeyTSF::InputScopePolicy::Normal;
        if (m_isActive && m_outputStateItem)
            m_outputStateItem->NotifyUpdate(TF_LBI_STATUS | TF_LBI_ICON | TF_LBI_TEXT);
    }
    if (!RefreshManagedTable())
        return false;
    return ActivateActiveEngine();
}

bool KeyKeyTextService::RegisterLangBarItems()
{
    if (m_langBarManager)
        return true;

    HRESULT hr = CreateLangBarItemManager(&m_langBarManager);
    if (FAILED(hr))
        return false;

    m_outputStateItem = new (std::nothrow) KeyKeyTSF::LangBarItem(this,
        KeyKeyTSF::LangBarItem::Kind::OutputState);
    if (!m_outputStateItem) {
        UnregisterLangBarItems();
        return false;
    }

    hr = m_langBarManager->AddItem(m_outputStateItem);
    if (FAILED(hr)) {
        UnregisterLangBarItems();
        return false;
    }
    return true;
}

void KeyKeyTextService::UnregisterLangBarItems()
{
    if (m_langBarManager && m_outputStateItem)
        m_langBarManager->RemoveItem(m_outputStateItem);
    if (m_outputStateItem) {
        m_outputStateItem->Release();
        m_outputStateItem = nullptr;
    }
    if (m_langBarManager) {
        m_langBarManager->Release();
        m_langBarManager = nullptr;
    }
}

bool KeyKeyTextService::IsRoutableKey(WPARAM virtualKey) const
{
    if (virtualKey == VK_CAPITAL || virtualKey == VK_LWIN || virtualKey == VK_RWIN)
        return false;

    if (virtualKey == VK_SPACE)
        return true;
    return (virtualKey >= 0x30 && virtualKey <= 0x5A) ||
        (virtualKey >= VK_NUMPAD0 && virtualKey <= VK_DIVIDE) ||
        (virtualKey >= VK_OEM_1 && virtualKey <= VK_OEM_102);
}

bool KeyKeyTextService::ShouldRouteKey(WPARAM virtualKey) const
{
    if (IsDirectInputMode())
        return false;
    if (KeyKeyTSF::IsNativeApplicationKey(virtualKey))
        return false;
    bool simplifiedOutput = false;
    if (TryGetOutputModeShortcut(virtualKey, &simplifiedOutput) ||
        IsFullWidthToggleKey(virtualKey))
        return true;
    if (HasCommandModifier())
        return false;
    if (!m_chineseMode)
        return m_fullWidthMode && IsRoutableKey(virtualKey);
    if (m_activeEngine != ActiveEngine::Cin)
        return false;

    unsigned int keyCode = 0;
    unsigned int modifiers = 0;
    if (!TranslateKey(virtualKey, &keyCode, &modifiers) ||
        (modifiers & (OVKeyMask::Ctrl | OVKeyMask::Alt)))
        return false;
    return m_cinEngine.CanHandleKey(keyCode);
}

bool KeyKeyTextService::TranslateKey(WPARAM virtualKey, unsigned int* keyCode,
    unsigned int* modifiers) const
{
    if (!keyCode || !modifiers)
        return false;
    if (KeyKeyTSF::IsNativeApplicationKey(virtualKey))
        return false;

    BYTE keyboardState[256] = {};
    if (!GetKeyboardState(keyboardState))
        return false;
    if ((keyboardState[VK_CONTROL] & 0x80) && virtualKey == VK_SPACE)
        return false;

    *modifiers = 0;
    if (keyboardState[VK_CONTROL] & 0x80)
        *modifiers |= OVKeyMask::Ctrl;
    if (keyboardState[VK_MENU] & 0x80)
        *modifiers |= OVKeyMask::Alt;
    if (keyboardState[VK_CAPITAL] & 0x01)
        *modifiers |= OVKeyMask::CapsLock;
    if (keyboardState[VK_NUMLOCK] & 0x01)
        *modifiers |= OVKeyMask::NumLock;

    switch (virtualKey) {
    case VK_BACK:
    case VK_RETURN:
    case VK_ESCAPE:
    case VK_SPACE:
        *keyCode = static_cast<unsigned int>(virtualKey);
        return true;
    default:
        break;
    }

    WCHAR translated[4] = {};
    const HKL layout = GetKeyboardLayout(0);
    const UINT scanCode = MapVirtualKeyExW(static_cast<UINT>(virtualKey),
        MAPVK_VK_TO_VSC, layout);
    int count = ToUnicodeEx(static_cast<UINT>(virtualKey), scanCode, keyboardState,
        translated, ARRAYSIZE(translated), 0, layout);
    if (count < 0) {
        ToUnicodeEx(static_cast<UINT>(virtualKey), scanCode, keyboardState,
            translated, ARRAYSIZE(translated), 0, layout);
        count = 0;
    }

    if (count != 1)
        return false;
    *keyCode = static_cast<unsigned int>(translated[0]);
    return true;
}

bool KeyKeyTextService::HasCommandModifier() const
{
    BYTE keyboardState[256] = {};
    if (!GetKeyboardState(keyboardState))
        return false;
    return (keyboardState[VK_CONTROL] & 0x80) ||
        (keyboardState[VK_MENU] & 0x80) ||
        (keyboardState[VK_LWIN] & 0x80) ||
        (keyboardState[VK_RWIN] & 0x80);
}

bool KeyKeyTextService::TryGetOutputModeShortcut(WPARAM virtualKey,
    bool* simplifiedOutput) const
{
    if (!simplifiedOutput ||
        (virtualKey != VK_OEM_4 && virtualKey != VK_OEM_6))
        return false;

    BYTE keyboardState[256] = {};
    if (!GetKeyboardState(keyboardState))
        return false;
    const bool matches = (keyboardState[VK_CONTROL] & 0x80) != 0 &&
        (keyboardState[VK_MENU] & 0x80) != 0 &&
        (keyboardState[VK_SHIFT] & 0x80) != 0 &&
        (keyboardState[VK_LWIN] & 0x80) == 0 &&
        (keyboardState[VK_RWIN] & 0x80) == 0;
    if (matches)
        *simplifiedOutput = virtualKey == VK_OEM_4;
    return matches;
}

bool KeyKeyTextService::IsFullWidthToggleKey(WPARAM virtualKey) const
{
    if (virtualKey != VK_SPACE || !m_shiftDownTick)
        return false;
    BYTE keyboardState[256] = {};
    if (!GetKeyboardState(keyboardState))
        return false;
    return (keyboardState[VK_CONTROL] & 0x80) == 0 &&
        (keyboardState[VK_MENU] & 0x80) == 0 &&
        (keyboardState[VK_LWIN] & 0x80) == 0 &&
        (keyboardState[VK_RWIN] & 0x80) == 0;
}

bool KeyKeyTextService::ToggleFullWidthMode()
{
    if (IsDirectInputMode())
        return false;
    m_fullWidthMode = !m_fullWidthMode;
    if (m_isActive && m_outputStateItem)
        m_outputStateItem->NotifyUpdate(TF_LBI_STATUS | TF_LBI_ICON | TF_LBI_TEXT);
    return true;
}

bool KeyKeyTextService::CommitDirectKey(ITfContext* context, WPARAM virtualKey)
{
    // Numeric and secure controls use the native keyboard path, never our
    // buffered direct-text/fullwidth conversion even if the preference is set.
    if (IsDirectInputMode() || !context || !IsRoutableKey(virtualKey))
        return false;

    BYTE keyboardState[256] = {};
    if (!GetKeyboardState(keyboardState) ||
        (keyboardState[VK_CONTROL] & 0x80) || (keyboardState[VK_MENU] & 0x80) ||
        (keyboardState[VK_LWIN] & 0x80) || (keyboardState[VK_RWIN] & 0x80))
        return false;

    const HKL layout = GetKeyboardLayout(0);
    const UINT scanCode = MapVirtualKeyExW(static_cast<UINT>(virtualKey),
        MAPVK_VK_TO_VSC, layout);
    WCHAR translated[8] = {};
    int count = ToUnicodeEx(static_cast<UINT>(virtualKey), scanCode, keyboardState,
        translated, ARRAYSIZE(translated), 0, layout);
    if (count < 0) {
        ToUnicodeEx(static_cast<UINT>(virtualKey), scanCode, keyboardState,
            translated, ARRAYSIZE(translated), 0, layout);
        count = 0;
    }
    if (count <= 0)
        return false;

    std::wstring text(translated, translated + count);
    if (m_fullWidthMode) {
        for (wchar_t& character : text) {
            if (character == L' ')
                character = L'\x3000';
            else if (character >= L'!' && character <= L'~')
                character = static_cast<wchar_t>(character + 0xfee0);
        }
    }
    KeyKeyTSF::SecureClearEngineState(&m_state);
    m_state.committedText = text;
    bool textAccepted = false;
    const HRESULT result = RequestCompositionUpdate(context, false, &textAccepted);
    return SUCCEEDED(result) || textAccepted;
}

void KeyKeyTextService::CancelCompositionForNativeKey(WPARAM virtualKey)
{
    if (KeyKeyTSF::IsNativeApplicationKey(virtualKey))
        InvalidatePopupPosition();
    if (DiscardErrorRecoveryKey(virtualKey))
        return;
    switch (virtualKey) {
    case VK_SHIFT:
    case VK_LSHIFT:
    case VK_RSHIFT:
    case VK_CONTROL:
    case VK_LCONTROL:
    case VK_RCONTROL:
    case VK_MENU:
    case VK_LMENU:
    case VK_RMENU:
    case VK_LWIN:
    case VK_RWIN:
    case VK_CAPITAL:
        return;
    default:
        break;
    }

    if (!m_chineseMode || m_activeEngine != ActiveEngine::Cin ||
        !m_cinEngine.DeleteCompositionOnError() || ShouldRouteKey(virtualKey) ||
        !m_cinEngine.CancelComposition(&m_state))
        return;

    // The native key is intentionally not eaten. Invalidate outstanding edit
    // sessions before the host receives it, so an old .cin code cannot return.
    ClearEngineState();
    if (m_focusedContext && m_composition)
        RequestCompositionCancellation(m_focusedContext);
}

bool KeyKeyTextService::SetSimplifiedOutput(bool enabled)
{
    m_simplifiedOutput = enabled;
    if (m_isActive && m_outputStateItem)
        m_outputStateItem->NotifyUpdate(TF_LBI_STATUS | TF_LBI_ICON | TF_LBI_TEXT);
    return true;
}

STDMETHODIMP KeyKeyTextService::OnSetFocus(BOOL foreground)
{
    KEYKEY_DIAGNOSTIC_SCOPE("KeyFocus.Enter", "KeyFocus.Leave");
    KEYKEY_SHIFT_DIAGNOSTIC(foreground ? "KeyFocus.Gained" : "KeyFocus.Lost",
        foreground, 0);
    LogFocusSnapshot(foreground ? "KeyFocus.Gained.Snapshot" :
        "KeyFocus.Lost.Snapshot");
    if (foreground) {
        // Losing key focus drops the context binding. Rebind immediately when
        // focus returns so key tracing cannot observe a secure field as normal
        // before a host chooses to send TestKeyDown.
        RefreshFocusedContext();
    }
    else {
        if (m_focusedContext) {
            SetFocusedContext(nullptr);
        }
        else {
            ClearEngineState();
            DeactivateActiveEngine();
            m_shiftDownTick = 0;
            m_shiftWasUsed = false;
            const bool wasDirectInput = IsDirectInputMode();
            m_inputScopePolicy = KeyKeyTSF::InputScopePolicy::Normal;
            if (wasDirectInput && m_isActive && m_outputStateItem) {
                m_outputStateItem->NotifyUpdate(
                    TF_LBI_STATUS | TF_LBI_ICON | TF_LBI_TEXT);
            }
        }
    }
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnKeyTraceDown(WPARAM wParam, LPARAM)
{
    KEYKEY_DIAGNOSTIC_SCOPE("KeyTrace.Down.Enter", "KeyTrace.Down.Leave");
    if (!m_isActive) {
        if (IsShiftKey(wParam))
            KEYKEY_SHIFT_DIAGNOSTIC("KeyTrace.Down.Shift.Inactive", 0, 0);
        return S_OK;
    }

    const KeyKeyTSF::InputScopePolicy inputScopePolicy = GetInputScopePolicy(m_focusedContext);
    if (inputScopePolicy != KeyKeyTSF::InputScopePolicy::Normal) {
        EnterDirectInputMode(m_focusedContext, inputScopePolicy);
        return S_OK;
    }

    // Key trace arrives before TSF decides whether it will call TestKeyDown.
    // Some hosts omit TestKeyDown for Shift, so this is the authoritative
    // source for distinguishing a tap from a Shift chord.
    if (IsShiftKey(wParam)) {
        KEYKEY_SHIFT_DIAGNOSTIC("KeyTrace.Down.Shift.Received", 0, 0);
        if (!m_shiftDownTick) {
            m_shiftDownTick = GetTickCount();
            m_shiftWasUsed = m_errorRecoveryPending;
            KEYKEY_SHIFT_DIAGNOSTIC("KeyTrace.Down.Shift.Recorded", 0, 0);
        }
        else
            KEYKEY_SHIFT_DIAGNOSTIC("KeyTrace.Down.Shift.Repeated", 0, 0);
    }
    else if (m_shiftDownTick) {
        m_shiftWasUsed = true;
        KEYKEY_SHIFT_DIAGNOSTIC("KeyTrace.Down.OtherWhileShift", 0, 0);
    }

    CancelCompositionForNativeKey(wParam);
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnKeyTraceUp(WPARAM wParam, LPARAM)
{
    KEYKEY_DIAGNOSTIC_SCOPE("KeyTrace.Up.Enter", "KeyTrace.Up.Leave");
    const KeyKeyTSF::InputScopePolicy inputScopePolicy = GetInputScopePolicy(m_focusedContext);
    if (m_isActive && inputScopePolicy != KeyKeyTSF::InputScopePolicy::Normal) {
        EnterDirectInputMode(m_focusedContext, inputScopePolicy);
        return S_OK;
    }
    if (wParam == VK_CAPITAL) {
        if (m_isActive && m_outputStateItem)
            m_outputStateItem->NotifyUpdate(TF_LBI_ICON);
        return S_OK;
    }
    if (!IsShiftKey(wParam))
        return S_OK;

    KEYKEY_SHIFT_DIAGNOSTIC("KeyTrace.Up.Shift.Received", 0, 0);
    if (!m_isActive) {
        KEYKEY_SHIFT_DIAGNOSTIC("KeyTrace.Up.Shift.Inactive", 0, 0);
        return S_OK;
    }
    if (!m_shiftDownTick) {
        KEYKEY_SHIFT_DIAGNOSTIC("KeyTrace.Up.Shift.MissingDown", 0, 0);
        return S_OK;
    }

    const DWORD elapsed = GetTickCount() - m_shiftDownTick;
    const bool shouldToggle = !IsDirectInputMode() && !m_errorRecoveryPending && !m_shiftWasUsed &&
        elapsed < kShiftPressTimeoutMilliseconds;
    KEYKEY_SHIFT_DIAGNOSTIC(shouldToggle ? "KeyTrace.Up.Shift.Toggle" :
        "KeyTrace.Up.Shift.NoToggle", elapsed, 0);
    m_shiftDownTick = 0;
    m_shiftWasUsed = false;
    if (shouldToggle) {
        ToggleChineseModeFromLangBar();
        KEYKEY_SHIFT_DIAGNOSTIC("KeyTrace.Up.Shift.Toggled", 0, 0);
    }
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnTestKeyDown(ITfContext* context, WPARAM wParam,
    LPARAM, BOOL* eaten)
{
    KEYKEY_DIAGNOSTIC_SCOPE("TestKey.Down.Enter", "TestKey.Down.Leave");
    if (!eaten)
        return E_INVALIDARG;
    // Secure and numeric-direct controls keep their native direct-input path.
    // The actual key handler performs the same check before it calls the engine.
    if (!m_isActive) {
        if (IsShiftKey(wParam))
            KEYKEY_SHIFT_DIAGNOSTIC("TestKey.Down.Shift.Inactive", 0, 0);
        *eaten = FALSE;
        return S_OK;
    }
    if (context != m_focusedContext) {
        KEYKEY_SHIFT_DIAGNOSTIC("TestKey.ContextMismatch", context != nullptr,
            m_focusedContext != nullptr);
        LogFocusSnapshot("TestKey.ContextMismatch.Snapshot");
    }
    SetFocusedContext(context);
    const KeyKeyTSF::InputScopePolicy inputScopePolicy = GetInputScopePolicy(context);
    if (inputScopePolicy != KeyKeyTSF::InputScopePolicy::Normal) {
        EnterDirectInputMode(context, inputScopePolicy);
        RefreshManagedTable();
        KEYKEY_SHIFT_DIAGNOSTIC(
            inputScopePolicy == KeyKeyTSF::InputScopePolicy::Secure
                ? "TestKey.ContextSecure" : "TestKey.ContextNumericDirect",
            context != nullptr, 0);
        *eaten = FALSE;
        return S_OK;
    }
    if (m_reloadCancellationPending && !HasCommandModifier() && IsRoutableKey(wParam)) {
        m_shiftWasUsed = true;
        *eaten = TRUE;
        return S_OK;
    }
    if (!ResumeEngineForTextInput()) {
        *eaten = FALSE;
        return S_OK;
    }

    if (DiscardErrorRecoveryKey(wParam)) {
        if (m_shiftDownTick) m_shiftWasUsed = true;
        *eaten = TRUE;
        return S_OK;
    }

    // This is a fallback for hosts that do not expose key tracing.
    if (IsShiftKey(wParam)) {
        KEYKEY_SHIFT_DIAGNOSTIC("TestKey.Down.Shift.Received", 0, 0);
        if (!m_shiftDownTick) {
            m_shiftDownTick = GetTickCount();
            m_shiftWasUsed = m_errorRecoveryPending;
            KEYKEY_SHIFT_DIAGNOSTIC("TestKey.Down.Shift.Recorded", 0, 0);
        }
        else
            KEYKEY_SHIFT_DIAGNOSTIC("TestKey.Down.Shift.AlreadyRecorded", 0, 0);
        *eaten = FALSE;
        return S_OK;
    }
    if (m_shiftDownTick)
        m_shiftWasUsed = true;

    if (!ShouldRouteKey(wParam)) {
        CancelCompositionForNativeKey(wParam);
        *eaten = FALSE;
        return S_OK;
    }
    *eaten = TRUE;
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnTestKeyUp(ITfContext* context, WPARAM wParam,
    LPARAM, BOOL* eaten)
{
    KEYKEY_DIAGNOSTIC_SCOPE("TestKey.Up.Enter", "TestKey.Up.Leave");
    if (!eaten)
        return E_INVALIDARG;
    if (!m_isActive) {
        if (IsShiftKey(wParam))
            KEYKEY_SHIFT_DIAGNOSTIC("TestKey.Up.Shift.Inactive", 0, 0);
        *eaten = FALSE;
        return S_OK;
    }
    SetFocusedContext(context);
    const KeyKeyTSF::InputScopePolicy inputScopePolicy = GetInputScopePolicy(context);
    if (inputScopePolicy != KeyKeyTSF::InputScopePolicy::Normal) {
        EnterDirectInputMode(context, inputScopePolicy);
        *eaten = FALSE;
        return S_OK;
    }
    if (DiscardErrorRecoveryKey(wParam)) {
        *eaten = TRUE;
        return S_OK;
    }
    if (!IsShiftKey(wParam)) {
        *eaten = FALSE;
        return S_OK;
    }
    KEYKEY_SHIFT_DIAGNOSTIC("TestKey.Up.Shift.Received", 0, 0);
    if (!m_shiftDownTick) {
        KEYKEY_SHIFT_DIAGNOSTIC("TestKey.Up.Shift.MissingDown", 0, 0);
        *eaten = FALSE;
        return S_OK;
    }

    // Key trace observes every key and does not suppress it. Do not consume
    // Shift key-up when it is available; Word then receives Shift+Tab intact.
    if (m_keyTraceSinkCookie != TF_INVALID_COOKIE) {
        KEYKEY_SHIFT_DIAGNOSTIC("TestKey.Up.Shift.DeferredToTrace", 0, 0);
        *eaten = FALSE;
        return S_OK;
    }

    if (m_shiftWasUsed) {
        KEYKEY_SHIFT_DIAGNOSTIC("TestKey.Up.Shift.UsedInChord", 0, 0);
        m_shiftDownTick = 0;
        m_shiftWasUsed = false;
        *eaten = FALSE;
        return S_OK;
    }

    KEYKEY_SHIFT_DIAGNOSTIC("TestKey.Up.Shift.ReadyForKeyUp", 0, 0);
    *eaten = TRUE;
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnKeyDown(ITfContext* context, WPARAM wParam,
    LPARAM, BOOL* eaten)
{
    KEYKEY_DIAGNOSTIC_SCOPE("Key.Down.Enter", "Key.Down.Leave");
    if (!context || !eaten)
        return E_INVALIDARG;
    *eaten = FALSE;
    if (!m_isActive)
        return S_OK;

    SetFocusedContext(context);
    if (KeyKeyTSF::IsNativeApplicationKey(wParam))
        InvalidatePopupPosition();

    const KeyKeyTSF::InputScopePolicy inputScopePolicy = GetInputScopePolicy(context);
    if (inputScopePolicy != KeyKeyTSF::InputScopePolicy::Normal) {
        EnterDirectInputMode(context, inputScopePolicy);
        RefreshManagedTable();
        return S_OK;
    }
    if (m_reloadCancellationPending && !HasCommandModifier() && IsRoutableKey(wParam)) {
        *eaten = TRUE;
        return S_OK;
    }
    if (!ResumeEngineForTextInput())
        return S_OK;
    if (DiscardErrorRecoveryKey(wParam)) {
        *eaten = TRUE;
        return S_OK;
    }
    bool simplifiedOutput = false;
    if (TryGetOutputModeShortcut(wParam, &simplifiedOutput)) {
        *eaten = SetSimplifiedOutput(simplifiedOutput) ? TRUE : FALSE;
        return S_OK;
    }

    if (IsFullWidthToggleKey(wParam)) {
        m_shiftWasUsed = true;
        *eaten = ToggleFullWidthMode() ? TRUE : FALSE;
        return S_OK;
    }

    if (!ShouldRouteKey(wParam))
        return S_OK;

    if (!m_chineseMode) {
        if (m_fullWidthMode)
            *eaten = CommitDirectKey(context, wParam) ? TRUE : FALSE;
        return S_OK;
    }

    unsigned int keyCode = 0;
    unsigned int modifiers = 0;
    if (!TranslateKey(wParam, &keyCode, &modifiers))
        return S_OK;
    std::wstring previousComposition = m_state.compositionText;
    const bool hadCandidate = m_state.candidateVisible;
    KeyKeyTSF::ScopedSecureWipe wipe(previousComposition.empty() ? nullptr : previousComposition.data(),
        previousComposition.size() * sizeof(wchar_t));
    if (!HandleActiveEngineKey(keyCode, modifiers, &m_state))
        return S_OK;
    if (hadCandidate && m_state.candidateVisible)
        m_candidateWindow.LockPosition();
    if (!m_state.compositionError || m_state.compositionText != previousComposition) {
        CancelErrorRecovery();
        m_errorRecoveryAttempted = false;
    }

    KEYKEY_SHIFT_DIAGNOSTIC("Engine.KeyHandled", !m_state.committedText.empty(),
        m_state.candidateVisible);
    bool textAccepted = false;
    const HRESULT result = RequestCompositionUpdate(context, false, &textAccepted);
    *eaten = SUCCEEDED(result) || textAccepted ? TRUE : FALSE;
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnKeyUp(ITfContext* context, WPARAM wParam,
    LPARAM, BOOL* eaten)
{
    KEYKEY_DIAGNOSTIC_SCOPE("Key.Up.Enter", "Key.Up.Leave");
    if (!context || !eaten)
        return E_INVALIDARG;
    *eaten = FALSE;
    if (!m_isActive)
        return S_OK;

    SetFocusedContext(context);
    const KeyKeyTSF::InputScopePolicy inputScopePolicy = GetInputScopePolicy(context);
    if (inputScopePolicy != KeyKeyTSF::InputScopePolicy::Normal) {
        EnterDirectInputMode(context, inputScopePolicy);
        return S_OK;
    }
    if (DiscardErrorRecoveryKey(wParam)) {
        *eaten = TRUE;
        return S_OK;
    }
    if (!IsShiftKey(wParam) || !m_shiftDownTick ||
        m_keyTraceSinkCookie != TF_INVALID_COOKIE) {
        if (IsShiftKey(wParam))
            KEYKEY_SHIFT_DIAGNOSTIC("Key.Up.Shift.Bypassed", 0, 0);
        return S_OK;
    }

    KEYKEY_SHIFT_DIAGNOSTIC("Key.Up.Shift.Received", 0, 0);
    if (!ResumeEngineForTextInput())
        return S_OK;

    const DWORD elapsed = GetTickCount() - m_shiftDownTick;
    const bool shouldToggle = !m_errorRecoveryPending && !m_shiftWasUsed &&
        elapsed < kShiftPressTimeoutMilliseconds;
    KEYKEY_SHIFT_DIAGNOSTIC(shouldToggle ? "Key.Up.Shift.Toggle" :
        "Key.Up.Shift.NoToggle", elapsed, 0);
    m_shiftDownTick = 0;
    m_shiftWasUsed = false;
    if (!shouldToggle)
        return S_OK;
    ToggleChineseModeFromLangBar();
    *eaten = TRUE;
    KEYKEY_SHIFT_DIAGNOSTIC("Key.Up.Shift.Toggled", 0, 0);
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnPreservedKey(ITfContext* context, REFGUID guid,
    BOOL* eaten)
{
    if (!eaten)
        return E_INVALIDARG;
    *eaten = FALSE;
    if (!m_isActive)
        return S_OK;
    SetFocusedContext(context);
    const KeyKeyTSF::InputScopePolicy inputScopePolicy = GetInputScopePolicy(context);
    if (inputScopePolicy != KeyKeyTSF::InputScopePolicy::Normal) {
        EnterDirectInputMode(context, inputScopePolicy);
        return S_OK;
    }
    if (IsEqualGUID(guid, kKeyKeySimplifiedOutput))
        *eaten = SetSimplifiedOutput(true) ? TRUE : FALSE;
    else if (IsEqualGUID(guid, kKeyKeyTraditionalOutput))
        *eaten = SetSimplifiedOutput(false) ? TRUE : FALSE;
    return S_OK;
}

HRESULT KeyKeyTextService::RequestCompositionUpdate(ITfContext* context, bool asynchronous,
    bool* textAccepted)
{
    if (textAccepted)
        *textAccepted = false;
    if (!m_isActive || !context || context != m_focusedContext)
        return TF_E_DISCONNECTED;

    EditSession* session = new (std::nothrow) EditSession(this, context,
        m_stateGeneration, m_state);
    if (!session)
        return E_OUTOFMEMORY;

    HRESULT editResult = E_FAIL;
    HRESULT requestResult = context->RequestEditSession(m_clientId, session,
        (asynchronous ? TF_ES_ASYNC : TF_ES_SYNC) | TF_ES_READWRITE, &editResult);
    KEYKEY_SHIFT_DIAGNOSTIC("EditSession.RequestSync", requestResult, editResult);
    // RequestEditSession reports a synchronous lock refusal through
    // phrSession (editResult), while the method itself returns S_OK. Word uses
    // this documented path, so inspect both HRESULTs before falling back.
    if (!asynchronous && !session->Executed() &&
        (editResult == TF_E_SYNCHRONOUS || editResult == TF_E_LOCKED ||
        requestResult == TF_E_SYNCHRONOUS || requestResult == TF_E_LOCKED)) {
        editResult = E_FAIL;
        requestResult = context->RequestEditSession(m_clientId, session,
            TF_ES_ASYNC | TF_ES_READWRITE, &editResult);
        KEYKEY_SHIFT_DIAGNOSTIC("EditSession.RequestAsync", requestResult, editResult);
    }
    if (textAccepted)
        *textAccepted = session->TextAccepted();
    session->Release();
    const HRESULT result = FAILED(requestResult) ? requestResult
        : requestResult == TF_S_ASYNC ? requestResult : editResult;
    KEYKEY_SHIFT_DIAGNOSTIC("EditSession.RequestResult", requestResult, result);
    return result;
}

HRESULT KeyKeyTextService::RequestCompositionCancellation(ITfContext* context, bool forTableReload)
{
    if (!m_composition)
        return S_OK;
    if (!context)
        return E_INVALIDARG;

    CompositionCancellationEditSession* session =
        new (std::nothrow) CompositionCancellationEditSession(context, m_composition,
            forTableReload ? this : nullptr, m_reloadCancellationGeneration + 1);
    if (!session) {
        if (forTableReload)
            m_reloadCancellationFailed = true;
        if (context != m_focusedContext) {
            m_composition->Release();
            m_composition = nullptr;
        }
        return E_OUTOFMEMORY;
    }

#if defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
    session->AllowDiagnostic(!IsSecureInputMode());
#endif
    if (forTableReload) {
        ++m_reloadCancellationGeneration;
        m_reloadCancellationPending = true;
        m_reloadCancellationFailed = false;
    }

    // The cancellation session now owns a separate reference. Detach the old
    // composition before RequestEditSession because it may execute synchronously.
    ITfComposition* composition = m_composition;
    m_composition = nullptr;

    HRESULT editResult = E_FAIL;
    HRESULT requestResult = context->RequestEditSession(m_clientId, session,
        TF_ES_SYNC | TF_ES_READWRITE, &editResult);
    KEYKEY_SHIFT_DIAGNOSTIC("CancelSession.RequestSync", requestResult, editResult);
    if (editResult == TF_E_SYNCHRONOUS || editResult == TF_E_LOCKED ||
        requestResult == TF_E_SYNCHRONOUS || requestResult == TF_E_LOCKED) {
        editResult = E_FAIL;
        requestResult = context->RequestEditSession(m_clientId, session,
            TF_ES_ASYNC | TF_ES_READWRITE, &editResult);
        KEYKEY_SHIFT_DIAGNOSTIC("CancelSession.RequestAsync", requestResult, editResult);
    }
    const HRESULT result = FAILED(requestResult) ? requestResult
        : requestResult == TF_S_ASYNC ? requestResult : editResult;
    if (FAILED(result) && !m_composition && context == m_focusedContext) {
        // Preserve ownership on a rejected request so cancellation can be retried.
        m_composition = composition;
        composition = nullptr;
    }
    if (composition)
        composition->Release();
    session->Release();
    KEYKEY_SHIFT_DIAGNOSTIC("CancelSession.RequestResult", requestResult, result);
    return result;
}

void KeyKeyTextService::OnReloadCancellationFinished(ITfContext* context,
    ITfComposition* composition, unsigned int generation, HRESULT result)
{
    if (generation != m_reloadCancellationGeneration || context != m_focusedContext)
        return;
    m_reloadCancellationPending = false;
    m_reloadCancellationFailed = FAILED(result);
    if (FAILED(result) && m_isActive && context == m_focusedContext && !m_composition) {
        composition->AddRef();
        m_composition = composition;
    }
    if (FAILED(result) || !m_isActive || IsSecureInputMode()) {
        m_inputSwitchResult = FAILED(result) ? result : S_FALSE;
        m_preparedInputEngine.reset();
    }
    else
        CompleteInputMethodSwitch();
}

HRESULT KeyKeyTextService::FinishPreviousCommit(TfEditCookie editCookie, ITfContext* context)
{
    m_pendingCommitEnds.erase(std::remove_if(m_pendingCommitEnds.begin(), m_pendingCommitEnds.end(),
        [](const auto& entry) { return entry->Composition() == nullptr; }), m_pendingCommitEnds.end());
    // A synchronous write can overtake a previously queued asynchronous end.
    for (const auto& entry : m_pendingCommitEnds) {
        if (entry->Context() == context) {
            auto previous = entry;
            return previous->DoEditSession(editCookie);
        }
    }
    return S_OK;
}

HRESULT KeyKeyTextService::QueueCommitEnd(TfEditCookie editCookie, ITfContext* context,
    ITfComposition* composition)
{
    auto session = Microsoft::WRL::Make<DeferredCommitEnd>(context, composition);
    if (!session) return composition->EndComposition(editCookie);
    try {
        m_pendingCommitEnds.push_back(session);
    } catch (const std::bad_alloc&) {
        return composition->EndComposition(editCookie);
    }

    HRESULT editResult = E_FAIL;
    const HRESULT request = context->RequestEditSession(m_clientId, session.Get(),
        TF_ES_READWRITE | TF_ES_ASYNC, &editResult);
    KEYKEY_SHIFT_DIAGNOSTIC("Commit.EndSession.Request", request, editResult);
    if (SUCCEEDED(request) && (request == TF_S_ASYNC || SUCCEEDED(editResult))) return S_OK;
    if (session->Attempted()) return FAILED(request) ? request : editResult;
    // The request was refused. The original write cookie is still valid.
    return session->DoEditSession(editCookie);
}

HRESULT KeyKeyTextService::CommitText(TfEditCookie editCookie, ITfContext* context,
    const wchar_t* text, bool* textAccepted, bool candidateCommitted)
{
    if (textAccepted)
        *textAccepted = false;
    if (!text || !*text)
        return S_OK;

    if (!m_pendingCommitEnds.empty()) {
        const HRESULT result = FinishPreviousCommit(editCookie, context);
        if (FAILED(result)) return result;
    }
    KEYKEY_SHIFT_DIAGNOSTIC("Commit.Requested", 1, m_composition != nullptr);
    const LONG length = static_cast<LONG>(wcslen(text));
    if (m_composition) {
        ITfRange* range = nullptr;
        HRESULT hr = m_composition->GetRange(&range);
        if (SUCCEEDED(hr)) {
            KEYKEY_SHIFT_DIAGNOSTIC("Text.Set.Owned.Before", length, m_stateGeneration);
            hr = range->SetText(editCookie, 0, text, length);
            KEYKEY_SHIFT_DIAGNOSTIC("Text.Set.Owned.After", hr, length);
            if (SUCCEEDED(hr)) {
                if (textAccepted)
                    *textAccepted = true;
                hr = SetCompositionCursor(editCookie, context, range);
            }
            range->Release();
        }
        const HRESULT result = SUCCEEDED(hr) ? EndComposition(editCookie) : hr;
        KEYKEY_SHIFT_DIAGNOSTIC("Commit.CompositionResult", result, 0);
        return result;
    }

    ITfInsertAtSelection* insertAtSelection = nullptr;
    HRESULT hr = context->QueryInterface(IID_ITfInsertAtSelection,
        reinterpret_cast<void**>(&insertAtSelection));
    KEYKEY_SHIFT_DIAGNOSTIC("Commit.InsertInterface", hr,
        insertAtSelection != nullptr);
    if (FAILED(hr))
        return hr;

    ITfContextComposition* contextComposition = nullptr;
    hr = context->QueryInterface(IID_ITfContextComposition,
        reinterpret_cast<void**>(&contextComposition));
    if (FAILED(hr)) {
        insertAtSelection->Release();
        return hr;
    }
    ITfRange* range = nullptr;
    hr = insertAtSelection->InsertTextAtSelection(editCookie,
        TF_IAS_QUERYONLY, nullptr, 0, &range);
    insertAtSelection->Release();
    if (FAILED(hr) || !range) {
        if (range)
            range->Release();
        contextComposition->Release();
        return FAILED(hr) ? hr : E_FAIL;
    }

    // Confirmed text has its own short composition. Do not attach it to
    // m_composition, whose cancellation path deletes unconfirmed text.
    ITfComposition* composition = nullptr;
    KEYKEY_SHIFT_DIAGNOSTIC("Composition.Start.Before", m_stateGeneration, 0);
    hr = contextComposition->StartComposition(editCookie, range, this, &composition);
    KEYKEY_SHIFT_DIAGNOSTIC("Composition.Start.After", hr, composition != nullptr);
    contextComposition->Release();
    range->Release();
    if (FAILED(hr) || !composition) {
        if (composition)
            composition->Release();
        return FAILED(hr) ? hr : E_FAIL;
    }

    range = nullptr;
    hr = composition->GetRange(&range);
    if (SUCCEEDED(hr) && range) {
        KEYKEY_SHIFT_DIAGNOSTIC("Text.Set.Local.Before", length, m_stateGeneration);
        hr = range->SetText(editCookie, 0, text, length);
        KEYKEY_SHIFT_DIAGNOSTIC("Text.Set.Local.After", hr, length);
        KEYKEY_SHIFT_DIAGNOSTIC("Commit.InsertResult", hr, 1);
        if (SUCCEEDED(hr)) {
            if (textAccepted)
                *textAccepted = true;
            hr = SetCompositionCursor(editCookie, context, range);
            KEYKEY_SHIFT_DIAGNOSTIC("Commit.CursorResult", hr, 0);
        }
    }
    else if (SUCCEEDED(hr))
        hr = E_FAIL;
    if (range)
        range->Release();
    HRESULT endResult;
    if (SUCCEEDED(hr) && candidateCommitted && m_deferFirefoxCandidateEnd) {
        endResult = QueueCommitEnd(editCookie, context, composition);
    } else {
        KEYKEY_SHIFT_DIAGNOSTIC("Composition.End.Local.Before", m_stateGeneration, 0);
        endResult = composition->EndComposition(editCookie);
        KEYKEY_SHIFT_DIAGNOSTIC("Composition.End.Local.After", endResult, m_stateGeneration);
    }
    composition->Release();
    KEYKEY_SHIFT_DIAGNOSTIC("Commit.CompositionResult", endResult, 0);
    return FAILED(hr) ? hr : endResult;
}

HRESULT KeyKeyTextService::SetCompositionCursor(TfEditCookie editCookie,
    ITfContext* context, ITfRange* compositionRange)
{
    ITfRange* cursorRange = nullptr;
    HRESULT hr = compositionRange->Clone(&cursorRange);
    if (FAILED(hr))
        return hr;

    hr = cursorRange->Collapse(editCookie, TF_ANCHOR_END);
    if (SUCCEEDED(hr)) {
        TF_SELECTION selection = {};
        selection.range = cursorRange;
        selection.style.ase = TF_AE_END;
        selection.style.fInterimChar = FALSE;
        KEYKEY_SHIFT_DIAGNOSTIC("Selection.Set.Before", m_stateGeneration, 0);
        hr = context->SetSelection(editCookie, 1, &selection);
        KEYKEY_SHIFT_DIAGNOSTIC("Selection.Set.After", hr, m_stateGeneration);
    }
    cursorRange->Release();
    return hr;
}

HRESULT KeyKeyTextService::EndComposition(TfEditCookie editCookie)
{
    if (!m_composition)
        return S_OK;

    ITfComposition* composition = m_composition;
    m_composition = nullptr;
    KEYKEY_SHIFT_DIAGNOSTIC("Composition.End.Owned.Before", m_stateGeneration, 0);
    const HRESULT hr = composition->EndComposition(editCookie);
    KEYKEY_SHIFT_DIAGNOSTIC("Composition.End.Owned.After", hr, m_stateGeneration);
    composition->Release();
    return hr;
}

HRESULT KeyKeyTextService::ApplyEngineState(TfEditCookie editCookie, ITfContext* context,
    const KeyKeyTSF::EngineState& state, unsigned int stateGeneration, bool* textAccepted)
{
    KEYKEY_DIAGNOSTIC_SCOPE("Apply.Enter", "Apply.Leave");
    if (textAccepted)
        *textAccepted = false;
    if (!m_isActive || stateGeneration != m_stateGeneration ||
        context != m_focusedContext) {
        KEYKEY_SHIFT_DIAGNOSTIC("EditSession.StaleState", stateGeneration,
            m_stateGeneration);
        return S_OK;
    }

    // A queued write cannot end secure mode or submit text from an earlier field.
    KeyKeyTSF::InputScopePolicy policy = IsSecureInputMode()
        ? KeyKeyTSF::InputScopePolicy::Secure : KeyKeyTSF::InputScopePolicy::Normal;
    if (policy != KeyKeyTSF::InputScopePolicy::Secure) {
#if defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
        KEYKEY_SHIFT_DIAGNOSTIC("Scope.Apply.Before", g_commitDiagnosticDepth, m_stateGeneration);
        KeyKeyTSF::InputScopeReadDiagnostics diagnostics;
        const HRESULT scopeReadResult = KeyKeyTSF::ReadInputScopePolicyInEditSession(
            context, editCookie, &policy, &diagnostics);
        if (policy != KeyKeyTSF::InputScopePolicy::Secure) {
            KEYKEY_SHIFT_DIAGNOSTIC("Scope.Apply.After", static_cast<int>(policy), scopeReadResult);
            KEYKEY_SHIFT_DIAGNOSTIC("Scope.Apply.Status", static_cast<int>(diagnostics.stage), diagnostics.readSucceeded);
            KEYKEY_SHIFT_DIAGNOSTIC("Scope.Apply.PropertyValue", diagnostics.propertyResult, diagnostics.valueResult);
            KEYKEY_SHIFT_DIAGNOSTIC("Scope.Apply.Selection", diagnostics.selectionResult, diagnostics.selectionFetched);
            KEYKEY_SHIFT_DIAGNOSTIC("Scope.Apply.Range", diagnostics.selectionRangePresent, diagnostics.valueType);
        }
#else
        KeyKeyTSF::ReadInputScopePolicyInEditSession(context, editCookie, &policy);
#endif
    }
    if (policy != KeyKeyTSF::InputScopePolicy::Normal) {
        EnterDirectInputMode(context, policy);
        return S_OK;
    }
    if (!RefreshManagedTable() || stateGeneration != m_stateGeneration)
        return S_OK;

    // The .cin candidate remains Traditional for recognition. Conversion is
    // applied only at the document commit boundary.
    const std::wstring committedText = m_activeEngine == ActiveEngine::Cin &&
        m_simplifiedOutput
        ? KeyKeyTSF::TraditionalToSimplified(state.committedText)
        : state.committedText;
    KEYKEY_SHIFT_DIAGNOSTIC("EditSession.CommitState", !committedText.empty(),
        state.candidateVisible);
    HRESULT hr = CommitText(editCookie, context, committedText.c_str(), textAccepted, state.candidateCommitted);
    if (FAILED(hr))
        return hr;

    if (!committedText.empty() && context == m_focusedContext && stateGeneration == m_stateGeneration) {
        if (state.candidateCommitted && m_nativePopup != NativePopup::None)
            SetNativePopup(NativePopup::None, true);
        else
            ClearPopupAnchor();
    }

    // Table radicals stay in the hint window until a candidate is confirmed.
    // Keep the document selection unchanged while the user enters a code.
    // Late UI snapshots must not resurrect a recovered red code. Keep already
    // accepted document commits independent of this presentation-only check.
    if (m_activeEngine == ActiveEngine::Cin &&
        (state.compositionText != m_state.compositionText ||
            state.compositionError != m_state.compositionError ||
            state.candidateVisible != m_state.candidateVisible))
        return hr;
    if (SUCCEEDED(hr)) {
        if (state.candidateVisible)
            m_compositionHintWindow.Hide();
        UpdateCandidateWindow(editCookie, context, state);
        UpdateCompositionHint(editCookie, context, state);
    }
    return hr;
}

void KeyKeyTextService::UpdateCompositionHint(TfEditCookie editCookie, ITfContext* context,
    const KeyKeyTSF::EngineState& state)
{
    if (!state.compositionError) {
        CancelErrorRecovery();
        m_errorRecoveryAttempted = false;
    }
    if (m_isUiLessMode || state.compositionText.empty() || state.candidateVisible) {
        if (!state.candidateVisible)
            SetNativePopup(NativePopup::None);
        CancelErrorRecovery();
        m_compositionHintWindow.Hide();
        return;
    }

    SetNativePopup(NativePopup::Hint);
    KeyKeyTSF::PopupAnchor anchor;
    const bool positioned = ResolvePopupAnchor(editCookie, context, &anchor) &&
        m_compositionHintWindow.Update(state.compositionText, anchor.caret, nullptr,
            state.compositionError, anchor.owner, anchor.Dock());
    if (positioned) {
        BeginErrorRecovery();
    }
    else {
        CancelErrorRecovery();
        m_compositionHintWindow.Hide();
    }
    TrackPopupLocation(positioned, anchor);
}

void KeyKeyTextService::UpdateCandidateWindow(TfEditCookie editCookie, ITfContext* context,
    const KeyKeyTSF::EngineState& state)
{
    if (!state.candidateVisible) {
        EndCandidateUiElement();
        m_candidateWindow.Hide();
        return;
    }

    // UI-less hosts such as Store render candidates themselves. Their TSF
    // contract does not require a popup anchor, so publish the candidate list
    // before asking the context for GetTextExt.
    bool showNativeWindow = true;
    if (m_candidateListUiElement && m_uiElementManager) {
        ITfDocumentMgr* documentManager = nullptr;
        context->GetDocumentMgr(&documentManager);
        m_candidateListUiElement->Update(state, documentManager);
        if (documentManager)
            documentManager->Release();

        if (m_candidateUiElementId == TF_INVALID_UIELEMENTID) {
            BOOL show = TRUE;
            DWORD elementId = TF_INVALID_UIELEMENTID;
            const HRESULT uiElementHr = m_uiElementManager->BeginUIElement(
                static_cast<ITfUIElement*>(m_candidateListUiElement), &show, &elementId);
            if (SUCCEEDED(uiElementHr) && elementId != TF_INVALID_UIELEMENTID) {
                m_candidateUiElementId = elementId;
                m_candidateListUiElement->SetShown(show != FALSE);
            }
            else {
                KEYKEY_SHIFT_DIAGNOSTIC("Candidate.UiElementBeginFailed", uiElementHr, 0);
                m_candidateListUiElement->SetShown(true);
            }
        }

        BOOL shown = TRUE;
        if (FAILED(m_candidateListUiElement->IsShown(&shown)))
            shown = TRUE;
        showNativeWindow = shown != FALSE;

        if (!showNativeWindow && m_candidateUiElementId != TF_INVALID_UIELEMENTID) {
            [[maybe_unused]] const HRESULT updateHr = m_uiElementManager->UpdateUIElement(m_candidateUiElementId);
            KEYKEY_SHIFT_DIAGNOSTIC("Candidate.UiElementUpdated", updateHr,
                showNativeWindow);
        }
    }

    if (!showNativeWindow) {
        SetNativePopup(NativePopup::None);
        m_candidateWindow.Hide();
        return;
    }

    SetNativePopup(NativePopup::Candidate);
    KeyKeyTSF::PopupAnchor anchor;
    const bool positioned = ResolvePopupAnchor(editCookie, context, &anchor) &&
        m_candidateWindow.Update(state, anchor.caret, anchor.owner, anchor.Dock(), anchor.Document());
    if (!positioned)
        m_candidateWindow.Hide();
    TrackPopupLocation(positioned, anchor);
}

void KeyKeyTextService::EndCandidateUiElement()
{
    if (m_nativePopup == NativePopup::Candidate)
        SetNativePopup(NativePopup::None);
    if (m_candidateUiElementId != TF_INVALID_UIELEMENTID && m_uiElementManager)
        m_uiElementManager->EndUIElement(m_candidateUiElementId);
    m_candidateUiElementId = TF_INVALID_UIELEMENTID;
    if (m_candidateListUiElement)
        m_candidateListUiElement->Clear();
}

void CALLBACK KeyKeyTextService::CandidateSelectionHandler(void* context,
    size_t candidateIndex)
{
    KeyKeyTextService* service = static_cast<KeyKeyTextService*>(context);
    if (service)
        service->OnCandidateSelected(candidateIndex);
}

void CALLBACK KeyKeyTextService::CandidateAbortHandler(void* context)
{
    KeyKeyTextService* service = static_cast<KeyKeyTextService*>(context);
    if (service)
        service->OnCandidateUiAborted();
}

void CALLBACK KeyKeyTextService::CandidateVisibilityHandler(void* context, bool shown)
{
    KeyKeyTextService* service = static_cast<KeyKeyTextService*>(context);
    if (service)
        service->OnCandidateUiVisibilityChanged(shown);
}

void KeyKeyTextService::OnCandidateSelected(size_t candidateIndex)
{
    if (!m_isActive || IsDirectInputMode() || !m_focusedContext)
        return;
    const KeyKeyTSF::InputScopePolicy inputScopePolicy =
        GetInputScopePolicy(m_focusedContext);
    if (inputScopePolicy != KeyKeyTSF::InputScopePolicy::Normal) {
        EnterDirectInputMode(m_focusedContext, inputScopePolicy);
        return;
    }
    if (!RefreshManagedTable())
        return;

    unsigned int keyCode = 0;
    if (!CandidateKeyCodeAt(m_state.candidateKeys, candidateIndex, &keyCode) ||
        !HandleActiveEngineKey(keyCode, 0, &m_state)) {
        return;
    }
    KEYKEY_SHIFT_DIAGNOSTIC("Candidate.MouseHandled", !m_state.committedText.empty(),
        m_state.candidateVisible);
    RequestCompositionUpdate(m_focusedContext);
}

void KeyKeyTextService::OnCandidateUiAborted()
{
    if (!m_isActive || IsDirectInputMode() || !m_focusedContext)
        return;
    const KeyKeyTSF::InputScopePolicy inputScopePolicy =
        GetInputScopePolicy(m_focusedContext);
    if (inputScopePolicy != KeyKeyTSF::InputScopePolicy::Normal) {
        EnterDirectInputMode(m_focusedContext, inputScopePolicy);
        return;
    }

    if (HandleActiveEngineKey(VK_ESCAPE, 0, &m_state))
        RequestCompositionUpdate(m_focusedContext);
}

void KeyKeyTextService::OnCandidateUiVisibilityChanged(bool shown)
{
    if (!shown) {
        SetNativePopup(NativePopup::None);
        m_candidateWindow.Hide();
        m_compositionHintWindow.Hide();
    }
}

void KeyKeyTextService::SetNativePopup(NativePopup popup, bool afterCommit)
{
    if (popup == m_nativePopup)
        return;
    m_nativePopup = popup;
    // The old edit session cannot reposition the new window. The same
    // composition still owns the original clock and remaining attempts.
    m_pendingLayout = nullptr;
    if (popup != NativePopup::None)
        return;
    if (afterCommit && m_popupLocation.state == PopupLocationState::Reliable && !m_popupInvalidated)
        m_popupAnchor.ForgetInsertion();
    else
        ClearPopupAnchor();
    m_popupLocation = {};
    m_popupRetryStart = 0;
    m_popupRechecks = 0;
    CancelPopupRecheck();
}

bool KeyKeyTextService::IsCurrentPopup(ITfContext* context) const
{
    if (!m_isActive || !context || context != m_focusedContext ||
        IsDirectInputMode() || !m_chineseMode || m_nativePopup == NativePopup::None)
        return false;
    if (m_nativePopup == NativePopup::Candidate ? !m_state.candidateVisible :
        (m_isUiLessMode || m_state.candidateVisible || m_state.compositionText.empty()))
        return false;
    if (m_threadManager) {
        BOOL focused = TRUE;
        if (SUCCEEDED(m_threadManager->IsThreadFocus(&focused)) && !focused)
            return false;
        Microsoft::WRL::ComPtr<ITfDocumentMgr> document;
        if (SUCCEEDED(m_threadManager->GetFocus(&document))) {
            if (!document)
                return false;
            Microsoft::WRL::ComPtr<ITfContext> top;
            if (SUCCEEDED(document->GetTop(&top)) && top.Get() != context)
                return false;
        }
    }
    return context == m_focusedContext;
}

void KeyKeyTextService::DismissNativePopup()
{
    EndCandidateUiElement();
    SetNativePopup(NativePopup::None);
    m_candidateWindow.Hide();
    m_compositionHintWindow.Hide();
    CancelErrorRecovery();
}

void KeyKeyTextService::ClearPopupAnchor()
{
    if (m_popupMouseHook) {
        g_popupMouseTarget = nullptr;
        UnhookWindowsHookEx(m_popupMouseHook);
        m_popupMouseHook = nullptr;
    }
    m_popupInvalidated = false;
    m_popupAnchor.Clear();
}

void KeyKeyTextService::InvalidatePopupPosition()
{
    if (m_popupInvalidated || !m_popupAnchor.HasPosition())
        return;
    // Do not enter TSF, reposition a click target or release COM objects in a mouse callback.
    m_popupInvalidated = true;
    if (m_popupRecheckWindow && m_nativePopup != NativePopup::None)
        PostMessageW(m_popupRecheckWindow, kPopupPositionInvalidated, 0, 0);
}

LRESULT CALLBACK KeyKeyTextService::PopupMouseProc(int code, WPARAM message, LPARAM data)
{
    if (code == HC_ACTION && g_popupMouseTarget) {
        switch (message) {
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN:
        case WM_LBUTTONDBLCLK: case WM_RBUTTONDBLCLK: case WM_MBUTTONDBLCLK: case WM_XBUTTONDBLCLK:
        case WM_NCLBUTTONDOWN: case WM_NCRBUTTONDOWN: case WM_NCMBUTTONDOWN: case WM_NCXBUTTONDOWN:
        case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
            g_popupMouseTarget->InvalidatePopupPosition();
            break;
        }
    }
    return CallNextHookEx(nullptr, code, message, data);
}

bool KeyKeyTextService::ResolvePopupAnchor(TfEditCookie cookie, ITfContext* context,
    KeyKeyTSF::PopupAnchor* anchor)
{
    if (m_popupInvalidated)
        ClearPopupAnchor();
    // The deadlines limit automatic reads. Resolve still validates the saved
    // position against current view geometry after the last read.
    const bool canCompensate = m_popupMouseHook != nullptr;
    const bool found = m_popupAnchor.Resolve(cookie, context, m_composition, anchor, canCompensate);
    if (anchor->state != PopupLocationState::Reliable && !m_popupRetryStart)
        m_popupRetryStart = GetTickCount64();
    return found;
}

void KeyKeyTextService::TrackPopupLocation(bool positioned, const KeyKeyTSF::PopupAnchor& anchor)
{
    m_popupLocation = positioned ? anchor : KeyKeyTSF::PopupAnchor{};
    if (m_popupLocation.state == PopupLocationState::Reliable) {
        CancelPopupRecheck();
        // Observe only the editor's own UI thread while it has a reusable anchor.
        // Hosts that disallow this keep strict placement and the document fallback.
        if (m_popupAnchor.HasPosition() && !g_popupMouseTarget) {
            m_popupMouseHook = SetWindowsHookExW(WH_MOUSE, PopupMouseProc, nullptr, GetCurrentThreadId());
            if (m_popupMouseHook)
                g_popupMouseTarget = this;
        }
        return;
    }
    if (m_popupLocation.state == PopupLocationState::Fallback)
        ClearPopupAnchor();
    if (!m_popupRetryStart)
        m_popupRetryStart = GetTickCount64();
    SchedulePopupRecheck();
}

void KeyKeyTextService::DockInvalidatedPopup()
{
    if (m_popupLocation.state != PopupLocationState::Compensating ||
        !IsCurrentPopup(m_focusedContext))
        return;
    // An input action invalidated this provisional position.
    m_popupLocation.state = PopupLocationState::Fallback;
    auto& anchor = m_popupLocation;
    if (m_nativePopup == NativePopup::Candidate)
        m_candidateWindow.Reposition(anchor.caret, anchor.owner, anchor.Dock(), anchor.Document());
    else if (m_nativePopup == NativePopup::Hint)
        m_compositionHintWindow.Reposition(anchor.caret, anchor.owner, anchor.Dock());
}

void KeyKeyTextService::SchedulePopupRecheck()
{
    if (m_popupLocation.state == PopupLocationState::Reliable || m_popupRechecks >= kPopupRecheckCount ||
        m_popupRecheckDeadline || !m_popupRetryStart ||
        !m_isActive || !m_focusedContext || m_nativePopup == NativePopup::None)
        return;
    if (!m_popupRecheckWindow) {
        WNDCLASSW windowClass = {};
        windowClass.hInstance = g_moduleInstance;
        windowClass.lpfnWndProc = PopupRecheckWindowProc;
        windowClass.lpszClassName = L"KeyKeyTSFPopupRecheck";
        if (!RegisterClassW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return;
        m_popupRecheckWindow = CreateWindowExW(0, windowClass.lpszClassName, L"", 0,
            0, 0, 0, 0, HWND_MESSAGE, nullptr, g_moduleInstance, this);
    }
    const ULONGLONG deadline = m_popupRetryStart + kPopupRecheckOffsetsMs[m_popupRechecks];
    const ULONGLONG now = GetTickCount64();
    const UINT delay = deadline > now ? static_cast<UINT>(deadline - now) : 1;
    if (m_popupRecheckWindow && SetTimer(m_popupRecheckWindow, 1, delay, nullptr))
        m_popupRecheckDeadline = deadline;
}

void KeyKeyTextService::CancelPopupRecheck()
{
    if (m_popupRecheckDeadline && m_popupRecheckWindow)
        KillTimer(m_popupRecheckWindow, 1);
    m_popupRecheckDeadline = 0;
}

LRESULT CALLBACK KeyKeyTextService::PopupRecheckWindowProc(HWND window, UINT message,
    WPARAM wParam, LPARAM lParam)
{
    auto service = reinterpret_cast<KeyKeyTextService*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        return TRUE;
    }
    if (message == WM_NCDESTROY && service) {
        service->m_popupRecheckWindow = nullptr;
        service->m_popupRecheckDeadline = 0;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    }
    if (message == kPopupPositionInvalidated && service && service->m_popupInvalidated) {
        service->AddRef();
        service->ClearPopupAnchor();
        service->DockInvalidatedPopup();
        service->RequestPopupLayout();
        service->Release();
        return 0;
    }
    if (message == WM_TIMER && wParam == 1 && service) {
        service->AddRef();
        service->OnPopupRecheck();
        service->Release();
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void KeyKeyTextService::OnPopupRecheck()
{
    // Ignore WM_TIMER messages left in the queue by an earlier round.
    if (!m_popupRecheckDeadline || GetTickCount64() < m_popupRecheckDeadline)
        return;
    CancelPopupRecheck();
    if (m_popupLocation.state == PopupLocationState::Reliable || m_popupRechecks >= kPopupRecheckCount)
        return;
    ++m_popupRechecks;
    // If the host processed both deadlines late, issue just one fresh read.
    if (GetTickCount64() >= m_popupRetryStart + kPopupLastRecheckMs)
        m_popupRechecks = kPopupRecheckCount;
    RequestPopupLayout();
    SchedulePopupRecheck();
}

void CALLBACK KeyKeyTextService::PopupDisplayChangedHandler(void* context)
{
    auto service = static_cast<KeyKeyTextService*>(context);
    service->AddRef();
    service->ClearPopupAnchor();
    service->RequestPopupLayout();
    service->Release();
}

STDMETHODIMP KeyKeyTextService::OnLayoutChange(ITfContext* context, TfLayoutCode code,
    ITfContextView*)
{
    if (!context || context != m_focusedContext)
        return S_OK;
    // A relayout can make the old rectangle provisional, even for the same
    // insertion. Resolve still checks view, viewport, focus, monitor and DPI.
    if (code == TF_LC_CHANGE)
        m_popupAnchor.ForgetInsertion();
    else
        ClearPopupAnchor();
    return RequestPopupLayout();
}

HRESULT KeyKeyTextService::RequestPopupLayout()
{
    if (m_pendingLayout || m_nativePopup == NativePopup::None)
        return S_OK;
    Microsoft::WRL::ComPtr<ITfContext> context(m_focusedContext);
    const auto popup = m_nativePopup;
    const unsigned int generation = m_stateGeneration;
    const bool current = IsCurrentPopup(context.Get());
    if (m_pendingLayout || context.Get() != m_focusedContext || popup != m_nativePopup ||
        generation != m_stateGeneration)
        return S_OK;
    if (!current) {
        DismissNativePopup();
        return S_OK;
    }
    auto session = Microsoft::WRL::Make<PopupLayoutSession>(this, context.Get());
    if (!session) {
        SchedulePopupRecheck();
        return E_OUTOFMEMORY;
    }
    m_pendingLayout = session.Get();
    HRESULT result = E_FAIL;
    const HRESULT request = context->RequestEditSession(m_clientId, session.Get(),
        TF_ES_ASYNC | TF_ES_READ, &result);
    if ((FAILED(request) || FAILED(result)) && m_pendingLayout == session.Get()) {
        m_pendingLayout = nullptr;
        SchedulePopupRecheck();
    }
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnInitDocumentMgr([[maybe_unused]] ITfDocumentMgr* documentManager)
{
    KEYKEY_SHIFT_DIAGNOSTIC("Focus.Document.Initialized", documentManager != nullptr,
        m_focusedContext != nullptr);
    LogFocusSnapshot("Focus.Document.Initialized.Snapshot");
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnUninitDocumentMgr([[maybe_unused]] ITfDocumentMgr* documentManager)
{
    KEYKEY_SHIFT_DIAGNOSTIC("Focus.Document.Uninitialized", documentManager != nullptr,
        m_focusedContext != nullptr);
    LogFocusSnapshot("Focus.Document.Uninitialized.Snapshot");
    return S_OK;
}
STDMETHODIMP KeyKeyTextService::OnSetFocus(ITfDocumentMgr* focusDocumentManager,
    ITfDocumentMgr* previousFocusDocumentManager)
{
    KEYKEY_DIAGNOSTIC_SCOPE("ThreadFocus.Callback.Enter", "ThreadFocus.Callback.Leave");
    KEYKEY_SHIFT_DIAGNOSTIC("ThreadFocus.Enter", focusDocumentManager != nullptr,
        previousFocusDocumentManager != nullptr);
    if (previousFocusDocumentManager && previousFocusDocumentManager != focusDocumentManager) {
        KEYKEY_SHIFT_DIAGNOSTIC("ThreadFocus.BeforeShiftReset", 1, 0);
        // Drop the old binding before observing the next document. This both
        // invalidates queued edit sessions and cancels unconfirmed text in a
        // write edit session without committing it.
        SetFocusedContext(nullptr);
        m_shiftDownTick = 0;
        m_shiftWasUsed = false;
        const bool wasDirectInput = IsDirectInputMode();
        m_inputScopePolicy = KeyKeyTSF::InputScopePolicy::Normal;
        if (wasDirectInput && m_isActive && m_outputStateItem)
            m_outputStateItem->NotifyUpdate(TF_LBI_STATUS | TF_LBI_ICON | TF_LBI_TEXT);
        KEYKEY_SHIFT_DIAGNOSTIC("ThreadFocus.AfterShiftReset", 1, 0);
    }

    if (!focusDocumentManager) {
        SetFocusedContext(nullptr);
        KEYKEY_SHIFT_DIAGNOSTIC("ThreadFocus.NoDocument", 0, 0);
        return S_OK;
    }

    ITfContext* context = nullptr;
    if (SUCCEEDED(focusDocumentManager->GetTop(&context)) && context) {
        SetFocusedContext(context);
        const KeyKeyTSF::InputScopePolicy inputScopePolicy =
            GetInputScopePolicy(context);
        if (inputScopePolicy == KeyKeyTSF::InputScopePolicy::Normal) {
            KEYKEY_SHIFT_DIAGNOSTIC("ThreadFocus.ContextBound", 1, 0);
            ResumeEngineForTextInput();
        }
        else
            EnterDirectInputMode(context, inputScopePolicy);
        RefreshManagedTable();
        context->Release();
    }
    else {
        SetFocusedContext(nullptr);
    }
    LogFocusSnapshot("ThreadFocus.Exit.Snapshot");
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnChange(REFGUID compartment)
{
    KEYKEY_DIAGNOSTIC_SCOPE("Compartment.Enter", "Compartment.Leave");
    bool chineseMode = false;
    LONG conversionMode = 0;
    if (IsEqualGUID(compartment, GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION)) {
        if (!ReadChineseModeFromCompartment(m_inputModeCompartment,
            &chineseMode, &conversionMode)) {
            return S_OK;
        }
        const bool changed = m_chineseMode != chineseMode;
        SetChineseMode(chineseMode);
        if (changed)
            WriteChineseModeToCompartment(m_globalModeCompartment, &conversionMode);
        KEYKEY_SHIFT_DIAGNOSTIC("InputMode.Change.Thread", conversionMode, changed);
        return S_OK;
    }

    if (IsEqualGUID(compartment, kKeyKeyGlobalChineseMode)) {
        if (!ReadChineseModeFromCompartment(m_globalModeCompartment,
            &chineseMode, &conversionMode)) {
            return S_OK;
        }
        const bool changed = m_chineseMode != chineseMode;
        SetChineseMode(chineseMode);
        if (changed)
            WriteChineseModeToCompartment(m_inputModeCompartment, &conversionMode);
        KEYKEY_SHIFT_DIAGNOSTIC("InputMode.Change.Global", conversionMode, changed);
    }
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnPushContext([[maybe_unused]] ITfContext* context)
{
    KEYKEY_SHIFT_DIAGNOSTIC("Focus.Context.Pushed", context != nullptr,
        context == m_focusedContext);
    LogFocusSnapshot("Focus.Context.Pushed.Snapshot");
    RefreshFocusedContext();
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnPopContext(ITfContext* context)
{
    for (auto it = m_pendingCommitEnds.begin(); it != m_pendingCommitEnds.end(); ++it) {
        if ((*it)->Context() == context) {
            auto detached = *it;
            m_pendingCommitEnds.erase(it);
            break;
        }
    }
    KEYKEY_SHIFT_DIAGNOSTIC("Focus.Context.Popped", context != nullptr,
        context == m_focusedContext);
    LogFocusSnapshot("Focus.Context.Popped.Snapshot");
    RefreshFocusedContext();
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnCompositionTerminated(TfEditCookie,
    ITfComposition* composition)
{
    KEYKEY_DIAGNOSTIC_SCOPE("Composition.Terminated.Enter", "Composition.Terminated.Leave");
    KEYKEY_SHIFT_DIAGNOSTIC("Composition.Terminated.Identity", composition != nullptr, composition == m_composition);
    if (composition) {
        for (const auto& entry : m_pendingCommitEnds) {
            if (entry->Composition() == composition) {
                auto terminated = entry;
                terminated->MarkEnded();
                return S_OK;
            }
        }
    }
    // A cancellation for an old context can finish after a new composition
    // starts. Never release or hide the new context's state in that case.
    if (composition && composition == m_composition) {
        ITfComposition* terminatedComposition = m_composition;
        m_composition = nullptr;
        ClearEngineState();
        DeactivateActiveEngine();
        terminatedComposition->Release();
        if (m_isActive && m_focusedContext && !IsDirectInputMode())
            ActivateActiveEngine();
    }
    return S_OK;
}
