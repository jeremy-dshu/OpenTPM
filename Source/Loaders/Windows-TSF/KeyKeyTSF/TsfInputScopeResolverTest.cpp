#include "TsfInputScopeResolver.h"
#include <initializer_list>

namespace
{
    const TfEditCookie kReadCookie = 27;

    class FakeInputScope final : public ITfInputScope
    {
    public:
        ULONG references = 1;
        InputScope scopes[2] = { IS_DEFAULT, IS_PASSWORD };
        UINT count = 2;
        HRESULT result = S_OK;
        HRESULT interfaceResult = S_OK;

        STDMETHODIMP QueryInterface(REFIID iid, void** output) override
        {
            *output = nullptr;
            if (iid != IID_IUnknown && iid != IID_ITfInputScope)
                return E_NOINTERFACE;
            if (FAILED(interfaceResult))
                return interfaceResult;
            *output = static_cast<ITfInputScope*>(this);
            AddRef();
            return S_OK;
        }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override { return --references; }
        STDMETHODIMP GetInputScopes(InputScope** output, UINT* length) override
        {
            *output = nullptr;
            *length = 0;
            if (FAILED(result))
                return result;
            *output = static_cast<InputScope*>(CoTaskMemAlloc(sizeof(scopes)));
            if (!*output)
                return E_OUTOFMEMORY;
            (*output)[0] = scopes[0];
            (*output)[1] = scopes[1];
            *length = count;
            return result;
        }
        STDMETHODIMP GetPhrase(BSTR**, UINT*) override { return E_NOTIMPL; }
        STDMETHODIMP GetRegularExpression(BSTR*) override { return E_NOTIMPL; }
        STDMETHODIMP GetSRGS(BSTR*) override { return E_NOTIMPL; }
        STDMETHODIMP GetXML(BSTR*) override { return E_NOTIMPL; }
    };

