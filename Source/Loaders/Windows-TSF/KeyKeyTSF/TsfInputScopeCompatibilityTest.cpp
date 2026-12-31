// Reuse the resolver's synthetic COM objects without duplicating their contracts.
#define wmain ResolverContractTests
#include "TsfInputScopeResolverTest.cpp"
#undef wmain

#include "TsfTextService.h"
#include <cstdio>

#if !defined(KEYKEY_TSF_RELOAD_TEST) || !defined(KEYKEY_TSF_STORAGE_TEST)
#error Isolated test hooks are required.
#endif

HINSTANCE g_moduleInstance = nullptr;
volatile LONG g_moduleReferenceCount = 0;

struct KeyKeyTextServiceTestAccess
{
    static KeyKeyTextService* Create()
    {
        auto service = new KeyKeyTextService();
        service->m_isActive = TRUE;
        service->m_fullWidthMode = true;
        if (!service->m_cinEngine.ReloadTable(
            L"%ename Test\n%selkey asdfghjkl;\n%keyname begin\nm M\n"
            L"%keyname end\n%chardef begin\nm Candidate\n%chardef end\n")) {
            service->Release();
            return nullptr;
        }
        service->m_activeEngine = KeyKeyTextService::ActiveEngine::Cin;
        return service;
    }
    static void Destroy(KeyKeyTextService* service)
    {
        service->SetFocusedContext(nullptr);
        service->m_isActive = FALSE;
        service->Release();
    }
    static void Focus(KeyKeyTextService* service, ITfContext* context)
    { service->SetFocusedContext(context); }
    static KeyKeyTSF::InputScopePolicy Read(KeyKeyTextService* service, ITfContext* context)
    { return service->GetInputScopePolicy(context); }
    static KeyKeyTSF::InputScopePolicy Stored(KeyKeyTextService* service)
    { return service->m_inputScopePolicy; }
    static HRESULT Apply(KeyKeyTextService* service, ITfContext* context)
    {
        KeyKeyTSF::EngineState state;
        state.committedText = L"Synthetic";
        return service->ApplyEngineState(kReadCookie, context, state,
            service->m_stateGeneration);
    }
    static bool Native(KeyKeyTextService* service)
    {
        return !service->IsChineseMode() && !service->IsFullWidthMode() &&
            !service->ToggleFullWidthMode() && !service->ShouldRouteKey('M') &&
            !service->CommitDirectKey(nullptr, 'M') &&
            !service->m_state.candidateVisible && service->m_state.committedText.empty();
    }
    static void Preferences(KeyKeyTextService* service, bool chinese, bool fullWidth)
    {
        service->m_chineseMode = chinese;
        service->m_fullWidthMode = fullWidth;
    }
    static void SecureActivation(KeyKeyTextService* service, bool secure)
    { service->m_secureActivation = secure; }
};

// Refuse only the separate scope read lock; ordinary write sessions still run.
class ScopeReadRefusalContext final : public FakeContext
{
public:
    bool refuseScopeRead = false;
    HRESULT scopeRequestResult = S_OK;
    HRESULT scopeEditResult = TF_E_SYNCHRONOUS;

    STDMETHODIMP RequestEditSession(TfClientId clientId, ITfEditSession* session,
        DWORD flags, HRESULT* output) override
    {
        if (refuseScopeRead && flags == (TF_ES_SYNC | TF_ES_READ)) {
            *output = scopeEditResult;
            return scopeRequestResult;
        }
        return FakeContext::RequestEditSession(clientId, session, flags, output);
    }
};

