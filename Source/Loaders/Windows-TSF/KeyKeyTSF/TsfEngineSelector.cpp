#include "TsfTextService.h"
#include "TsfSecureMemory.h"
#include <new>

KeyKeyTSF::InputMethod KeyKeyTextService::CurrentInputMethod()
{
    RefreshManagedTable();
    return m_inputConfiguration.selected;
}

HRESULT KeyKeyTextService::SwitchInputMethod(KeyKeyTSF::InputMethod method, bool replaceTable)
{
    using namespace KeyKeyTSF;
    if (!ValidInputMethod(method)) return E_INVALIDARG;
    if (!m_isActive || IsDirectInputMode() ||
        GetInputScopePolicy(m_focusedContext) != InputScopePolicy::Normal ||
        m_reloadCancellationPending || m_choosingInputTable)
        return S_FALSE;
    RefreshManagedTable();
    if (m_reloadCancellationPending) return S_FALSE;
    if (replaceTable && method != m_inputConfiguration.selected) return S_FALSE;
    auto configuration = FunctionMenu::InputConfiguration();
    auto expected = configuration;
    configuration.selected = method;
    CinTableRevision revision;
    const auto index = static_cast<unsigned>(method);
    if (!CinTableStorage::GetManagedTableRevision(method, configuration.versions[index], &revision))
        return E_FAIL;
    if (replaceTable || (!revision.present && method == InputMethod::Generic)) {
        m_choosingInputTable = true;
        std::wstring version;
        const HRESULT result = FunctionMenu::ChooseCin(GetForegroundWindow(), method, &version);
        m_choosingInputTable = false;
        if (result != S_OK) return result;
        if (version.empty() || !ValidTableVersion(version)) return E_FAIL;
        // The chooser pumps TSF messages. Recheck lifetime and scope after UAC.
        if (!m_isActive || IsDirectInputMode() ||
            GetInputScopePolicy(m_focusedContext) != InputScopePolicy::Normal)
            return S_FALSE;
        configuration = FunctionMenu::InputConfiguration();
        expected = configuration;
        configuration.selected = method;
        configuration.versions[index] = version;
    }
    else if (method == m_inputConfiguration.selected &&
        configuration.versions[index] == m_inputConfiguration.versions[index] &&
        m_cinEngine.IsLoaded())
        return S_OK;
    return PrepareInputMethod(configuration, true, &expected);
}

HRESULT KeyKeyTextService::PrepareInputMethod(
    const KeyKeyTSF::InputMethodConfiguration& configuration, bool publishSelection,
    const KeyKeyTSF::InputMethodConfiguration* expected)
{
    using namespace KeyKeyTSF;
    std::wstring table;
    try {
        if (publishSelection) {
            if (!expected) return E_INVALIDARG;
            m_expectedInputConfiguration = *expected;
        }
        const auto method = configuration.selected;
        const auto& version = configuration.versions[static_cast<unsigned>(method)];
        CinTableRevision revision;
        if (!CinTableStorage::ReadManagedTable(method, version, &table, &revision))
            return E_FAIL;
        ScopedSecureWipe wipe(table.empty() ? nullptr : table.data(), table.size() * sizeof(wchar_t));
        auto prepared = std::make_unique<CinTableEngine>();
        if (!prepared->ReloadTable(table)) return E_FAIL;
        prepared->SetDeleteCompositionOnError(m_cinEngine.DeleteCompositionOnError());
        m_preparedInputConfiguration = configuration;
        m_preparedTableRevision = revision;
        m_publishInputSelection = publishSelection;
        m_preparedInputEngine = std::move(prepared);
        m_inputSwitchResult = S_OK;
        // Drop queued candidate clicks/commits before cancelling only our composition.
        ClearEngineState();
        DeactivateActiveEngine();
        if (m_composition) {
            const HRESULT result = RequestCompositionCancellation(m_focusedContext, true);
            if (FAILED(result)) {
                m_preparedInputEngine.reset();
                m_reloadCancellationPending = false;
                m_reloadCancellationFailed = true;
                return result;
            }
            if (m_reloadCancellationPending) return TF_S_ASYNC;
            // A synchronous completion has already applied (or rejected) the switch.
            return m_inputSwitchResult;
        }
        CompleteInputMethodSwitch();
        return m_inputSwitchResult;
    }
    catch (const std::bad_alloc&) {
        if (!table.empty()) SecureZeroMemory(table.data(), table.size() * sizeof(wchar_t));
        m_preparedInputEngine.reset();
        return E_OUTOFMEMORY;
    }
}