    class FakeRange final : public ITfRange
    {
    public:
        ULONG references = 1;
        HRESULT emptyResult = S_OK;
        BOOL empty = TRUE;
        HRESULT equalityResult = E_NOTIMPL;
        BOOL equalStart = TRUE;
        UINT emptyReads = 0;
        UINT textReads = 0;
        STDMETHODIMP QueryInterface(REFIID, void** output) override
        {
            *output = nullptr;
            return E_NOINTERFACE;
        }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override { return --references; }
        STDMETHODIMP GetText(TfEditCookie, DWORD, WCHAR*, ULONG, ULONG*) override
        { ++textReads; return E_NOTIMPL; }
        STDMETHODIMP SetText(TfEditCookie, DWORD, const WCHAR*, LONG) override { return E_NOTIMPL; }
        STDMETHODIMP GetFormattedText(TfEditCookie, IDataObject**) override { return E_NOTIMPL; }
        STDMETHODIMP GetEmbedded(TfEditCookie, REFGUID, REFIID, IUnknown**) override { return E_NOTIMPL; }
        STDMETHODIMP InsertEmbedded(TfEditCookie, DWORD, IDataObject*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftStart(TfEditCookie, LONG, LONG*, const TF_HALTCOND*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftEnd(TfEditCookie, LONG, LONG*, const TF_HALTCOND*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftStartToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftEndToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftStartRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftEndRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP IsEmpty(TfEditCookie cookie, BOOL* output) override
        {
            ++emptyReads;
            if (cookie != kReadCookie)
                return TF_E_NOLOCK;
            *output = empty;
            return emptyResult;
        }
        STDMETHODIMP Collapse(TfEditCookie, TfAnchor) override { return E_NOTIMPL; }
        STDMETHODIMP IsEqualStart(TfEditCookie, ITfRange*, TfAnchor, BOOL* output) override
        { *output = equalStart; return equalityResult; }
        STDMETHODIMP IsEqualEnd(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP CompareStart(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
        STDMETHODIMP CompareEnd(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
        STDMETHODIMP AdjustForInsert(TfEditCookie, ULONG, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP GetGravity(TfGravity*, TfGravity*) override { return E_NOTIMPL; }
        STDMETHODIMP SetGravity(TfEditCookie, TfGravity, TfGravity) override { return E_NOTIMPL; }
        STDMETHODIMP Clone(ITfRange**) override { return E_NOTIMPL; }
        STDMETHODIMP GetContext(ITfContext**) override { return E_NOTIMPL; }
    };

    class FakeProperty final : public ITfReadOnlyProperty
    {
    public:
        ULONG references = 1;
        FakeInputScope inputScope;
        FakeRange* expectedRange = nullptr;
        HRESULT result = S_OK;
        VARTYPE type = VT_UNKNOWN;
        UINT reads = 0;

        STDMETHODIMP QueryInterface(REFIID, void** output) override
        {
            *output = nullptr;
            return E_NOINTERFACE;
        }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override { return --references; }
        STDMETHODIMP GetType(GUID*) override { return E_NOTIMPL; }
        STDMETHODIMP EnumRanges(TfEditCookie, IEnumTfRanges**, ITfRange*) override { return E_NOTIMPL; }
        STDMETHODIMP GetContext(ITfContext**) override { return E_NOTIMPL; }
        STDMETHODIMP GetValue(TfEditCookie cookie, ITfRange* range, VARIANT* output) override
        {
            ++reads;
            VariantInit(output);
            if (cookie != kReadCookie || range != expectedRange)
                return E_INVALIDARG;
            if (FAILED(result))
                return result;
            output->vt = type;
            if (type == VT_UNKNOWN) {
                output->punkVal = &inputScope;
                inputScope.AddRef();
            }
            return result;
        }
    };

    class FakeCompartment final : public ITfCompartment
    {
    public:
        ULONG references = 1;
        HRESULT getResult = S_OK;
        HRESULT valueResult = S_OK;
        VARTYPE type = VT_I4;
        LONG value = 0;
        UINT reads = 0;
        UINT writes = 0;

        STDMETHODIMP QueryInterface(REFIID, void** output) override
        { *output = nullptr; return E_NOINTERFACE; }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override { return --references; }
        STDMETHODIMP SetValue(TfClientId, const VARIANT*) override
        { ++writes; return E_NOTIMPL; }
        STDMETHODIMP GetValue(VARIANT* output) override
        {
            ++reads;
            VariantInit(output);
            if (FAILED(valueResult))
                return valueResult;
            output->vt = type;
            if (type == VT_I4)
                output->lVal = value;
            else if (type == VT_BOOL)
                output->boolVal = VARIANT_TRUE;
            return valueResult;
        }
    };

    class FakeContext : public ITfContext, public ITfCompartmentMgr
    {
    public:
        FakeContext() { property.expectedRange = &range; }
        ULONG references = 1;
        FakeRange range;
        FakeProperty property;
        HRESULT propertyResult = S_OK;
        HRESULT selectionResult = S_OK;
        HRESULT requestResult = S_OK;
        HRESULT refusedSessionResult = TF_E_SYNCHRONOUS;
        bool executeSession = true;
        bool hasSelection = true;
        DWORD requestedFlags = 0;
        UINT requests = 0;
        UINT directScopeQueries = 0;
        HRESULT compartmentManagerResult = S_OK;
        UINT compartmentManagerQueries = 0;
        UINT compartmentClears = 0;
        FakeCompartment keyboardDisabled;
        FakeCompartment emptyContext;

        STDMETHODIMP QueryInterface(REFIID iid, void** output) override
        {
            *output = nullptr;
            if (iid == IID_ITfInputScope)
                ++directScopeQueries;
            if (iid == IID_ITfCompartmentMgr) {
                ++compartmentManagerQueries;
                if (compartmentManagerResult == S_OK) {
                    *output = static_cast<ITfCompartmentMgr*>(this);
                    AddRef();
                }
                return compartmentManagerResult;
            }
            if (iid != IID_IUnknown && iid != IID_ITfContext)
                return E_NOINTERFACE;
            *output = static_cast<ITfContext*>(this);
            AddRef();
            return S_OK;
        }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override { return --references; }
        STDMETHODIMP RequestEditSession(TfClientId, ITfEditSession* session,
            DWORD flags, HRESULT* output) override
        {
            ++requests;
            requestedFlags = flags;
            *output = executeSession && requestResult == S_OK
                ? session->DoEditSession(kReadCookie) : refusedSessionResult;
            return requestResult;
        }
        STDMETHODIMP GetSelection(TfEditCookie cookie, ULONG index, ULONG count,
            TF_SELECTION* output, ULONG* fetched) override
        {
            *fetched = 0;
            *output = {};
            if (FAILED(selectionResult))
                return selectionResult;
            if (cookie != kReadCookie || index != TF_DEFAULT_SELECTION || count != 1)
                return E_INVALIDARG;
            if (hasSelection) {
                output->range = &range;
                range.AddRef();
                *fetched = 1;
            }
            return S_OK;
        }
        STDMETHODIMP GetAppProperty(REFGUID guid, ITfReadOnlyProperty** output) override
        {
            *output = nullptr;
            if (guid != GUID_PROP_INPUTSCOPE)
                return E_INVALIDARG;
            if (propertyResult == S_OK) {
                *output = &property;
                property.AddRef();
            }
            return propertyResult;
        }
        STDMETHODIMP InWriteSession(TfClientId, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP SetSelection(TfEditCookie, ULONG, const TF_SELECTION*) override { return E_NOTIMPL; }
        STDMETHODIMP GetStart(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
        STDMETHODIMP GetEnd(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
        STDMETHODIMP GetActiveView(ITfContextView**) override { return E_NOTIMPL; }
        STDMETHODIMP EnumViews(IEnumTfContextViews**) override { return E_NOTIMPL; }
        STDMETHODIMP GetStatus(TF_STATUS*) override { return E_NOTIMPL; }
        STDMETHODIMP GetProperty(REFGUID, ITfProperty**) override { return E_NOTIMPL; }
        STDMETHODIMP TrackProperties(const GUID**, ULONG, const GUID**, ULONG,
            ITfReadOnlyProperty**) override { return E_NOTIMPL; }
        STDMETHODIMP EnumProperties(IEnumTfProperties**) override { return E_NOTIMPL; }
        STDMETHODIMP GetDocumentMgr(ITfDocumentMgr**) override { return E_NOTIMPL; }
        STDMETHODIMP CreateRangeBackup(TfEditCookie, ITfRange*, ITfRangeBackup**) override { return E_NOTIMPL; }
        STDMETHODIMP GetCompartment(REFGUID guid, ITfCompartment** output) override
        {
            *output = nullptr;
            FakeCompartment* compartment = guid == GUID_COMPARTMENT_KEYBOARD_DISABLED
                ? &keyboardDisabled : guid == GUID_COMPARTMENT_EMPTYCONTEXT
                ? &emptyContext : nullptr;
            if (!compartment)
                return E_INVALIDARG;
            if (compartment->getResult == S_OK) {
                *output = compartment;
                compartment->AddRef();
            }
            return compartment->getResult;
        }
        STDMETHODIMP ClearCompartment(TfClientId, REFGUID) override
        { ++compartmentClears; return E_NOTIMPL; }
        STDMETHODIMP EnumCompartments(IEnumGUID**) override { return E_NOTIMPL; }
    };
}

int wmain()
{
    using KeyKeyTSF::InputScopePolicy;
    using KeyKeyTSF::InputScopeReadDiagnostics;
    using KeyKeyTSF::InputScopeReadStage;
    using KeyKeyTSF::ReadInputScopePolicy;
    using KeyKeyTSF::ReadInputScopePolicyInEditSession;

    FakeContext context;
    if (ReadInputScopePolicy(&context, 1) != InputScopePolicy::Secure ||
        context.requestedFlags != (TF_ES_SYNC | TF_ES_READ) ||
        context.property.reads != 1)
        return 1;

    context.property.inputScope.scopes[1] = IS_DIGITS;
    if (ReadInputScopePolicy(&context, 1) != InputScopePolicy::NumericDirect)
        return 2;

    InputScopePolicy policy = InputScopePolicy::Normal;
    const UINT requests = context.requests;
    if (FAILED(ReadInputScopePolicyInEditSession(&context, kReadCookie, &policy)) ||
        policy != InputScopePolicy::NumericDirect || context.requests != requests)
        return 3;

    context.executeSession = false;
    if (ReadInputScopePolicy(&context, 1, InputScopePolicy::Secure) != InputScopePolicy::Secure)
        return 4;
    context.requestResult = TF_E_LOCKED;
    if (ReadInputScopePolicy(&context, 1, InputScopePolicy::Secure) != InputScopePolicy::Secure)
        return 5;
    context.requestResult = S_OK;
    context.refusedSessionResult = S_OK;
    if (ReadInputScopePolicy(&context, 1, InputScopePolicy::Secure) != InputScopePolicy::Secure)
        return 6;

    context.executeSession = true;
    context.propertyResult = S_FALSE;
    if (ReadInputScopePolicy(&context, 1, InputScopePolicy::Secure) != InputScopePolicy::Secure ||
        ReadInputScopePolicy(&context, 1) != InputScopePolicy::Normal)
        return 7;
    context.propertyResult = E_NOTIMPL;
    if (ReadInputScopePolicy(&context, 1, InputScopePolicy::Secure) != InputScopePolicy::Secure ||
        ReadInputScopePolicy(&context, 1) != InputScopePolicy::Normal)
        return 8;
    context.propertyResult = S_OK;
    context.property.type = VT_EMPTY;
    if (ReadInputScopePolicy(&context, 1, InputScopePolicy::Secure) != InputScopePolicy::Secure ||
        ReadInputScopePolicy(&context, 1) != InputScopePolicy::Normal)
        return 9;

    context.property.type = VT_UNKNOWN;
    context.hasSelection = false;
    if (ReadInputScopePolicy(&context, 1, InputScopePolicy::Secure) != InputScopePolicy::Secure)
        return 10;
    context.hasSelection = true;
    context.selectionResult = TF_E_NOLOCK;
    if (ReadInputScopePolicy(&context, 1, InputScopePolicy::Secure) != InputScopePolicy::Secure)
        return 11;
    context.selectionResult = S_OK;
    context.property.result = E_FAIL;
    if (ReadInputScopePolicy(&context, 1, InputScopePolicy::Secure) != InputScopePolicy::Secure)
        return 12;
    context.property.result = S_OK;
    context.property.inputScope.result = E_FAIL;
    if (ReadInputScopePolicy(&context, 1, InputScopePolicy::Secure) != InputScopePolicy::Secure)
        return 13;

    context.property.inputScope.result = S_OK;
    context.property.type = VT_I4;
    if (ReadInputScopePolicy(&context, 1, InputScopePolicy::Secure) != InputScopePolicy::Secure)
        return 16;
    context.property.type = VT_UNKNOWN;
    context.propertyResult = E_FAIL;
    if (ReadInputScopePolicy(&context, 1, InputScopePolicy::Secure) != InputScopePolicy::Secure)
        return 17;

    if (context.references != 1 || context.range.references != 1 ||
        context.property.references != 1 || context.property.inputScope.references != 1)
        return 14;
    if (ReadInputScopePolicy(nullptr, 1, InputScopePolicy::Secure) != InputScopePolicy::Secure ||
        ReadInputScopePolicyInEditSession(nullptr, kReadCookie, &policy) != E_INVALIDARG)
        return 15;

    FakeContext freshContext;
    freshContext.executeSession = false;
    if (ReadInputScopePolicy(&freshContext, 1, InputScopePolicy::Secure) !=
            InputScopePolicy::Secure || freshContext.property.reads != 0)
        return 18;
    freshContext.propertyResult = S_FALSE;
    const UINT refusedRequests = freshContext.requests;
    if (ReadInputScopePolicy(&freshContext, 1, InputScopePolicy::Secure) !=
            InputScopePolicy::Secure || freshContext.requests != refusedRequests ||
            freshContext.property.references != 1 || freshContext.references != 1)
        return 19;

    FakeContext changingContext;
    changingContext.property.inputScope.scopes[1] = IS_DEFAULT;
    if (ReadInputScopePolicy(&changingContext, 1, InputScopePolicy::Secure) !=
            InputScopePolicy::Normal)
        return 20;
    changingContext.executeSession = false;
    changingContext.property.inputScope.scopes[1] = IS_PASSWORD;
    if (ReadInputScopePolicy(&changingContext, 1, InputScopePolicy::Secure) !=
            InputScopePolicy::Secure)
        return 21;
    changingContext.executeSession = true;
    changingContext.property.inputScope.scopes[1] = IS_DEFAULT;
    if (ReadInputScopePolicy(&changingContext, 1, InputScopePolicy::Secure) !=
            InputScopePolicy::Normal || changingContext.references != 1 ||
            changingContext.property.references != 1 ||
            changingContext.range.references != 1 ||
            changingContext.property.inputScope.references != 1)
        return 22;

    FakeContext diagnosticContext;
    InputScopeReadDiagnostics diagnostics;
    if (ReadInputScopePolicy(&diagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Complete ||
        diagnostics.propertyResult != S_OK || diagnostics.requestResult != S_OK ||
        diagnostics.editResult != S_OK || diagnostics.readResult != S_OK ||
        !diagnostics.readSucceeded || diagnostics.valueType != VT_UNKNOWN)
        return 23;
    diagnosticContext.property.inputScope.scopes[1] = IS_DIGITS;
    if (ReadInputScopePolicy(&diagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::NumericDirect ||
        !diagnostics.readSucceeded)
        return 24;
    diagnosticContext.property.inputScope.scopes[1] = IS_DEFAULT;
    if (ReadInputScopePolicy(&diagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Normal ||
        diagnostics.stage != InputScopeReadStage::Complete)
        return 25;

    diagnosticContext.executeSession = false;
    if (ReadInputScopePolicy(&diagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Property ||
        diagnostics.propertyResult != S_OK || diagnostics.requestResult != S_OK ||
        diagnostics.editResult != TF_E_SYNCHRONOUS ||
        diagnostics.readResult != E_PENDING || diagnostics.readSucceeded)
        return 26;
    diagnosticContext.requestResult = TF_E_LOCKED;
    diagnosticContext.refusedSessionResult = E_FAIL;
    if (ReadInputScopePolicy(&diagnosticContext, 1, InputScopePolicy::NumericDirect,
            &diagnostics) != InputScopePolicy::NumericDirect ||
        diagnostics.requestResult != TF_E_LOCKED || diagnostics.editResult != E_FAIL ||
        diagnostics.readResult != E_PENDING || diagnostics.readSucceeded)
        return 27;
    diagnosticContext.requestResult = S_OK;
    diagnosticContext.executeSession = true;
    diagnosticContext.propertyResult = E_ACCESSDENIED;
    if (ReadInputScopePolicy(&diagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Property ||
        diagnostics.propertyResult != E_ACCESSDENIED ||
        diagnostics.requestResult != E_PENDING || diagnostics.editResult != E_PENDING ||
        diagnostics.readResult != E_ACCESSDENIED || diagnostics.readSucceeded)
        return 28;
    diagnosticContext.propertyResult = E_NOTIMPL;
    if (ReadInputScopePolicy(&diagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Property ||
        diagnostics.propertyResult != E_NOTIMPL ||
        diagnostics.requestResult != E_PENDING || diagnostics.editResult != E_PENDING ||
        diagnostics.readResult != E_NOTIMPL || diagnostics.readSucceeded)
        return 29;

    diagnosticContext.propertyResult = S_OK;
    diagnosticContext.selectionResult = TF_E_NOLOCK;
    if (ReadInputScopePolicy(&diagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Selection ||
        diagnostics.editResult != TF_E_NOLOCK || diagnostics.readResult != TF_E_NOLOCK ||
        diagnostics.readSucceeded)
        return 30;
    diagnosticContext.selectionResult = S_OK;
    diagnosticContext.hasSelection = false;
    if (ReadInputScopePolicy(&diagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Selection ||
        diagnostics.readResult != E_FAIL || diagnostics.readSucceeded)
        return 31;
    diagnosticContext.hasSelection = true;
    diagnosticContext.property.result = E_ACCESSDENIED;
    if (ReadInputScopePolicy(&diagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Value ||
        diagnostics.editResult != E_ACCESSDENIED ||
        diagnostics.readResult != E_ACCESSDENIED || diagnostics.readSucceeded)
        return 32;
    diagnosticContext.property.result = S_OK;
    diagnosticContext.property.type = VT_I4;
    if (ReadInputScopePolicy(&diagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Value || diagnostics.valueType != VT_I4 ||
        diagnostics.readResult != E_FAIL || diagnostics.readSucceeded)
        return 33;
    diagnosticContext.property.type = VT_UNKNOWN;
    diagnosticContext.property.inputScope.interfaceResult = E_NOINTERFACE;
    if (ReadInputScopePolicy(&diagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Interface ||
        diagnostics.readResult != E_NOINTERFACE || diagnostics.readSucceeded)
        return 34;
    diagnosticContext.property.inputScope.interfaceResult = S_OK;
    diagnosticContext.property.inputScope.result = E_FAIL;
    if (ReadInputScopePolicy(&diagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Scopes ||
        diagnostics.readResult != E_FAIL || diagnostics.readSucceeded)
        return 35;

    diagnosticContext.property.inputScope.result = S_OK;
    diagnosticContext.property.type = VT_EMPTY;
    policy = InputScopePolicy::Secure;
    if (SUCCEEDED(ReadInputScopePolicyInEditSession(&diagnosticContext, kReadCookie,
            &policy, &diagnostics)) || policy != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Value ||
        diagnostics.requestResult != E_PENDING || diagnostics.editResult != E_PENDING ||
        diagnostics.valueType != VT_EMPTY || diagnostics.readSucceeded)
        return 36;
    if (ReadInputScopePolicy(nullptr, 1, InputScopePolicy::Secure, &diagnostics) !=
            InputScopePolicy::Secure || diagnostics.stage != InputScopeReadStage::None ||
        diagnostics.readResult != E_INVALIDARG || diagnostics.readSucceeded ||
        ReadInputScopePolicyInEditSession(nullptr, kReadCookie, &policy, &diagnostics) !=
            E_INVALIDARG || diagnostics.stage != InputScopeReadStage::None ||
        diagnostics.readResult != E_INVALIDARG || diagnostics.readSucceeded)
        return 37;
    if (diagnosticContext.references != 1 || diagnosticContext.range.references != 1 ||
        diagnosticContext.property.references != 1 ||
        diagnosticContext.property.inputScope.references != 1 ||
        diagnosticContext.directScopeQueries != 0 || context.directScopeQueries != 0 ||
        freshContext.directScopeQueries != 0 || changingContext.directScopeQueries != 0)
        return 38;
    // Reproduce the real host's E_FAIL without letting diagnostic probes alter it.
    FakeContext failedValueContext;
    failedValueContext.property.result = E_FAIL;
    failedValueContext.emptyContext.value = 1;
    if (ReadInputScopePolicy(&failedValueContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Value ||
        diagnostics.requestResult != S_OK || diagnostics.editResult != E_FAIL ||
        diagnostics.readResult != E_FAIL || diagnostics.readSucceeded ||
        diagnostics.valueType != VT_EMPTY ||
        diagnostics.selectionEmptyResult != S_OK || diagnostics.selectionIsEmpty != 1 ||
        diagnostics.compartmentManagerResult != S_OK ||
        diagnostics.keyboardDisabled.getResult != S_OK ||
        diagnostics.keyboardDisabled.valueResult != S_OK ||
        diagnostics.keyboardDisabled.valueType != VT_I4 ||
        diagnostics.keyboardDisabled.state != 0 || diagnostics.emptyContext.state != 1)
        return 39;

    failedValueContext.range.empty = FALSE;
    failedValueContext.keyboardDisabled.value = -7;
    failedValueContext.emptyContext.value = 0;
    if (ReadInputScopePolicy(&failedValueContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.selectionIsEmpty != 0 || diagnostics.keyboardDisabled.state != 1 ||
        diagnostics.emptyContext.state != 0)
        return 40;

    failedValueContext.range.emptyResult = TF_E_NOLOCK;
    failedValueContext.keyboardDisabled.valueResult = S_FALSE;
    failedValueContext.keyboardDisabled.type = VT_EMPTY;
    failedValueContext.emptyContext.type = VT_BOOL;
    if (ReadInputScopePolicy(&failedValueContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.readResult != E_FAIL ||
        diagnostics.selectionEmptyResult != TF_E_NOLOCK || diagnostics.selectionIsEmpty != -1 ||
        diagnostics.keyboardDisabled.valueResult != S_FALSE ||
        diagnostics.keyboardDisabled.valueType != VT_EMPTY || diagnostics.keyboardDisabled.state != -1 ||
        diagnostics.emptyContext.valueResult != S_OK ||
        diagnostics.emptyContext.valueType != VT_BOOL || diagnostics.emptyContext.state != -1)
        return 41;

    failedValueContext.keyboardDisabled.valueResult = E_ACCESSDENIED;
    failedValueContext.emptyContext.getResult = E_FAIL;
    if (ReadInputScopePolicy(&failedValueContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.keyboardDisabled.valueResult != E_ACCESSDENIED ||
        diagnostics.keyboardDisabled.state != -1 ||
        diagnostics.emptyContext.getResult != E_FAIL ||
        diagnostics.emptyContext.valueResult != E_PENDING || diagnostics.emptyContext.state != -1)
        return 42;

    failedValueContext.compartmentManagerResult = E_NOINTERFACE;
    if (ReadInputScopePolicy(&failedValueContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.compartmentManagerResult != E_NOINTERFACE ||
        diagnostics.keyboardDisabled.getResult != E_PENDING ||
        diagnostics.emptyContext.getResult != E_PENDING ||
        diagnostics.keyboardDisabled.state != -1 || diagnostics.emptyContext.state != -1)
        return 43;

    const UINT emptyReads = failedValueContext.range.emptyReads;
    const UINT managerQueries = failedValueContext.compartmentManagerQueries;
    failedValueContext.hasSelection = false;
    if (ReadInputScopePolicy(&failedValueContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Selection ||
        diagnostics.selectionEmptyResult != E_PENDING ||
        failedValueContext.range.emptyReads != emptyReads ||
        failedValueContext.compartmentManagerQueries != managerQueries)
        return 44;

    FakeContext normalDiagnosticContext;
    normalDiagnosticContext.property.inputScope.scopes[1] = IS_DEFAULT;
    normalDiagnosticContext.range.emptyResult = E_FAIL;
    normalDiagnosticContext.compartmentManagerResult = E_NOINTERFACE;
    if (ReadInputScopePolicy(&normalDiagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Normal || !diagnostics.readSucceeded ||
        diagnostics.selectionIsEmpty != -1 || diagnostics.keyboardDisabled.state != -1)
        return 45;

    // S_FALSE does not prove Normal when a protected policy is already known.
    normalDiagnosticContext.property.result = S_FALSE;
    normalDiagnosticContext.property.type = VT_EMPTY;
    if (ReadInputScopePolicy(&normalDiagnosticContext, 1, InputScopePolicy::Secure,
            &diagnostics) != InputScopePolicy::Secure ||
        diagnostics.stage != InputScopeReadStage::Value || diagnostics.readSucceeded ||
        diagnostics.valueType != VT_EMPTY || diagnostics.readResult != E_FAIL)
        return 46;

    FakeContext noDiagnosticContext;
    noDiagnosticContext.property.result = E_FAIL;
    if (ReadInputScopePolicy(&noDiagnosticContext, 1, InputScopePolicy::Secure) !=
            InputScopePolicy::Secure ||
        ReadInputScopePolicyInEditSession(&noDiagnosticContext, kReadCookie, &policy) != E_FAIL ||
        noDiagnosticContext.range.emptyReads != 0 ||
        noDiagnosticContext.compartmentManagerQueries != 0)
        return 47;

    FakeContext* checkedContexts[] = { &failedValueContext, &normalDiagnosticContext,
        &noDiagnosticContext, &diagnosticContext };
    for (FakeContext* checked : checkedContexts) {
        if (checked->references != 1 || checked->range.references != 1 ||
            checked->property.references != 1 || checked->property.inputScope.references != 1 ||
            checked->keyboardDisabled.references != 1 || checked->emptyContext.references != 1 ||
            checked->range.textReads != 0 || checked->keyboardDisabled.writes != 0 ||
            checked->emptyContext.writes != 0 || checked->compartmentClears != 0)
            return 48;
    }
    // S_FALSE can mean an ambiguous/mixed range. It must not clear a known
    // protected policy, while a new context's Normal fallback stays compatible.
    FakeContext mixedContext;
    mixedContext.property.result = S_FALSE;
    mixedContext.property.type = VT_EMPTY;
    for (auto fallback : { InputScopePolicy::Normal, InputScopePolicy::NumericDirect,
            InputScopePolicy::Secure }) {
        policy = fallback;
        if (ReadInputScopePolicy(&mixedContext, 1, fallback) != fallback ||
            ReadInputScopePolicyInEditSession(&mixedContext, kReadCookie, &policy) != E_FAIL ||
            policy != fallback || mixedContext.references != 1 ||
            mixedContext.property.references != 1 || mixedContext.range.references != 1)
            return 49;
    }
    return 0;
}
