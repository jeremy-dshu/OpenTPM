// Synthetic TSF contexts and uniquely owned encrypted stores only; no real UAC/TIP.
#define wmain ResolverContractTests
#include "TsfInputScopeResolverTest.cpp"
#undef wmain
#include "TsfTextService.h"
#include "TsfFunctionMenu.h"
#include "KeyKeyTSFResources.h"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <cstdio>

HINSTANCE g_moduleInstance = nullptr;
volatile LONG g_moduleReferenceCount = 0;
HINSTANCE WINAPI OpenTPMTestShellExecuteW(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT)
{ return reinterpret_cast<HINSTANCE>(33); }

namespace
{
    using namespace KeyKeyTSF;
    unsigned cases = 0, failures = 0, pickerCalls = 0, versionNumber = 0;
    HRESULT pickerResult = S_OK;
    bool omitImportedPair = false;
    std::filesystem::path pickerSource;
    void Check(bool passed, const char* name)
    {
        ++cases;
        if (!passed) ++failures;
        std::printf("case=%s passed=%d\n", name, passed);
    }
    HRESULT Pick(InputMethod method, std::wstring* version)
    {
        ++pickerCalls;
        if (pickerResult != S_OK) return pickerResult;
        wchar_t identifier[33];
        swprintf_s(identifier, L"%032X", ++versionNumber);
        *version = identifier;
        return omitImportedPair || CinTableStorage::ImportTable(method, *version,
            pickerSource.c_str()) ? S_OK : E_FAIL;
    }
    void WriteTable(const std::filesystem::path& path, const char* label, bool numbers = false)
    {
        std::ofstream output(path, std::ios::binary);
        output << "%ename Test\n%selkey " << (numbers ? "1234567890" : "asdfghjkl;")
            << "\n%keyname begin\nm M\nx X\n%keyname end\n%chardef begin\nm "
            << label << "1\nm " << label << "2\nmx " << label << "3\n%chardef end\n";
    }
    bool MenuHasNoMethodSelector()
    {
        for (auto language : { FunctionMenu::Language::TraditionalChinese, FunctionMenu::Language::English }) {
            HMENU root = FunctionMenu::Load(language);
            if (!root) return false;
            bool matches = true;
            // Retired selector/replacement command IDs must be absent at every level.
            for (UINT id = 401; id <= 410; ++id) {
                MENUITEMINFOW item = { sizeof(item) };
                item.fMask = MIIM_ID;
                matches &= !GetMenuItemInfoW(GetSubMenu(root, 0), id, FALSE, &item);
            }
            DestroyMenu(root);
            if (!matches) return false;
        }
        return true;
    }

