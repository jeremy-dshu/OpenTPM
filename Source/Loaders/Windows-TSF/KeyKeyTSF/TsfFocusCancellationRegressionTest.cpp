#include "TsfTextService.h"
#include <cstdio>

#if !defined(KEYKEY_TSF_RELOAD_TEST) || !defined(KEYKEY_TSF_STORAGE_TEST)
#error Isolated test hooks are required.
#endif

HINSTANCE g_moduleInstance = nullptr;
volatile LONG g_moduleReferenceCount = 0;

class RefusingContext final : public ITfContext
{
public:
    ULONG references = 1;
    HRESULT requestResult = S_OK;
    UINT requests = 0;
    bool queueCancellation = false;
    ITfEditSession* pendingSession = nullptr;
    STDMETHODIMP QueryInterface(REFIID iid, void** output) override
    {
        *output = nullptr;
        if (iid != IID_IUnknown && iid != IID_ITfContext)
            return E_NOINTERFACE;
        *output = static_cast<ITfContext*>(this);
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
    STDMETHODIMP_(ULONG) Release() override { return --references; }
    STDMETHODIMP RequestEditSession(TfClientId, ITfEditSession* session, DWORD flags,
        HRESULT* result) override
    {
        ++requests;
        if (queueCancellation) {
            if (flags & TF_ES_SYNC) {
                *result = TF_E_SYNCHRONOUS;
                return S_OK;
            }
            if (pendingSession)
                return E_UNEXPECTED;
            pendingSession = session;
            session->AddRef();
            *result = TF_S_ASYNC;
            return S_OK;
        }
        *result = E_FAIL;
        return requestResult;
    }
    HRESULT CompletePending()
    {
        if (!pendingSession)
            return E_UNEXPECTED;
        ITfEditSession* session = pendingSession;
        pendingSession = nullptr;
        const HRESULT result = session->DoEditSession(27);
        session->Release();
        return result;
    }
    STDMETHODIMP InWriteSession(TfClientId, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP GetSelection(TfEditCookie, ULONG, ULONG, TF_SELECTION*, ULONG*) override { return E_NOTIMPL; }
    STDMETHODIMP SetSelection(TfEditCookie, ULONG, const TF_SELECTION*) override { return E_NOTIMPL; }
    STDMETHODIMP GetStart(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP GetEnd(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP GetActiveView(ITfContextView**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumViews(IEnumTfContextViews**) override { return E_NOTIMPL; }
    STDMETHODIMP GetStatus(TF_STATUS*) override { return E_NOTIMPL; }
    STDMETHODIMP GetProperty(REFGUID, ITfProperty**) override { return E_NOTIMPL; }
    STDMETHODIMP GetAppProperty(REFGUID, ITfReadOnlyProperty**) override { return E_NOTIMPL; }
    STDMETHODIMP TrackProperties(const GUID**, ULONG, const GUID**, ULONG,
        ITfReadOnlyProperty**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumProperties(IEnumTfProperties**) override { return E_NOTIMPL; }
    STDMETHODIMP GetDocumentMgr(ITfDocumentMgr**) override { return E_NOTIMPL; }
    STDMETHODIMP CreateRangeBackup(TfEditCookie, ITfRange*, ITfRangeBackup**) override { return E_NOTIMPL; }
};

class TestComposition final : public ITfComposition
{
public:
    ULONG references = 1;
    STDMETHODIMP QueryInterface(REFIID iid, void** output) override
    {
        *output = nullptr;
        if (iid != IID_IUnknown && iid != IID_ITfComposition)
            return E_NOINTERFACE;
        *output = static_cast<ITfComposition*>(this);
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
    STDMETHODIMP_(ULONG) Release() override { return --references; }
    STDMETHODIMP GetRange(ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftStart(TfEditCookie, ITfRange*) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEnd(TfEditCookie, ITfRange*) override { return E_NOTIMPL; }
    STDMETHODIMP EndComposition(TfEditCookie) override { return E_NOTIMPL; }
};

struct KeyKeyTextServiceTestAccess
{
    static KeyKeyTextService* Create()
    {
        auto service = new KeyKeyTextService();
        service->m_isActive = TRUE;
        return service;
    }
    static void Destroy(KeyKeyTextService* service)
    {
        if (service->m_composition) {
            service->m_composition->Release();
            service->m_composition = nullptr;
        }
        service->m_reloadCancellationPending = false;
        service->m_reloadCancellationFailed = false;
        service->SetFocusedContext(nullptr);
        service->m_isActive = FALSE;
        service->Release();
    }
    static void Focus(KeyKeyTextService* service, ITfContext* context)
    { service->SetFocusedContext(context); }
    static bool FocusIs(KeyKeyTextService* service, ITfContext* context)
    { return service->m_focusedContext == context; }
    static void AttachComposition(KeyKeyTextService* service, ITfComposition* composition)
    { composition->AddRef(); service->m_composition = composition; }
    static bool HasComposition(KeyKeyTextService* service)
    { return service->m_composition != nullptr; }
    static unsigned int BeginPending(KeyKeyTextService* service)
    {
        ++service->m_reloadCancellationGeneration;
        service->m_reloadCancellationPending = true;
        return service->m_reloadCancellationGeneration;
    }
    static bool Pending(KeyKeyTextService* service)
    { return service->m_reloadCancellationPending; }
    static bool Failed(KeyKeyTextService* service)
    { return service->m_reloadCancellationFailed; }
    static HRESULT Cancel(KeyKeyTextService* service, ITfContext* context, bool reload)
    { return service->RequestCompositionCancellation(context, reload); }
    static void CompleteOldRequest(KeyKeyTextService* service, ITfContext* context,
        ITfComposition* composition, unsigned int generation)
    { service->OnReloadCancellationFinished(context, composition, generation, E_FAIL); }
};

int main()
{
    unsigned int regressions = 0;
    for (HRESULT requestResult : { E_FAIL, S_OK }) {
        RefusingContext previous;
        previous.requestResult = requestResult;
        RefusingContext next;
        TestComposition composition;
        auto service = KeyKeyTextServiceTestAccess::Create();
        KeyKeyTextServiceTestAccess::Focus(service, &previous);
        KeyKeyTextServiceTestAccess::AttachComposition(service, &composition);
        KeyKeyTextServiceTestAccess::Focus(service, &next);
        const bool retained = KeyKeyTextServiceTestAccess::HasComposition(service);
        const bool boundToNext = KeyKeyTextServiceTestAccess::FocusIs(service, &next);
        std::printf("case=focus_cancel_refused request=0x%08lX old_requests=%u "
            "new_requests=%u bound_to_new=%d retained_old_composition=%d\n",
            requestResult, previous.requests, next.requests, boundToNext, retained);
        // Once the service binds to another context, it must not reuse the old composition.
        if (retained || !boundToNext || previous.requests != 1 || next.requests != 0)
            ++regressions;
        KeyKeyTextServiceTestAccess::Destroy(service);
        if (previous.references != 1 || next.references != 1 || composition.references != 1)
            return 2;
    }
    {
        RefusingContext previous;
        RefusingContext next;
        TestComposition composition;
        auto service = KeyKeyTextServiceTestAccess::Create();
        KeyKeyTextServiceTestAccess::Focus(service, &previous);
        const auto generation = KeyKeyTextServiceTestAccess::BeginPending(service);
        KeyKeyTextServiceTestAccess::Focus(service, &next);
        const bool pending = KeyKeyTextServiceTestAccess::Pending(service);
        KeyKeyTextServiceTestAccess::CompleteOldRequest(service, &previous,
            &composition, generation);
        const bool failed = KeyKeyTextServiceTestAccess::Failed(service);
        std::printf("case=focus_old_reload_callback pending_after_focus=%d "
            "failed_after_old_callback=%d\n", pending, failed);
        // Pending work and callbacks from the previous context must not poison the new one.
        if (pending || failed)
            ++regressions;
        KeyKeyTextServiceTestAccess::Destroy(service);
        if (previous.references != 1 || next.references != 1 || composition.references != 1)
            return 2;
    }
    {
        RefusingContext context;
        TestComposition composition;
        auto service = KeyKeyTextServiceTestAccess::Create();
        KeyKeyTextServiceTestAccess::Focus(service, &context);
        KeyKeyTextServiceTestAccess::AttachComposition(service, &composition);
        const bool retryRetained = FAILED(KeyKeyTextServiceTestAccess::Cancel(service,
            &context, false)) && KeyKeyTextServiceTestAccess::HasComposition(service);
        std::printf("case=same_context_refusal_keeps_retry passed=%d\n", retryRetained);
        if (!retryRetained)
            ++regressions;
        KeyKeyTextServiceTestAccess::Destroy(service);
        if (context.references != 1 || composition.references != 1)
            return 2;
    }
    for (bool changeFocus : { false, true }) {
        RefusingContext previous;
        previous.queueCancellation = true;
        RefusingContext next;
        TestComposition composition;
        auto service = KeyKeyTextServiceTestAccess::Create();
        KeyKeyTextServiceTestAccess::Focus(service, &previous);
        KeyKeyTextServiceTestAccess::AttachComposition(service, &composition);
        const bool queued = KeyKeyTextServiceTestAccess::Cancel(service,
            &previous, true) == TF_S_ASYNC && KeyKeyTextServiceTestAccess::Pending(service) &&
            !KeyKeyTextServiceTestAccess::HasComposition(service);
        if (changeFocus) {
            KeyKeyTextServiceTestAccess::Focus(service, &next);
            KeyKeyTextServiceTestAccess::BeginPending(service);
        }
        const HRESULT completed = previous.CompletePending();
        const bool passed = queued && completed == E_NOTIMPL &&
            KeyKeyTextServiceTestAccess::Pending(service) == changeFocus &&
            KeyKeyTextServiceTestAccess::Failed(service) == !changeFocus &&
            KeyKeyTextServiceTestAccess::HasComposition(service) == !changeFocus;
        std::printf("case=async_cancel_failure focus_changed=%d passed=%d\n", changeFocus, passed);
        if (!passed)
            ++regressions;
        KeyKeyTextServiceTestAccess::Destroy(service);
        if (previous.references != 1 || next.references != 1 || composition.references != 1)
            return 2;
    }
    {
        RefusingContext previous;
        previous.queueCancellation = true;
        RefusingContext next;
        TestComposition composition;
        auto service = KeyKeyTextServiceTestAccess::Create();
        KeyKeyTextServiceTestAccess::Focus(service, &previous);
        KeyKeyTextServiceTestAccess::AttachComposition(service, &composition);
        const bool queued = KeyKeyTextServiceTestAccess::Cancel(service,
            &previous, true) == TF_S_ASYNC;
        KeyKeyTextServiceTestAccess::Focus(service, &next);
        KeyKeyTextServiceTestAccess::Focus(service, &previous);
        const bool passed = queued && previous.CompletePending() == E_NOTIMPL &&
            !KeyKeyTextServiceTestAccess::Pending(service) &&
            !KeyKeyTextServiceTestAccess::Failed(service) &&
            !KeyKeyTextServiceTestAccess::HasComposition(service);
        std::printf("case=async_old_callback_after_context_roundtrip passed=%d\n", passed);
        if (!passed)
            ++regressions;
        KeyKeyTextServiceTestAccess::Destroy(service);
        if (previous.references != 1 || next.references != 1 || composition.references != 1)
            return 2;
    }
    std::printf("regressions=%u\n", regressions);
    return regressions ? 1 : 0;
}
