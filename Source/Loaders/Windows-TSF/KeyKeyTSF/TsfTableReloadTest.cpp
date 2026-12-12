#include <filesystem>
#include <iostream>
#include <string>

#include "CinTableStorage.h"
#include "TsfTextService.h"

#if !defined(KEYKEY_TSF_RELOAD_TEST) || !defined(KEYKEY_TSF_STORAGE_TEST)
#error This test requires isolated TSF and storage test hooks.
#endif

HINSTANCE g_moduleInstance = nullptr;
volatile LONG g_moduleReferenceCount = 0;

struct KeyKeyTextServiceTestAccess
{
    static KeyKeyTextService* Create()
    {
        KeyKeyTextService* service = new KeyKeyTextService();
        service->m_isActive = TRUE;
        return service;
    }

    static void Destroy(KeyKeyTextService* service)
    {
        service->m_isActive = FALSE;
        service->Release();
    }

    static bool Refresh(KeyKeyTextService* service)
    {
        return service->RefreshManagedTable();
    }

    static bool Ready(const KeyKeyTextService* service)
    {
        return service->m_activeEngine == KeyKeyTextService::ActiveEngine::Cin &&
            service->m_cinEngine.IsLoaded() && service->m_cinEngine.CanHandleKey('m');
    }

    static bool Loaded(const KeyKeyTextService* service)
    {
        return service->m_cinEngine.IsLoaded();
    }

    static bool TypeAndOpenCandidates(KeyKeyTextService* service)
    {
        return service->HandleActiveEngineKey('m', 0, &service->m_state) &&
            service->HandleActiveEngineKey(VK_SPACE, 0, &service->m_state) &&
            service->m_state.candidateVisible;
    }

    static bool Select(KeyKeyTextService* service, unsigned int key)
    {
        return service->HandleActiveEngineKey(key, 0, &service->m_state);
    }

    static const KeyKeyTSF::EngineState& State(const KeyKeyTextService* service)
    {
        return service->m_state;
    }

    static unsigned int Generation(const KeyKeyTextService* service)
    {
        return service->m_stateGeneration;
    }

    static HRESULT ApplyStaleState(KeyKeyTextService* service,
        const KeyKeyTSF::EngineState& state, unsigned int generation)
    {
        return service->ApplyEngineState(0, nullptr, state, generation);
    }

    static bool IsChinese(const KeyKeyTextService* service)
    {
        return service->IsChineseMode();
    }

    static bool DirectModeBypassesWidthConversion(KeyKeyTextService* service)
    {
        if (service->IsChineseMode() || service->IsFullWidthMode() ||
            service->ToggleFullWidthMode())
            return false;
        for (WPARAM key : { WPARAM('A'), WPARAM('0'), WPARAM(VK_NUMPAD0),
                WPARAM(VK_SPACE), WPARAM(VK_OEM_PERIOD) }) {
            if (service->ShouldRouteKey(key) ||
                service->CommitDirectKey(nullptr, key) ||
                !service->m_state.committedText.empty())
                return false;
        }
        return !service->m_state.candidateVisible;
    }

    static void SetFullWidthEnglishPreference(KeyKeyTextService* service)
    {
        service->m_chineseMode = false;
        service->m_fullWidthMode = true;
    }

    static bool FullWidthEnglishPreferenceRestored(const KeyKeyTextService* service)
    {
        return !service->m_chineseMode && service->m_fullWidthMode &&
            service->IsFullWidthMode() && service->ShouldRouteKey('A');
    }

    static void SetChinesePreference(KeyKeyTextService* service)
    {
        service->m_chineseMode = true;
        service->m_fullWidthMode = false;
    }

    static void EnterSecureActivation(KeyKeyTextService* service)
    {
        service->m_secureActivation = true;
        service->EnterDirectInputMode(nullptr, KeyKeyTSF::InputScopePolicy::Secure);
    }

    static void LeaveSecureActivation(KeyKeyTextService* service)
    {
        service->m_secureActivation = false;
    }

    static void EnterDirect(KeyKeyTextService* service,
        KeyKeyTSF::InputScopePolicy policy)
    {
        service->EnterDirectInputMode(nullptr, policy);
    }

    static bool Resume(KeyKeyTextService* service)
    {
        return service->ResumeEngineForTextInput();
    }

    static void BeginPendingCancellation(KeyKeyTextService* service)
    {
        ++service->m_reloadCancellationGeneration;
        service->m_reloadCancellationPending = true;
        service->m_reloadCancellationFailed = false;
    }