void KeyKeyTextService::CompleteInputMethodSwitch()
{
    if (!m_preparedInputEngine) return;
    if (m_publishInputSelection) {
        m_inputSwitchResult = KeyKeyTSF::FunctionMenu::SetInputConfiguration(
            m_preparedInputConfiguration, &m_expectedInputConfiguration);
        if (FAILED(m_inputSwitchResult)) {
            m_preparedInputEngine.reset();
            if (!IsDirectInputMode()) ActivateActiveEngine();
            return;
        }
    }
    m_cinEngine.Swap(*m_preparedInputEngine);
    m_preparedInputEngine.reset();
    m_inputConfiguration = std::move(m_preparedInputConfiguration);
    m_tableRevision = m_preparedTableRevision;
    m_hasTableRevision = true;
    m_reloadCancellationFailed = false;
    m_activeEngine = ActiveEngine::Cin;
    if (!IsDirectInputMode()) m_cinEngine.Activate();
    if (m_isActive && m_outputStateItem)
        m_outputStateItem->NotifyUpdate(TF_LBI_STATUS | TF_LBI_ICON | TF_LBI_TEXT);
}

bool KeyKeyTextService::RefreshManagedTable()
{
    if (m_reloadCancellationPending || m_choosingInputTable)
        return false;

    try {
        KeyKeyTSF::InputMethodConfiguration configuration;
        if (FAILED(KeyKeyTSF::FunctionMenu::ReadInputConfiguration(&configuration)))
            return m_cinEngine.IsLoaded() && !m_reloadCancellationFailed;
#if defined(OPENTPM_STANDARD_INSTALL)
        configuration.selected = m_profileMethod;
#endif
        const auto method = configuration.selected;
        const auto& version = configuration.versions[static_cast<unsigned>(method)];
        const bool sameBinding = method == m_inputConfiguration.selected &&
            version == m_inputConfiguration.versions[static_cast<unsigned>(method)];
        KeyKeyTSF::CinTableRevision revision;
        if (!KeyKeyTSF::CinTableStorage::GetManagedTableRevision(method, version, &revision))
            return m_cinEngine.IsLoaded() && !m_reloadCancellationFailed;
        if (sameBinding && m_hasTableRevision && revision == m_tableRevision)
            return m_cinEngine.IsLoaded() && !m_reloadCancellationFailed;

        if (revision.present && !IsSecureInputMode()) {
            const HRESULT result = PrepareInputMethod(configuration, false);
            return result == S_OK ? m_cinEngine.IsLoaded() :
                (FAILED(result) && !m_reloadCancellationFailed && m_cinEngine.IsLoaded());
        }
        // A missing externally selected table must not replace a usable binding.
        if (!revision.present && !sameBinding)
            return m_cinEngine.IsLoaded() && !m_reloadCancellationFailed;

        ClearEngineState();
        DeactivateActiveEngine();
        if (m_composition) {
            const HRESULT result = RequestCompositionCancellation(m_focusedContext, true);
            if (FAILED(result) || m_reloadCancellationPending || m_reloadCancellationFailed)
                return false;
        }

        m_cinEngine.UnloadTable();
        m_activeEngine = ActiveEngine::None;
        // Secure fields must not bind a new table until normal input resumes.
        m_hasTableRevision = !revision.present;
        m_tableRevision = revision;
        m_reloadCancellationFailed = false;
        return m_cinEngine.IsLoaded();
    }
    catch (const std::bad_alloc&) {
        return m_cinEngine.IsLoaded() && !m_reloadCancellationFailed;
    }
}

bool KeyKeyTextService::StartActiveEngine()
{
    // One Windows profile hosts all three internal CIN methods. Future input
    // engines can be selected here and exchange the shared EngineState.
    RefreshManagedTable();
    // Stay registered when no table is installed. A later import can become
    // usable before the next key without requiring the host to recreate us.
    return true;
}

bool KeyKeyTextService::ActivateActiveEngine()
{
    switch (m_activeEngine) {
    case ActiveEngine::Cin:
        return m_cinEngine.Activate();
    default:
        return false;
    }
}

void KeyKeyTextService::DeactivateActiveEngine()
{
    switch (m_activeEngine) {
    case ActiveEngine::Cin:
        m_cinEngine.Deactivate();
        break;
    default:
        break;
    }
}

bool KeyKeyTextService::HandleActiveEngineKey(unsigned int keyCode, unsigned int modifiers,
    KeyKeyTSF::EngineState* state)
{
    switch (m_activeEngine) {
    case ActiveEngine::Cin:
        return m_cinEngine.HandleKey(keyCode, modifiers, state);
    default:
        return false;
    }
}