int main()
{
    using KeyKeyTSF::InputScopePolicy;
    // No import, encryption, or real managed store: keep only an in-memory table.
    wchar_t temporary[MAX_PATH] = {};
    const DWORD length = GetTempPathW(MAX_PATH, temporary);
    if (!length || length >= MAX_PATH)
        return 2;
    const std::wstring isolated = std::wstring(temporary) +
        L"OpenTPM-ScopeCompatibility-" + std::to_wstring(GetCurrentProcessId()) +
        L"-" + std::to_wstring(GetTickCount64()) + L"\\Tables";
    if (GetFileAttributesW(isolated.c_str()) != INVALID_FILE_ATTRIBUTES)
        return 2;
    KeyKeyTSF::CinTableStorage::SetTestManagedDirectory(isolated);

    unsigned int regressions = 0;
    unsigned int cases = 0;
    const auto check = [&](bool passed, const char* name) {
        ++cases;
        std::printf("case=%s passed=%d\n", name, passed);
        if (!passed)
            ++regressions;
    };
    auto service = KeyKeyTextServiceTestAccess::Create();
    if (!service)
        return 2;
    {
        FakeContext context;
        context.property.result = E_FAIL;
        KeyKeyTextServiceTestAccess::Focus(service, &context);
        check(KeyKeyTextServiceTestAccess::Read(service, &context) ==
            InputScopePolicy::Normal, "unknown_scope_is_compatible");
        BOOL eaten = FALSE;
        check(service->OnTestKeyDown(&context, 'M', 0, &eaten) == S_OK && eaten,
            "unknown_scope_routes_cin_key");
        eaten = FALSE;
        check(service->OnKeyDown(&context, 'M', 0, &eaten) == S_OK && eaten,
            "unknown_scope_actual_key_handler_is_compatible");
        // The synthetic context rejects insertion; this result proves the write
        // guard reached CommitText, without inserting any document text.
        check(KeyKeyTextServiceTestAccess::Apply(service, &context) == E_NOINTERFACE,
            "unknown_scope_write_guard_is_compatible");
        check(context.range.emptyReads == 0 && context.compartmentManagerQueries == 0 &&
            context.range.textReads == 0, "release_path_has_no_diagnostic_or_text_reads");
        KeyKeyTextServiceTestAccess::Focus(service, nullptr);
    }
    const InputScope scopes[] = { IS_PASSWORD, IS_NUMERIC_PASSWORD, IS_PRIVATE,
        IS_NUMERIC_PIN, IS_ALPHANUMERIC_PIN, IS_ALPHANUMERIC_PIN_SET, IS_DIGITS };
    for (InputScope scope : scopes) {
        for (unsigned int failure = 0; failure != 14; ++failure) {
            ScopeReadRefusalContext context;
            context.property.inputScope.scopes[0] = scope;
            context.property.inputScope.count = 1;
            const auto expected = scope == IS_DIGITS ? InputScopePolicy::NumericDirect
                : InputScopePolicy::Secure;
            KeyKeyTextServiceTestAccess::Focus(service, &context);
            BOOL eaten = TRUE;
            check(service->OnTestKeyDown(&context, 'M', 0, &eaten) == S_OK && !eaten &&
                KeyKeyTextServiceTestAccess::Stored(service) == expected &&
                KeyKeyTextServiceTestAccess::Native(service), "declared_scope_is_native_ascii");
            eaten = TRUE;
            check(service->OnKeyDown(&context, 'M', 0, &eaten) == S_OK && !eaten &&
                KeyKeyTextServiceTestAccess::Native(service), "declared_scope_actual_key_is_native");

            // A missing or ambiguous read is not evidence that a password field was left.
            switch (failure) {
            case 0: context.propertyResult = E_NOTIMPL; break;
            case 1: context.propertyResult = E_NOINTERFACE; break;
            case 2: context.propertyResult = S_FALSE; break;
            case 3: context.propertyResult = E_FAIL; break;
            case 4: context.property.result = E_FAIL; break;
            case 5: context.selectionResult = TF_E_NOLOCK; break;
            case 6: context.hasSelection = false; break;
            case 7:
            case 8:
                context.refuseScopeRead = true;
                context.scopeRequestResult = failure == 7 ? S_OK : TF_E_LOCKED;
                context.property.inputScope.scopes[0] = IS_DEFAULT;
                break;
            case 9: context.property.inputScope.result = E_FAIL; break;
            case 10: context.property.type = VT_EMPTY; break;
            case 11: context.property.inputScope.count = 0; break;
            case 12: context.property.result = S_FALSE; break;
            case 13:
                context.property.inputScope.scopes[0] = IS_DEFAULT;
                context.property.inputScope.result = S_FALSE;
                break;
            }
            if (expected == InputScopePolicy::Secure) {
                check(KeyKeyTextServiceTestAccess::Read(service, &context) == InputScopePolicy::Secure,
                    "protected_scope_survives_unavailable_read");
                check(KeyKeyTextServiceTestAccess::Apply(service, &context) == S_OK &&
                    KeyKeyTextServiceTestAccess::Native(service), "protected_write_never_attempts_insert");
                eaten = TRUE;
                check(service->OnTestKeyDown(&context, 'M', 0, &eaten) == S_OK && !eaten &&
                    KeyKeyTextServiceTestAccess::Native(service), "protected_test_key_remains_native");
                eaten = TRUE;
                check(service->OnKeyDown(&context, 'M', 0, &eaten) == S_OK && !eaten &&
                    KeyKeyTextServiceTestAccess::Stored(service) == InputScopePolicy::Secure &&
                    KeyKeyTextServiceTestAccess::Native(service), "protected_actual_key_remains_native");
            }
            else {
                check(KeyKeyTextServiceTestAccess::Read(service, &context) == InputScopePolicy::Normal &&
                    KeyKeyTextServiceTestAccess::Apply(service, &context) == E_NOINTERFACE,
                    "ordinary_digits_do_not_latch_secure_policy");
                eaten = FALSE;
                check(service->OnTestKeyDown(&context, 'M', 0, &eaten) == S_OK && eaten &&
                    service->IsChineseMode() && service->IsFullWidthMode(),
                    "unavailable_digits_restore_chinese_preference");
                eaten = FALSE;
                check(service->OnKeyDown(&context, 'M', 0, &eaten) == S_OK && eaten,
                    "unavailable_digits_actual_key_reaches_engine");
            }
            KeyKeyTextServiceTestAccess::Focus(service, nullptr);
            check(context.references == 1 && context.range.references == 1 &&
                context.property.references == 1 && context.property.inputScope.references == 1,
                "scope_references_are_released");
        }
    }
    for (InputScope scope : scopes) {
        FakeContext context;
        context.property.inputScope.scopes[0] = scope;
        context.property.inputScope.count = 1;
        KeyKeyTextServiceTestAccess::Focus(service, &context);
        // The language bar may be the first observer of a protected field.
        service->ToggleChineseModeFromLangBar();
        context.property.result = E_FAIL;
        BOOL eaten = FALSE;
        const auto policy = KeyKeyTextServiceTestAccess::Read(service, &context);
        service->OnTestKeyDown(&context, 'M', 0, &eaten);
        const bool secure = scope != IS_DIGITS;
        check(policy == (secure ? InputScopePolicy::Secure : InputScopePolicy::Normal) &&
            !!eaten == !secure && service->IsChineseMode() == !secure,
            "langbar_secure_read_protects_following_key");
        context.property.result = S_OK;
        context.property.inputScope.scopes[0] = IS_DEFAULT;
        eaten = FALSE;
        check(service->OnTestKeyDown(&context, 'M', 0, &eaten) == S_OK && eaten &&
            service->IsChineseMode() && service->IsFullWidthMode(),
            "explicit_normal_restores_preferences_in_reused_context");
        context.property.result = E_FAIL;
        eaten = FALSE;
        service->OnTestKeyDown(&context, 'M', 0, &eaten);
        check(eaten && service->IsChineseMode(),
            "normal_then_failed_read_remains_compatible");
        KeyKeyTextServiceTestAccess::Focus(service, nullptr);
    }
    {
        FakeContext context;
        KeyKeyTextServiceTestAccess::Preferences(service, false, false);
        KeyKeyTextServiceTestAccess::Focus(service, &context);
        BOOL eaten = TRUE;
        service->OnTestKeyDown(&context, 'M', 0, &eaten);
        check(!eaten && KeyKeyTextServiceTestAccess::Native(service),
            "declared_scope_keeps_english_preference_direct");
        context.property.result = E_FAIL;
        eaten = TRUE;
        check(service->OnTestKeyDown(&context, 'M', 0, &eaten) == S_OK && !eaten &&
            KeyKeyTextServiceTestAccess::Stored(service) == InputScopePolicy::Secure &&
            !service->IsChineseMode() && !service->IsFullWidthMode(),
            "failed_scope_read_preserves_english_halfwidth_preference");
        eaten = TRUE;
        check(service->OnKeyDown(&context, 'M', 0, &eaten) == S_OK && !eaten,
            "failed_scope_read_does_not_force_chinese_output");
        KeyKeyTextServiceTestAccess::Focus(service, nullptr);
        KeyKeyTextServiceTestAccess::Preferences(service, true, true);
    }
    {
        FakeContext context;
        KeyKeyTextServiceTestAccess::Focus(service, &context);
        check(KeyKeyTextServiceTestAccess::Apply(service, &context) == S_OK &&
            KeyKeyTextServiceTestAccess::Native(service), "write_session_also_detects_password");
        FakeContext next;
        next.property.result = E_FAIL;
        KeyKeyTextServiceTestAccess::Focus(service, &next);
        check(KeyKeyTextServiceTestAccess::Read(service, &next) == InputScopePolicy::Normal,
            "known_protection_does_not_cross_contexts");
        KeyKeyTextServiceTestAccess::SecureActivation(service, true);
        check(KeyKeyTextServiceTestAccess::Read(service, &next) == InputScopePolicy::Secure &&
            KeyKeyTextServiceTestAccess::Apply(service, &next) == S_OK &&
            KeyKeyTextServiceTestAccess::Native(service), "secure_activation_overrides_unknown_scope");
        KeyKeyTextServiceTestAccess::SecureActivation(service, false);
        KeyKeyTextServiceTestAccess::Focus(service, nullptr);
    }
    KeyKeyTextServiceTestAccess::Destroy(service);
    KeyKeyTSF::CinTableStorage::SetTestManagedDirectory(L"");
    std::printf("cases=%u regressions=%u\n", cases, regressions);
    return regressions ? 1 : ResolverContractTests();
}