    class CompositionRange final : public ITfRange
    {
    public:
        ULONG references = 1;
        std::wstring roots = L"Uncommitted roots";
        HRESULT writeResult = S_OK;
        STDMETHODIMP QueryInterface(REFIID, void** output) override { *output = nullptr; return E_NOINTERFACE; }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override { return --references; }
        STDMETHODIMP GetText(TfEditCookie, DWORD, WCHAR*, ULONG, ULONG*) override { return E_NOTIMPL; }
        STDMETHODIMP SetText(TfEditCookie, DWORD, const WCHAR* text, LONG length) override
        { if (FAILED(writeResult)) return writeResult; roots.assign(text, length); return S_OK; }
        STDMETHODIMP GetFormattedText(TfEditCookie, IDataObject**) override { return E_NOTIMPL; }
        STDMETHODIMP GetEmbedded(TfEditCookie, REFGUID, REFIID, IUnknown**) override { return E_NOTIMPL; }
        STDMETHODIMP InsertEmbedded(TfEditCookie, DWORD, IDataObject*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftStart(TfEditCookie, LONG, LONG*, const TF_HALTCOND*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftEnd(TfEditCookie, LONG, LONG*, const TF_HALTCOND*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftStartToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftEndToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftStartRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftEndRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP IsEmpty(TfEditCookie, BOOL* output) override { *output = roots.empty(); return S_OK; }
        STDMETHODIMP Collapse(TfEditCookie, TfAnchor) override { return E_NOTIMPL; }
        STDMETHODIMP IsEqualStart(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP IsEqualEnd(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP CompareStart(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
        STDMETHODIMP CompareEnd(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
        STDMETHODIMP AdjustForInsert(TfEditCookie, ULONG, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP GetGravity(TfGravity*, TfGravity*) override { return E_NOTIMPL; }
        STDMETHODIMP SetGravity(TfEditCookie, TfGravity, TfGravity) override { return E_NOTIMPL; }
        STDMETHODIMP Clone(ITfRange**) override { return E_NOTIMPL; }
        STDMETHODIMP GetContext(ITfContext**) override { return E_NOTIMPL; }
    };
    class TestComposition final : public ITfComposition
    {
    public:
        ULONG references = 1;
        CompositionRange range;
        unsigned ends = 0;
        STDMETHODIMP QueryInterface(REFIID, void** output) override { *output = nullptr; return E_NOINTERFACE; }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override { return --references; }
        STDMETHODIMP GetRange(ITfRange** output) override { *output = &range; range.AddRef(); return S_OK; }
        STDMETHODIMP ShiftStart(TfEditCookie, ITfRange*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftEnd(TfEditCookie, ITfRange*) override { return E_NOTIMPL; }
        STDMETHODIMP EndComposition(TfEditCookie) override { ++ends; return S_OK; }
    };
    class SwitchingContext final : public FakeContext
    {
    public:
        SwitchingContext() { property.inputScope.count = 1; }
        bool queue = false;
        ITfEditSession* pending = nullptr;
        unsigned unexpectedDocumentWrites = 0;
        STDMETHODIMP QueryInterface(REFIID iid, void** output) override
        {
            if (iid == IID_ITfInsertAtSelection) ++unexpectedDocumentWrites;
            return FakeContext::QueryInterface(iid, output);
        }
        STDMETHODIMP RequestEditSession(TfClientId id, ITfEditSession* session, DWORD flags,
            HRESULT* output) override
        {
            if (!queue || (flags & TF_ES_READWRITE) != TF_ES_READWRITE)
                return FakeContext::RequestEditSession(id, session, flags, output);
            if (flags & TF_ES_SYNC) { *output = TF_E_SYNCHRONOUS; return S_OK; }
            if (pending) return E_UNEXPECTED;
            pending = session;
            session->AddRef();
            *output = TF_S_ASYNC;
            return S_OK;
        }
        HRESULT Complete()
        {
            ITfEditSession* session = pending;
            pending = nullptr;
            if (!session) return E_UNEXPECTED;
            const HRESULT result = session->DoEditSession(kReadCookie);
            session->Release();
            return result;
        }
    };
}

struct KeyKeyTextServiceTestAccess
{
    static KeyKeyTextService* Create()
    { auto service = new KeyKeyTextService(); service->m_isActive = TRUE; return service; }
    static void Destroy(KeyKeyTextService* service)
    {
        if (service->m_composition) { service->m_composition->Release(); service->m_composition = nullptr; }
        service->SetFocusedContext(nullptr);
        service->m_isActive = FALSE;
        service->Release();
    }
    static void Focus(KeyKeyTextService* service, ITfContext* context) { service->SetFocusedContext(context); }
    static bool Start(KeyKeyTextService* service) { return service->StartActiveEngine(); }
    static bool OpenCandidates(KeyKeyTextService* service)
    { return service->HandleActiveEngineKey('m', 0, &service->m_state) &&
        service->HandleActiveEngineKey(VK_SPACE, 0, &service->m_state) && service->m_state.candidateVisible; }
    static std::wstring Candidates(KeyKeyTextService* service) { return service->m_state.candidatePage; }
    static bool Empty(KeyKeyTextService* service)
    { return service->m_state.compositionText.empty() && service->m_state.committedText.empty() &&
        !service->m_state.candidateVisible && !service->m_errorRecoveryPending; }
    static void Attach(KeyKeyTextService* service, ITfComposition* composition)
    { composition->AddRef(); service->m_composition = composition; }
    static bool Pending(KeyKeyTextService* service) { return service->m_reloadCancellationPending; }
    static KeyKeyTSF::InputMethod Bound(KeyKeyTextService* service) { return service->m_inputConfiguration.selected; }
    static bool Refresh(KeyKeyTextService* service) { return service->RefreshManagedTable(); }
    static KeyKeyTSF::EngineState State(KeyKeyTextService* service) { return service->m_state; }
    static std::wstring Binding(KeyKeyTextService* service)
    { std::wstring text; KeyKeyTSF::FormatInputConfiguration(service->m_inputConfiguration, &text); return text; }
    static void RecoverOldTimer(KeyKeyTextService* service) { service->OnErrorRecoveryTimer(); }
    static void BeginOldTimer(KeyKeyTextService* service) { service->m_errorRecoveryPending = true; }
    static bool Routes(KeyKeyTextService* service, WPARAM key)
    { return service->ShouldRouteKey(key); }
    static bool OutputShortcut(KeyKeyTextService* service, WPARAM key, bool* simplified)
    { return service->TryGetOutputModeShortcut(key, simplified); }
};

int wmain(int argc, wchar_t** argv)
{
    using namespace KeyKeyTSF;
    if (argc != 3) return 2;
    g_moduleInstance = GetModuleHandleW(nullptr);
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t temporary[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, temporary)) return 2;
    const auto owned = std::filesystem::path(temporary) / (L"OpenTPM-MethodSwitch-" +
        std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    if (!std::filesystem::create_directory(owned)) return 2;
    std::filesystem::create_directory(owned / L"Tables");
    const std::wstring settings = L"Software\\OpenTPMTests\\InputSwitch-" +
        std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    CinTableStorage::SetTestManagedDirectory((owned / L"Tables").wstring());
    FunctionMenu::SetTestSettingsKey(settings);
    FunctionMenu::SetTestCinPicker(Pick);
    WriteTable(owned / L"Easy.cin", "Easy");
    WriteTable(owned / L"Cangjie.cin", "Cangjie", true);
    WriteTable(owned / L"Generic.cin", "Generic");
    WriteTable(owned / L"Replacement.cin", "Replacement", true);
    { std::ofstream invalid(owned / L"Invalid.cin"); invalid << "%chardef begin\nbroken\n"; }
    Check(FunctionMenu::InputConfiguration().selected == InputMethod::Easy && MenuHasNoMethodSelector(),
        "default_method_preserved_without_selector_or_replacement_submenus");
    const HRESULT configurationWrite = FunctionMenu::SetInputConfiguration(InputMethodConfiguration{});
    std::printf("configuration_write=0x%08lX\n", configurationWrite);
    Check(configurationWrite == S_OK, "isolated_selection_registry_is_writable");
    auto service = KeyKeyTextServiceTestAccess::Create();
    SwitchingContext context, otherContext;
    KeyKeyTextServiceTestAccess::Focus(service, &context);
    Check(KeyKeyTextServiceTestAccess::Start(service), "missing_table_does_not_fail_engine_startup");
    BYTE initialKeyboard[256] = {}, savedKeyboard[256] = {};
    GetKeyboardState(savedKeyboard);
    SetKeyboardState(initialKeyboard);
    for (WPARAM key : { WPARAM('M'), WPARAM(VK_SPACE), WPARAM(VK_RETURN) }) {
        BOOL eaten = TRUE;
        Check(service->OnTestKeyDown(&context, key, 0, &eaten) == S_OK && !eaten &&
            service->OnKeyDown(&context, key, 0, &eaten) == S_OK && !eaten &&
            KeyKeyTextServiceTestAccess::Empty(service) && context.unexpectedDocumentWrites == 0,
            "missing_table_keys_pass_through_without_composition_or_document_writes");
    }
    SetKeyboardState(savedKeyboard);
    Check(CinTableStorage::ImportTable(InputMethod::Easy, L"", (owned / L"Easy.cin").c_str()) &&
        CinTableStorage::ImportTable(InputMethod::Cangjie, L"", (owned / L"Cangjie.cin").c_str()),
        "independent_easy_and_cangjie_encrypted_imports");
    std::wstring easyPath, cangjiePath, genericPath;
    Check(CinTableStorage::GetManagedTablePath(InputMethod::Easy, L"", &easyPath) &&
        CinTableStorage::GetManagedTablePath(InputMethod::Cangjie, L"", &cangjiePath) &&
        CinTableStorage::GetManagedTablePath(InputMethod::Generic, L"", &genericPath) &&
        easyPath != cangjiePath && genericPath != easyPath && genericPath != cangjiePath,
        "three_separate_table_paths_easy_legacy_path_preserved");
    Check(!CinTableStorage::GetManagedTablePath(InputMethod::Generic, L"..\\EasyInput", &genericPath) &&
        !CinTableStorage::ImportTable(InputMethod::Generic, L"..", (owned / L"Generic.cin").c_str()),
        "version_path_traversal_rejected");
    auto second = KeyKeyTextServiceTestAccess::Create();
    auto menu = new LangBarItem(service, LangBarItem::Kind::OutputState);
    Check(service->CurrentInputMethod() == InputMethod::Easy &&
        KeyKeyTextServiceTestAccess::OpenCandidates(service) &&
        KeyKeyTextServiceTestAccess::Candidates(service).find(L"Easy1") != std::wstring::npos,
        "missing_table_service_loads_imported_easy_table_and_candidates_without_recreation");
    TestComposition composition;
    KeyKeyTextServiceTestAccess::Attach(service, &composition);
    KeyKeyTextServiceTestAccess::BeginOldTimer(service);
    const HRESULT firstSwitch = service->SwitchInputMethod(InputMethod::Cangjie);
    std::printf("first_switch=0x%08lX roots_empty=%d ends=%u bound=%u\n", firstSwitch,
        composition.range.roots.empty(), composition.ends,
        static_cast<unsigned>(KeyKeyTextServiceTestAccess::Bound(service)));
    Check(firstSwitch == S_OK &&
        composition.range.roots.empty() && composition.ends == 1 &&
        context.unexpectedDocumentWrites == 0 && KeyKeyTextServiceTestAccess::Empty(service),
        "switch_cancels_only_uncommitted_roots_candidates_and_error_timer");
    KeyKeyTextServiceTestAccess::RecoverOldTimer(service);
    Check(KeyKeyTextServiceTestAccess::Empty(service) &&
        FunctionMenu::InputConfiguration().selected == InputMethod::Cangjie && MenuHasNoMethodSelector(),
        "internal_switch_keeps_selector_absent_stale_timer_cannot_commit");
    Check(second->CurrentInputMethod() == InputMethod::Cangjie &&
        KeyKeyTextServiceTestAccess::OpenCandidates(second) &&
        KeyKeyTextServiceTestAccess::Candidates(second).find(L"Cangjie1") != std::wstring::npos,
        "other_service_observes_shared_selection_before_input");
    Check(KeyKeyTextServiceTestAccess::OpenCandidates(service),
        "loaded_nondefault_service_has_candidates_before_binding_corruption");
    std::filesystem::path bindingFile;
    for (const auto& entry : std::filesystem::directory_iterator(owned / L"Tables"))
        if (entry.path().filename().wstring().find(L"InputMethods-") == 0 &&
            entry.path().extension() == L".dat") bindingFile = entry.path();
    std::ifstream bindingInput(bindingFile, std::ios::binary);
    const std::string bindingBytes((std::istreambuf_iterator<char>(bindingInput)),
        std::istreambuf_iterator<char>());
    bindingInput.close();
    Check(!bindingFile.empty() && !bindingBytes.empty(), "find_only_owned_shared_binding_fixture");
    const auto writeBinding = [&bindingFile](const std::string& bytes) {
        if (bindingFile.empty()) return false;
        std::ofstream output(bindingFile, std::ios::binary);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        return output.good();
    };
    const auto stateBeforeCorruption = KeyKeyTextServiceTestAccess::State(service);
    const auto bindingBeforeCorruption = KeyKeyTextServiceTestAccess::Binding(service);
    const auto writesBeforeCorruption = context.unexpectedDocumentWrites;
    Check(writeBinding("malformed") && KeyKeyTextServiceTestAccess::Refresh(service),
        "malformed_shared_binding_keeps_loaded_engine_available");
    const auto stateAfterCorruption = KeyKeyTextServiceTestAccess::State(service);
    Check(KeyKeyTextServiceTestAccess::Binding(service) == bindingBeforeCorruption &&
        stateAfterCorruption.compositionText == stateBeforeCorruption.compositionText &&
        stateAfterCorruption.committedText == stateBeforeCorruption.committedText &&
        stateAfterCorruption.candidatePage == stateBeforeCorruption.candidatePage &&
        stateAfterCorruption.candidateKeys == stateBeforeCorruption.candidateKeys &&
        stateAfterCorruption.candidateVisible == stateBeforeCorruption.candidateVisible &&
        context.unexpectedDocumentWrites == writesBeforeCorruption,
        "malformed_shared_binding_preserves_nondefault_binding_roots_candidates_and_document");
    Check(writeBinding(bindingBytes) && KeyKeyTextServiceTestAccess::Refresh(service) &&
        KeyKeyTextServiceTestAccess::Binding(service) == bindingBeforeCorruption &&
        KeyKeyTextServiceTestAccess::Candidates(service) == stateBeforeCorruption.candidatePage,
        "restored_shared_binding_resumes_refresh_without_cancelling_existing_input");
    HKEY staleSettings = nullptr;
    const auto staleOpened = RegCreateKeyExW(HKEY_CURRENT_USER, settings.c_str(), 0, nullptr,
        0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &staleSettings, nullptr);
    const wchar_t staleHostBinding[] = L"0 - - -";
    const auto staleWritten = staleOpened == ERROR_SUCCESS ? RegSetValueExW(staleSettings,
        L"InputMethods", 0, REG_SZ, reinterpret_cast<const BYTE*>(staleHostBinding),
        sizeof(staleHostBinding)) : staleOpened;
    if (staleSettings) RegCloseKey(staleSettings);
    const auto sharedBeforeRefresh = FunctionMenu::InputConfiguration();
    auto sharedReplacement = sharedBeforeRefresh;
    sharedReplacement.versions[1] = std::wstring(32, L'F');
    Check(staleWritten == ERROR_SUCCESS &&
        CinTableStorage::ImportTable(InputMethod::Cangjie, sharedReplacement.versions[1],
            (owned / L"Replacement.cin").c_str()) &&
        FunctionMenu::SetInputConfiguration(sharedReplacement, &sharedBeforeRefresh) == S_OK &&
        KeyKeyTextServiceTestAccess::Refresh(service) && KeyKeyTextServiceTestAccess::Empty(service) &&
        KeyKeyTextServiceTestAccess::OpenCandidates(service) &&
        KeyKeyTextServiceTestAccess::Bound(service) == InputMethod::Cangjie &&
        KeyKeyTextServiceTestAccess::Candidates(service).find(L"Replacement1") != std::wstring::npos &&
        context.unexpectedDocumentWrites == writesBeforeCorruption,
        "loaded_service_reloads_shared_new_candidates_despite_stale_host_registry");
    pickerResult = S_FALSE;
    Check(service->SwitchInputMethod(InputMethod::Generic) == S_FALSE && pickerCalls == 1 &&
        FunctionMenu::InputConfiguration().selected == InputMethod::Cangjie,
        "missing_generic_chooser_cancel_keeps_previous_selection");
    pickerResult = S_OK; pickerSource = owned / L"Invalid.cin";
    Check(FAILED(service->SwitchInputMethod(InputMethod::Generic)) &&
        service->CurrentInputMethod() == InputMethod::Cangjie,
        "invalid_generic_import_does_not_switch");
    pickerSource = owned / L"Generic.cin";
    Check(service->SwitchInputMethod(InputMethod::Generic) == S_OK &&
        FunctionMenu::InputConfiguration().selected == InputMethod::Generic && MenuHasNoMethodSelector(),
        "missing_generic_import_then_load_then_publish_selection");
    const auto genericVersion = FunctionMenu::InputConfiguration().versions[2];
    const unsigned callsAfterImport = pickerCalls;
    Check(service->SwitchInputMethod(InputMethod::Easy) == S_OK &&
        service->SwitchInputMethod(InputMethod::Generic) == S_OK && pickerCalls == callsAfterImport,
        "existing_generic_switch_does_not_open_chooser");
    for (auto method : { InputMethod::Easy, InputMethod::Cangjie, InputMethod::Generic }) {
        Check(service->SwitchInputMethod(method) == S_OK,
            "backend_selects_method_for_table_replacement_regression");
        pickerSource = owned / L"Replacement.cin";
        const auto oldConfiguration = FunctionMenu::InputConfiguration();
        const auto index = static_cast<unsigned>(method);
        std::wstring before, after;
        CinTableStorage::ReadManagedTable(method, oldConfiguration.versions[index], &before);
        pickerResult = S_FALSE;
        Check(service->SwitchInputMethod(method, true) == S_FALSE &&
            FunctionMenu::InputConfiguration().versions[index] == oldConfiguration.versions[index],
            "replacement_cancel_retains_selected_version");
        pickerResult = E_FAIL;
        Check(FAILED(service->SwitchInputMethod(method, true)) &&
            FunctionMenu::InputConfiguration().versions[index] == oldConfiguration.versions[index],
            "replacement_helper_failure_retains_selected_version");
        pickerResult = S_OK; omitImportedPair = true;
        Check(FAILED(service->SwitchInputMethod(method, true)) &&
            FunctionMenu::InputConfiguration().versions[index] == oldConfiguration.versions[index],
            "replacement_runtime_load_failure_retains_selected_version");
        omitImportedPair = false;
        Check(service->SwitchInputMethod(method, true) == S_OK &&
            FunctionMenu::InputConfiguration().versions[index] != oldConfiguration.versions[index] &&
            CinTableStorage::ReadManagedTable(method, oldConfiguration.versions[index], &after) && before == after,
            "replacement_uses_new_encrypted_version_old_pair_not_overwritten");
        Check(!CinTableStorage::ImportTable(method, FunctionMenu::InputConfiguration().versions[index],
            pickerSource.c_str()), "immutable_version_cannot_be_overwritten");
        Check(KeyKeyTextServiceTestAccess::OpenCandidates(service) &&
            KeyKeyTextServiceTestAccess::Candidates(service).find(L"Replacement1") != std::wstring::npos,
            "replacement_engine_actually_uses_new_table");
    }
    Check(service->SwitchInputMethod(InputMethod::Easy, true) == S_FALSE,
        "inactive_method_has_no_replacement_action");
    Check(CinTableStorage::ReadManagedTable(InputMethod::Generic, genericVersion, &genericPath) &&
        genericPath.find(L"Generic1") != std::wstring::npos, "first_generic_version_still_unchanged");
    for (UINT id = 401; id <= 410; ++id) {
        const auto configuration = FunctionMenu::InputConfiguration();
        const auto calls = pickerCalls;
        const HRESULT result = menu->OnMenuSelect(id);
        const auto current = FunctionMenu::InputConfiguration();
        Check(result == S_OK && current.selected == configuration.selected &&
            current.versions[0] == configuration.versions[0] &&
            current.versions[1] == configuration.versions[1] &&
            current.versions[2] == configuration.versions[2] && pickerCalls == calls,
            "retired_menu_commands_cannot_switch_or_open_table_picker");
    }
    Check(service->SwitchInputMethod(InputMethod::Generic) == S_OK,
        "restore_internal_test_binding_before_async_cancellation");

    // Deferred TSF edit locks must not publish a selection before cancellation completes.
    context.queue = true;
    TestComposition asynchronous;
    KeyKeyTextServiceTestAccess::Attach(service, &asynchronous);
    Check(service->SwitchInputMethod(InputMethod::Easy) == TF_S_ASYNC &&
        KeyKeyTextServiceTestAccess::Pending(service) &&
        FunctionMenu::InputConfiguration().selected == InputMethod::Generic,
        "async_cancellation_keeps_previous_star_until_completion");
    Check(context.Complete() == S_OK && KeyKeyTextServiceTestAccess::Bound(service) == InputMethod::Easy &&
        FunctionMenu::InputConfiguration().selected == InputMethod::Easy && asynchronous.range.roots.empty(),
        "async_cancellation_completion_applies_prevalidated_engine");
    TestComposition refusing;
    refusing.range.writeResult = E_FAIL;
    KeyKeyTextServiceTestAccess::Attach(service, &refusing);
    Check(service->SwitchInputMethod(InputMethod::Cangjie) == TF_S_ASYNC && context.Complete() == E_FAIL &&
        FunctionMenu::InputConfiguration().selected == InputMethod::Easy &&
        KeyKeyTextServiceTestAccess::Bound(service) == InputMethod::Easy,
        "async_cancellation_failure_does_not_publish_selection");
    refusing.range.writeResult = S_OK;
    Check(service->SwitchInputMethod(InputMethod::Cangjie) == TF_S_ASYNC,
        "failed_cancellation_can_be_retried");
    KeyKeyTextServiceTestAccess::Focus(service, &otherContext);
    Check(context.Complete() == S_OK && FunctionMenu::InputConfiguration().selected == InputMethod::Easy &&
        KeyKeyTextServiceTestAccess::Bound(service) == InputMethod::Easy,
        "old_focus_callback_cannot_apply_prepared_switch");
    context.queue = false;
    KeyKeyTextServiceTestAccess::Focus(service, &context);

    BYTE keyboard[256] = {}, saved[256] = {};
    GetKeyboardState(saved);
    keyboard[VK_CONTROL] = keyboard[VK_MENU] = keyboard[VK_SHIFT] = 0x80;
    SetKeyboardState(keyboard);
    Check(service->SwitchInputMethod(InputMethod::Generic) == S_OK,
        "internal_test_binding_set_before_retired_shortcuts");
    const auto shortcutConfiguration = FunctionMenu::InputConfiguration();
    const auto shortcutPickerCalls = pickerCalls;
    BOOL eaten = FALSE;
    for (WPARAM key : { WPARAM('1'), WPARAM('2'), WPARAM('3'), WPARAM(VK_NUMPAD1),
        WPARAM(VK_NUMPAD2), WPARAM(VK_NUMPAD3) }) {
        Check(!KeyKeyTextServiceTestAccess::Routes(service, key) &&
            service->OnTestKeyDown(&context, key, 0, &eaten) == S_OK && !eaten &&
            service->OnKeyDown(&context, key, 0, &eaten) == S_OK && !eaten,
            "removed_number_shortcuts_pass_through_both_key_handlers");
        service->OnKeyUp(&context, key, 0, &eaten);
    }
    GUID retiredKey = { 0x7e16c81d, 0x471c, 0x4f8b, { 0xa2,0x08,0x62,0x35,0x4e,0xca,0x80,0 } };
    for (BYTE index : { BYTE(1), BYTE(2), BYTE(3) }) {
        retiredKey.Data4[7] = index;
        Check(service->OnPreservedKey(&context, retiredKey, &eaten) == S_OK && !eaten,
            "retired_preserved_key_guids_are_not_handled");
    }
    const auto afterShortcuts = FunctionMenu::InputConfiguration();
    Check(afterShortcuts.selected == shortcutConfiguration.selected &&
        afterShortcuts.versions[0] == shortcutConfiguration.versions[0] &&
        afterShortcuts.versions[1] == shortcutConfiguration.versions[1] &&
        afterShortcuts.versions[2] == shortcutConfiguration.versions[2] &&
        pickerCalls == shortcutPickerCalls, "removed_shortcuts_preserve_binding_and_do_not_open_picker");
    bool simplified = false;
    Check(KeyKeyTextServiceTestAccess::OutputShortcut(service, VK_OEM_4, &simplified) && simplified &&
        KeyKeyTextServiceTestAccess::Routes(service, VK_OEM_4) &&
        service->OnTestKeyDown(&context, VK_OEM_4, 0, &eaten) == S_OK && eaten &&
        service->OnKeyDown(&context, VK_OEM_4, 0, &eaten) == S_OK && eaten && service->IsSimplifiedOutput(),
        "ctrl_alt_shift_left_bracket_still_selects_simplified_output");
    Check(KeyKeyTextServiceTestAccess::OutputShortcut(service, VK_OEM_6, &simplified) && !simplified &&
        KeyKeyTextServiceTestAccess::Routes(service, VK_OEM_6) &&
        service->OnTestKeyDown(&context, VK_OEM_6, 0, &eaten) == S_OK && eaten &&
        service->OnKeyDown(&context, VK_OEM_6, 0, &eaten) == S_OK && eaten && !service->IsSimplifiedOutput(),
        "ctrl_alt_shift_right_bracket_still_selects_traditional_output");
    SetKeyboardState(saved);
    context.property.inputScope.scopes[0] = IS_PASSWORD;
    Check(service->SwitchInputMethod(InputMethod::Easy) == S_FALSE &&
        FunctionMenu::InputConfiguration().selected == InputMethod::Generic,
        "secure_field_cannot_switch_or_import");
    context.property.inputScope.scopes[0] = IS_DEFAULT;
    menu->Release();
    KeyKeyTextServiceTestAccess::Destroy(service);
    KeyKeyTextServiceTestAccess::Destroy(second);

    // Run the production native parser/crypto/DPAPI path against both supplied files.
    for (unsigned index = 0; index < 2; ++index) {
        const auto method = static_cast<InputMethod>(index);
        std::wstring source;
        CinTableEngine engine;
        const bool imported = CinTableStorage::ImportTable(method, L"", argv[index + 1]);
        Check(imported && CinTableStorage::ReadManagedTable(method, L"", &source) && engine.ReloadTable(source),
            index == 0 ? "supplied_easy_native_parser_encrypted_roundtrip" : "supplied_corrected_cangjie_native_parser_encrypted_roundtrip");
        if (!source.empty()) SecureZeroMemory(source.data(), source.size() * sizeof(wchar_t));
    }
    Check(context.unexpectedDocumentWrites == 0 && context.references == 1 && otherContext.references == 1 &&
        composition.references == 1 && asynchronous.references == 1 && refusing.references == 1 &&
        g_moduleReferenceCount == 0, "no_document_insertion_and_com_references_balanced");
    FunctionMenu::SetTestCinPicker(nullptr);
    FunctionMenu::SetTestSettingsKey(L"");
    CinTableStorage::SetTestManagedDirectory(L"");
    RegDeleteTreeW(HKEY_CURRENT_USER, settings.c_str());
    std::filesystem::remove_all(owned);
    if (SUCCEEDED(com)) CoUninitialize();
    std::printf("cases=%u regressions=%u\n", cases, failures);
    return failures ? 1 : 0;
}
