#pragma once

#include "TsfInputScopePolicy.h"

#include <msctf.h>
#include <new>
#include <oleauto.h>

namespace KeyKeyTSF
{
    enum class InputScopeReadStage
    {
        None,
        Property,
        Selection,
        Value,
        Interface,
        Scopes,
        Complete,
    };

    struct InputScopeCompartmentDiagnostics
    {
        HRESULT getResult = E_PENDING;
        HRESULT valueResult = E_PENDING;
        VARTYPE valueType = VT_EMPTY;
        int state = -1; // Unknown, false (0), or true (1); never a raw value.
    };

    // Status only: no scope values, document text, ranges, keys, or pointers.
    struct InputScopeReadDiagnostics
    {
        InputScopeReadStage stage = InputScopeReadStage::None;
        HRESULT propertyResult = E_PENDING;
        HRESULT requestResult = E_PENDING;
        HRESULT editResult = E_PENDING;
        HRESULT readResult = E_PENDING;
        HRESULT valueResult = E_PENDING;
        bool readSucceeded = false;
        VARTYPE valueType = VT_EMPTY;
        HRESULT selectionResult = E_PENDING;
        ULONG selectionFetched = 0;
        bool selectionRangePresent = false;
        HRESULT selectionEmptyResult = E_PENDING;
        int selectionIsEmpty = -1;
        HRESULT compartmentManagerResult = E_PENDING;
        InputScopeCompartmentDiagnostics keyboardDisabled;
        InputScopeCompartmentDiagnostics emptyContext;
    };

    namespace InputScopeResolverDetail
    {
        inline void ReadCompartmentDiagnostics(ITfCompartmentMgr* manager,
            REFGUID guid, InputScopeCompartmentDiagnostics* diagnostics)
        {
            ITfCompartment* compartment = nullptr;
            diagnostics->getResult = manager->GetCompartment(guid, &compartment);
            if (diagnostics->getResult == S_OK && compartment) {
                VARIANT value;
                VariantInit(&value);
                diagnostics->valueResult = compartment->GetValue(&value);
                if (SUCCEEDED(diagnostics->valueResult))
                    diagnostics->valueType = value.vt;
                if (diagnostics->valueResult == S_OK && value.vt == VT_I4)
                    diagnostics->state = value.lVal != 0 ? 1 : 0;
                VariantClear(&value);
            }
            if (compartment)
                compartment->Release();
        }
    }

    // Call this overload only while an existing edit session owns a read lock.
    inline HRESULT ReadInputScopePolicyInEditSession(ITfContext* context,
        TfEditCookie editCookie, InputScopePolicy* policy,
        InputScopeReadDiagnostics* diagnostics = nullptr)
    {
        if (diagnostics)
            *diagnostics = {};
        const auto finish = [diagnostics](HRESULT result) {
            if (diagnostics) {
                diagnostics->readResult = result;
                diagnostics->readSucceeded = SUCCEEDED(result);
                if (SUCCEEDED(result))
                    diagnostics->stage = InputScopeReadStage::Complete;
            }
            return result;
        };
        if (!context || !policy)
            return finish(E_INVALIDARG);

        ITfReadOnlyProperty* property = nullptr;
        if (diagnostics)
            diagnostics->stage = InputScopeReadStage::Property;
        HRESULT result = context->GetAppProperty(GUID_PROP_INPUTSCOPE, &property);
        if (diagnostics)
            diagnostics->propertyResult = result;
        if (result != S_OK || !property) {
            if (property)
                property->Release();
            return finish(FAILED(result) ? result : E_FAIL);
        }

        TF_SELECTION selection = {};
        ULONG fetched = 0;
        if (diagnostics)
            diagnostics->stage = InputScopeReadStage::Selection;
        result = context->GetSelection(editCookie, TF_DEFAULT_SELECTION, 1,
            &selection, &fetched);
        if (diagnostics) {
            diagnostics->selectionResult = result;
            diagnostics->selectionFetched = fetched;
            diagnostics->selectionRangePresent = selection.range != nullptr;
        }
        if (FAILED(result) || fetched != 1 || !selection.range) {
            if (selection.range)
                selection.range->Release();
            property->Release();
            return finish(FAILED(result) ? result : E_FAIL);
        }

        VARIANT value;
        VariantInit(&value);
        if (diagnostics)
            diagnostics->stage = InputScopeReadStage::Value;
        result = property->GetValue(editCookie, selection.range, &value);
        if (diagnostics)
            diagnostics->valueResult = result;
#if !defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
        if (diagnostics) {
            // Observe only after the scope read; probe failures cannot replace it.
            BOOL empty = FALSE;
            diagnostics->selectionEmptyResult = selection.range->IsEmpty(
                editCookie, &empty);
            if (diagnostics->selectionEmptyResult == S_OK)
                diagnostics->selectionIsEmpty = empty ? 1 : 0;
            ITfCompartmentMgr* manager = nullptr;
            diagnostics->compartmentManagerResult = context->QueryInterface(
                IID_ITfCompartmentMgr, reinterpret_cast<void**>(&manager));
            if (diagnostics->compartmentManagerResult == S_OK && manager) {
                InputScopeResolverDetail::ReadCompartmentDiagnostics(manager,
                    GUID_COMPARTMENT_KEYBOARD_DISABLED, &diagnostics->keyboardDisabled);
                InputScopeResolverDetail::ReadCompartmentDiagnostics(manager,
                    GUID_COMPARTMENT_EMPTYCONTEXT, &diagnostics->emptyContext);
            }
            if (manager)
                manager->Release();
        }
#endif
        selection.range->Release();
        property->Release();
        if (result != S_OK) {
            VariantClear(&value);
            // S_FALSE may mean multiple scope values, not a confirmed Normal.
            return finish(FAILED(result) ? result : E_FAIL);
        }
        if (diagnostics)
            diagnostics->valueType = value.vt;
        if (value.vt == VT_EMPTY) {
            VariantClear(&value);
            *policy = InputScopePolicy::Normal;
            return finish(S_OK);
        }
        if (value.vt != VT_UNKNOWN || !value.punkVal) {
            VariantClear(&value);
            return finish(E_FAIL);
        }

        ITfInputScope* inputScope = nullptr;
        if (diagnostics)
            diagnostics->stage = InputScopeReadStage::Interface;
        result = value.punkVal->QueryInterface(IID_ITfInputScope,
            reinterpret_cast<void**>(&inputScope));
        VariantClear(&value);
        if (FAILED(result) || !inputScope) {
            if (inputScope)
                inputScope->Release();
            return finish(FAILED(result) ? result : E_FAIL);
        }

        InputScope* scopes = nullptr;
        UINT count = 0;
        if (diagnostics)
            diagnostics->stage = InputScopeReadStage::Scopes;
        result = inputScope->GetInputScopes(&scopes, &count);
        inputScope->Release();
        if (SUCCEEDED(result) && (!count || scopes)) {
            *policy = ClassifyInputScopes(scopes, count);
            result = S_OK;
        }
        else if (SUCCEEDED(result))
            result = E_FAIL;
        CoTaskMemFree(scopes);
        return finish(result);
    }