    static bool CancellationPending(const KeyKeyTextService* service)
    {
        return service->m_reloadCancellationPending;
    }

    static void FinishFailedCancellation(KeyKeyTextService* service,
        ITfComposition* composition)
    {
        service->OnReloadCancellationFinished(nullptr, composition,
            service->m_reloadCancellationGeneration, E_FAIL);
    }

    static bool CancellationFailed(const KeyKeyTextService* service)
    {
        return service->m_reloadCancellationFailed &&
            service->m_composition != nullptr;
    }

    static void DiscardMockComposition(KeyKeyTextService* service)
    {
        if (service->m_composition) {
            service->m_composition->Release();
            service->m_composition = nullptr;
        }
    }
};

namespace
{
    class MockComposition final : public ITfComposition
    {
    public:
        MockComposition() : m_references(1) {}

        STDMETHODIMP QueryInterface(REFIID iid, void** result) override
        {
            if (!result)
                return E_POINTER;
            *result = nullptr;
            if (iid == IID_IUnknown || iid == IID_ITfComposition) {
                *result = static_cast<ITfComposition*>(this);
                AddRef();
                return S_OK;
            }
            return E_NOINTERFACE;
        }

        STDMETHODIMP_(ULONG) AddRef() override { return ++m_references; }
        STDMETHODIMP_(ULONG) Release() override { return --m_references; }
        STDMETHODIMP GetRange(ITfRange**) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftStart(TfEditCookie, ITfRange*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftEnd(TfEditCookie, ITfRange*) override { return E_NOTIMPL; }
        STDMETHODIMP EndComposition(TfEditCookie) override { return E_NOTIMPL; }

    private:
        ULONG m_references;
    };

    struct TestDirectory
    {
        std::filesystem::path root;
        std::filesystem::path tables;

        TestDirectory()
        {
            wchar_t temporary[MAX_PATH] = {};
            const DWORD length = GetTempPathW(MAX_PATH, temporary);
            if (!length || length >= MAX_PATH)
                return;
            for (unsigned int attempt = 0; attempt != 100; ++attempt) {
                const std::wstring name = L"OpenTPM-TsfTableReloadTest-" +
                    std::to_wstring(GetCurrentProcessId()) + L"-" +
                    std::to_wstring(GetTickCount64()) + L"-" +
                    std::to_wstring(attempt);
                const auto candidate = std::filesystem::path(temporary) / name;
                if (CreateDirectoryW(candidate.c_str(), nullptr)) {
                    root = candidate;
                    tables = root / L"Tables";
                    if (!CreateDirectoryW(tables.c_str(), nullptr)) {
                        std::error_code ignored;
                        std::filesystem::remove_all(root, ignored);
                        root.clear();
                    }
                    return;
                }
                if (GetLastError() != ERROR_ALREADY_EXISTS)
                    return;
            }
        }

        ~TestDirectory()
        {
            KeyKeyTSF::CinTableStorage::SetTestManagedDirectory(L"");
            if (!root.empty()) {
                std::error_code ignored;
                std::filesystem::remove_all(root, ignored);
            }
        }

        bool Ready() const
        {
            if (root.empty() || tables.empty())
                return false;
            KeyKeyTSF::CinTableStorage::SetTestManagedDirectory(tables.wstring());
            KeyKeyTSF::CinTableRevision revision;
            return KeyKeyTSF::CinTableStorage::GetManagedTableRevision(&revision) &&
                !revision.present;
        }

        bool Write(const wchar_t* name, const std::string& bytes) const
        {
            const auto path = root / name;
            HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE)
                return false;
            DWORD written = 0;
            const BOOL okay = WriteFile(file, bytes.data(),
                static_cast<DWORD>(bytes.size()), &written, nullptr);
            CloseHandle(file);
            return okay && written == bytes.size();
        }

        std::wstring Path(const wchar_t* name) const
        {
            return (root / name).wstring();
        }
    };

    std::string MakeTable(const char* keys, const char* prefix)
    {
        std::string table = "%ename Test\n%selkey ";
        table += keys;
        table += "\n%keyname begin\nm M\n%keyname end\n%chardef begin\n";
        for (int index = 1; index <= 10; ++index)
            table += "m " + std::string(prefix) + std::to_string(index) + "\n";
        table += "%chardef end\n";
        return table;
    }