    namespace InputScopeResolverDetail
    {
        class ReadEditSession final : public ITfEditSession
        {
        public:
            ReadEditSession(ITfContext* context,
                const InputScopeReadDiagnostics& diagnostics, bool collectDiagnostics)
                : m_references(1), m_context(context), m_read(false),
                  m_policy(InputScopePolicy::Normal), m_diagnostics(diagnostics),
                  m_collectDiagnostics(collectDiagnostics)
            {
                m_context->AddRef();
            }

            STDMETHODIMP QueryInterface(REFIID iid, void** result) override
            {
                if (!result)
                    return E_INVALIDARG;
                *result = nullptr;
                if (iid != IID_IUnknown && iid != IID_ITfEditSession)
                    return E_NOINTERFACE;
                *result = static_cast<ITfEditSession*>(this);
                AddRef();
                return S_OK;
            }

            STDMETHODIMP_(ULONG) AddRef() override
            {
                return static_cast<ULONG>(InterlockedIncrement(&m_references));
            }

            STDMETHODIMP_(ULONG) Release() override
            {
                const LONG references = InterlockedDecrement(&m_references);
                if (!references)
                    delete this;
                return static_cast<ULONG>(references);
            }

            STDMETHODIMP DoEditSession(TfEditCookie editCookie) override
            {
                const HRESULT result = ReadInputScopePolicyInEditSession(
                    m_context, editCookie, &m_policy,
                    m_collectDiagnostics ? &m_diagnostics : nullptr);
                m_read = SUCCEEDED(result);
                return result;
            }

            bool ReadSucceeded() const { return m_read; }
            InputScopePolicy Policy() const { return m_policy; }
            const InputScopeReadDiagnostics& Diagnostics() const { return m_diagnostics; }

        private:
            ~ReadEditSession() { m_context->Release(); }

            LONG m_references;
            ITfContext* m_context;
            bool m_read;
            InputScopePolicy m_policy;
            InputScopeReadDiagnostics m_diagnostics;
            bool m_collectDiagnostics;
        };
    }

    // Unavailable properties retain the caller's context-bound policy. New
    // contexts pass Normal for compatibility; known protected fields retain it.
    inline InputScopePolicy ReadInputScopePolicy(ITfContext* context,
        TfClientId clientId, InputScopePolicy fallback = InputScopePolicy::Normal,
        InputScopeReadDiagnostics* diagnostics = nullptr)
    {
        InputScopeReadDiagnostics status;
        if (diagnostics)
            *diagnostics = status;
        if (!context) {
            if (diagnostics)
                diagnostics->readResult = E_INVALIDARG;
            return fallback;
        }

        // Obtaining the property needs no document lock. Unsupported hosts need
        // no edit session and keep the context-bound fallback.
        ITfReadOnlyProperty* property = nullptr;
        status.stage = InputScopeReadStage::Property;
        const HRESULT propertyResult = context->GetAppProperty(
            GUID_PROP_INPUTSCOPE, &property);
        status.propertyResult = propertyResult;
        if (diagnostics)
            *diagnostics = status;
        const bool hasProperty = property != nullptr;
        if (property)
            property->Release();
        if (propertyResult != S_OK || !hasProperty) {
            if (diagnostics)
                diagnostics->readResult = FAILED(propertyResult) ? propertyResult : E_FAIL;
            return fallback;
        }

        InputScopeResolverDetail::ReadEditSession* session =
            new (std::nothrow) InputScopeResolverDetail::ReadEditSession(context,
                status, diagnostics != nullptr);
        if (!session) {
            if (diagnostics)
                diagnostics->readResult = E_OUTOFMEMORY;
            return fallback;
        }

        HRESULT editResult = E_FAIL;
        const HRESULT requestResult = context->RequestEditSession(clientId,
            session, TF_ES_SYNC | TF_ES_READ, &editResult);
        const InputScopePolicy policy = requestResult == S_OK &&
            editResult == S_OK && session->ReadSucceeded()
            ? session->Policy() : fallback;
        if (diagnostics) {
            *diagnostics = session->Diagnostics();
            diagnostics->requestResult = requestResult;
            diagnostics->editResult = editResult;
        }
        session->Release();
        return policy;
    }
}