    bool Run()
    {
        TestDirectory directory;
        if (!directory.Ready() ||
            !directory.Write(L"A.cin", MakeTable("asdfghjkl;", "A")) ||
            !directory.Write(L"B.cin", MakeTable("1234567890", "B")) ||
            !directory.Write(L"Bad.cin",
                "%selkey asdfghjkl;\n%chardef begin\nbroken\n"))
            return false;

        KeyKeyTextService* service = KeyKeyTextServiceTestAccess::Create();
        const auto finish = [&]() { KeyKeyTextServiceTestAccess::Destroy(service); };
#define CHECK(condition) do { if (!(condition)) { \
    std::cerr << "TSF table reload assertion failed at line " << __LINE__ \
        << ": " << #condition << "\n"; finish(); return false; } } while (0)

        // A service created before import becomes ready without reactivation.
        CHECK(!KeyKeyTextServiceTestAccess::Refresh(service));
        CHECK(!KeyKeyTextServiceTestAccess::Loaded(service));
        CHECK(KeyKeyTSF::CinTableStorage::ImportTable(directory.Path(L"A.cin").c_str()));
        CHECK(KeyKeyTextServiceTestAccess::Refresh(service));
        CHECK(KeyKeyTextServiceTestAccess::Ready(service));
        CHECK(KeyKeyTextServiceTestAccess::TypeAndOpenCandidates(service));
        CHECK(KeyKeyTextServiceTestAccess::State(service).candidateKeys == L"asdfghjkl;");
        const unsigned int oldGeneration = KeyKeyTextServiceTestAccess::Generation(service);
        KeyKeyTSF::EngineState queued = KeyKeyTextServiceTestAccess::State(service);
        queued.committedText = L"A1";

        CHECK(KeyKeyTSF::CinTableStorage::ImportTable(directory.Path(L"B.cin").c_str()));
        CHECK(KeyKeyTextServiceTestAccess::Refresh(service));
        CHECK(KeyKeyTextServiceTestAccess::Ready(service));
        CHECK(!KeyKeyTextServiceTestAccess::State(service).candidateVisible);
        CHECK(KeyKeyTextServiceTestAccess::State(service).compositionText.empty());
        CHECK(KeyKeyTextServiceTestAccess::Generation(service) > oldGeneration);
        CHECK(KeyKeyTextServiceTestAccess::ApplyStaleState(service, queued,
            oldGeneration) == S_OK);
        CHECK(KeyKeyTextServiceTestAccess::State(service).committedText.empty());
        CHECK(KeyKeyTextServiceTestAccess::TypeAndOpenCandidates(service));
        CHECK(KeyKeyTextServiceTestAccess::State(service).candidateKeys == L"1234567890");
        CHECK(KeyKeyTextServiceTestAccess::State(service).candidatePage.find(L"B1") !=
            std::wstring::npos);
        CHECK(KeyKeyTextServiceTestAccess::Select(service, 'a'));
        CHECK(KeyKeyTextServiceTestAccess::State(service).committedText == L"B1");
        CHECK(KeyKeyTextServiceTestAccess::TypeAndOpenCandidates(service));

        // An unchanged revision and rejected import must not erase composition.
        const unsigned int currentGeneration = KeyKeyTextServiceTestAccess::Generation(service);
        CHECK(KeyKeyTextServiceTestAccess::Refresh(service));
        CHECK(KeyKeyTextServiceTestAccess::Generation(service) == currentGeneration);
        CHECK(KeyKeyTextServiceTestAccess::State(service).candidateVisible);
        CHECK(!KeyKeyTSF::CinTableStorage::ImportTable(directory.Path(L"Bad.cin").c_str()));
        CHECK(KeyKeyTextServiceTestAccess::Refresh(service));
        CHECK(KeyKeyTextServiceTestAccess::Generation(service) == currentGeneration);
        CHECK(KeyKeyTextServiceTestAccess::State(service).candidateKeys == L"1234567890");

        CHECK(KeyKeyTSF::CinTableStorage::RemoveManagedTable());
        CHECK(!KeyKeyTextServiceTestAccess::Refresh(service));
        CHECK(!KeyKeyTextServiceTestAccess::Loaded(service));
        CHECK(!KeyKeyTextServiceTestAccess::State(service).candidateVisible);
        CHECK(KeyKeyTSF::CinTableStorage::ImportTable(directory.Path(L"A.cin").c_str()));
        CHECK(KeyKeyTextServiceTestAccess::Refresh(service));
        CHECK(KeyKeyTextServiceTestAccess::Ready(service));

        // Secure activation and secure input scope discard changed tables.
        CHECK(KeyKeyTextServiceTestAccess::TypeAndOpenCandidates(service));
        KeyKeyTextServiceTestAccess::EnterSecureActivation(service);
        CHECK(!KeyKeyTextServiceTestAccess::IsChinese(service));
        CHECK(!KeyKeyTextServiceTestAccess::State(service).candidateVisible);
        CHECK(KeyKeyTSF::CinTableStorage::ImportTable(directory.Path(L"B.cin").c_str()));
        CHECK(!KeyKeyTextServiceTestAccess::Refresh(service));
        CHECK(!KeyKeyTextServiceTestAccess::Loaded(service));
        KeyKeyTextServiceTestAccess::LeaveSecureActivation(service);
        CHECK(KeyKeyTextServiceTestAccess::Resume(service));
        CHECK(KeyKeyTextServiceTestAccess::Ready(service));

        KeyKeyTextServiceTestAccess::EnterDirect(service,
            KeyKeyTSF::InputScopePolicy::Secure);
        CHECK(!KeyKeyTextServiceTestAccess::IsChinese(service));
        CHECK(KeyKeyTSF::CinTableStorage::ImportTable(directory.Path(L"A.cin").c_str()));
        CHECK(!KeyKeyTextServiceTestAccess::Refresh(service));
        CHECK(!KeyKeyTextServiceTestAccess::Loaded(service));
        CHECK(KeyKeyTextServiceTestAccess::Resume(service));
        CHECK(KeyKeyTextServiceTestAccess::Ready(service));

        // Numeric fields retain the table but never activate Chinese candidates.
        KeyKeyTextServiceTestAccess::EnterDirect(service,
            KeyKeyTSF::InputScopePolicy::NumericDirect);
        CHECK(!KeyKeyTextServiceTestAccess::IsChinese(service));
        CHECK(KeyKeyTSF::CinTableStorage::ImportTable(directory.Path(L"B.cin").c_str()));
        CHECK(KeyKeyTextServiceTestAccess::Refresh(service));
        CHECK(KeyKeyTextServiceTestAccess::Loaded(service));
        CHECK(!KeyKeyTextServiceTestAccess::Ready(service));
        CHECK(!KeyKeyTextServiceTestAccess::State(service).candidateVisible);
        CHECK(KeyKeyTextServiceTestAccess::Resume(service));
        CHECK(KeyKeyTextServiceTestAccess::Ready(service));

        // A prior fullwidth preference must never reach protected/native keys.
        // Leaving the field restores the preference without changing global modes.
        KeyKeyTextServiceTestAccess::SetFullWidthEnglishPreference(service);
        CHECK(KeyKeyTextServiceTestAccess::FullWidthEnglishPreferenceRestored(service));
        for (auto policy : { KeyKeyTSF::InputScopePolicy::NumericDirect,
                KeyKeyTSF::InputScopePolicy::Secure }) {
            KeyKeyTextServiceTestAccess::EnterDirect(service, policy);
            CHECK(KeyKeyTextServiceTestAccess::DirectModeBypassesWidthConversion(service));
            CHECK(KeyKeyTextServiceTestAccess::Resume(service));
            CHECK(KeyKeyTextServiceTestAccess::FullWidthEnglishPreferenceRestored(service));
        }
        KeyKeyTextServiceTestAccess::SetChinesePreference(service);

        // A pending or failed cancellation never replaces the old engine.
        MockComposition composition;
        KeyKeyTextServiceTestAccess::BeginPendingCancellation(service);
        CHECK(KeyKeyTSF::CinTableStorage::ImportTable(directory.Path(L"A.cin").c_str()));
        CHECK(!KeyKeyTextServiceTestAccess::Refresh(service));
        CHECK(KeyKeyTextServiceTestAccess::CancellationPending(service));
        CHECK(KeyKeyTextServiceTestAccess::Ready(service));
        KeyKeyTextServiceTestAccess::FinishFailedCancellation(service, &composition);
        CHECK(KeyKeyTextServiceTestAccess::CancellationFailed(service));
        CHECK(!KeyKeyTextServiceTestAccess::Refresh(service));
        CHECK(KeyKeyTextServiceTestAccess::Loaded(service));
        KeyKeyTextServiceTestAccess::DiscardMockComposition(service);
        CHECK(KeyKeyTextServiceTestAccess::Refresh(service));
        CHECK(KeyKeyTextServiceTestAccess::Ready(service));

        finish();
#undef CHECK
        return true;
    }
}

int main()
{
    if (!Run()) {
        std::cerr << "TSF table reload failed\n";
        return 1;
    }
    std::cout << "TSF table reload passed\n";
    return 0;
}
