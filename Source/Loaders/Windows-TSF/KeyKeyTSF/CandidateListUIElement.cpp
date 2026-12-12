#include "CandidateListUIElement.h"

#include <algorithm>
#include <oleauto.h>

#include "TsfEngineState.h"
#include "SecureString.h"

namespace
{
    const GUID kCandidateListUIElementGuid =
    { 0x4d3ee490, 0x53bb, 0x4a43, { 0x97, 0x5a, 0xb2, 0x94, 0x68, 0xd5, 0x6e, 0xf7 } };
}

namespace KeyKeyTSF
{
    CandidateListUIElement::CandidateListUIElement()
        : m_referenceCount(1)
        , m_documentManager(nullptr)
        , m_selection(0)
        , m_updatedFlags(0)
        , m_shown(true)
        , m_selectionHandler(nullptr)
        , m_abortHandler(nullptr)
        , m_visibilityHandler(nullptr)
        , m_handlerContext(nullptr)
    {
    }

    CandidateListUIElement::~CandidateListUIElement()
    {
        Clear();
        m_selectionHandler = nullptr;
        m_abortHandler = nullptr;
        m_visibilityHandler = nullptr;
        m_handlerContext = nullptr;
    }

    void CandidateListUIElement::SetHandlers(SelectionHandler selectionHandler,
        AbortHandler abortHandler, VisibilityHandler visibilityHandler, void* context)
    {
        m_selectionHandler = selectionHandler;
        m_abortHandler = abortHandler;
        m_visibilityHandler = visibilityHandler;
        m_handlerContext = context;
    }

    void CandidateListUIElement::ClearCandidates()
    {
        for (std::wstring& candidate : m_candidates)
            SecureClearString(&candidate);
        m_candidates.clear();
        m_selection = 0;
    }

    void CandidateListUIElement::SetCandidates(const EngineState& state)
    {
        ClearCandidates();

        // The existing engine exposes the current candidate page through the
        // same U+FFFF-separated string used by the legacy RPC boundary.
        size_t start = 0;
        for (size_t index = 0; index <= state.candidatePage.size(); ++index) {
            if (index != state.candidatePage.size() && state.candidatePage[index] != 0xffff)
                continue;
            if (index > start)
                m_candidates.emplace_back(state.candidatePage, start, index - start);
            start = index + 1;
        }

        if (!m_candidates.empty())
            m_selection = (std::min)(state.highlightedCandidate,
                static_cast<unsigned int>(m_candidates.size() - 1));
    }

    void CandidateListUIElement::MarkAllUpdated()
    {
        m_updatedFlags = TF_CLUIE_DOCUMENTMGR | TF_CLUIE_COUNT | TF_CLUIE_SELECTION |
            TF_CLUIE_STRING | TF_CLUIE_PAGEINDEX | TF_CLUIE_CURRENTPAGE;
    }

    void CandidateListUIElement::Update(const EngineState& state, ITfDocumentMgr* documentManager)
    {
        if (m_documentManager) {
            m_documentManager->Release();
            m_documentManager = nullptr;
        }
        if (documentManager) {
            m_documentManager = documentManager;
            m_documentManager->AddRef();
        }
        SetCandidates(state);
        MarkAllUpdated();
    }

    void CandidateListUIElement::Clear()
    {
        ClearCandidates();
        if (m_documentManager) {
            m_documentManager->Release();
            m_documentManager = nullptr;
        }
        m_updatedFlags = 0;
        m_shown = true;
    }

    void CandidateListUIElement::SetShown(bool shown)
    {
        m_shown = shown;
    }

    STDMETHODIMP CandidateListUIElement::QueryInterface(REFIID iid, void** result)
    {
        if (!result)
            return E_INVALIDARG;
        *result = nullptr;

        if (iid == IID_IUnknown || iid == IID_ITfCandidateListUIElementBehavior)
            *result = static_cast<ITfCandidateListUIElementBehavior*>(this);
        else if (iid == IID_ITfCandidateListUIElement)
            *result = static_cast<ITfCandidateListUIElement*>(
                static_cast<ITfCandidateListUIElementBehavior*>(this));
        else if (iid == IID_ITfUIElement)
            *result = static_cast<ITfUIElement*>(
                static_cast<ITfCandidateListUIElementBehavior*>(this));
        else
            return E_NOINTERFACE;

        AddRef();
        return S_OK;
    }

    STDMETHODIMP_(ULONG) CandidateListUIElement::AddRef()
    {
        return static_cast<ULONG>(InterlockedIncrement(&m_referenceCount));
    }

    STDMETHODIMP_(ULONG) CandidateListUIElement::Release()
    {
        const LONG references = InterlockedDecrement(&m_referenceCount);
        if (!references)
            delete this;
        return static_cast<ULONG>(references);
    }

    STDMETHODIMP CandidateListUIElement::GetDescription(BSTR* description)
    {
        if (!description)
            return E_INVALIDARG;
        *description = SysAllocString(L"KeyKey candidate list");
        return *description ? S_OK : E_OUTOFMEMORY;
    }

    STDMETHODIMP CandidateListUIElement::GetGUID(GUID* guid)
    {
        if (!guid)
            return E_INVALIDARG;
        *guid = kCandidateListUIElementGuid;
        return S_OK;
    }

    STDMETHODIMP CandidateListUIElement::Show(BOOL show)
    {
        const bool changed = m_shown != (show != FALSE);
        m_shown = show != FALSE;
        if (changed && m_visibilityHandler)
            m_visibilityHandler(m_handlerContext, m_shown);
        return S_OK;
    }

    STDMETHODIMP CandidateListUIElement::IsShown(BOOL* show)
    {
        if (!show)
            return E_INVALIDARG;
        *show = m_shown ? TRUE : FALSE;
        return S_OK;
    }

    STDMETHODIMP CandidateListUIElement::GetUpdatedFlags(DWORD* flags)
    {
        if (!flags)
            return E_INVALIDARG;
        *flags = m_updatedFlags;
        m_updatedFlags = 0;
        return S_OK;
    }

    STDMETHODIMP CandidateListUIElement::GetDocumentMgr(ITfDocumentMgr** documentManager)
    {
        if (!documentManager)
            return E_INVALIDARG;
        *documentManager = m_documentManager;
        if (m_documentManager)
            m_documentManager->AddRef();
        return S_OK;
    }

    STDMETHODIMP CandidateListUIElement::GetCount(UINT* count)
    {
        if (!count)
            return E_INVALIDARG;
        *count = static_cast<UINT>(m_candidates.size());
        return S_OK;
    }

    STDMETHODIMP CandidateListUIElement::GetSelection(UINT* index)
    {
        if (!index)
            return E_INVALIDARG;
        if (m_candidates.empty())
            return S_FALSE;
        *index = m_selection;
        return S_OK;
    }

    STDMETHODIMP CandidateListUIElement::GetString(UINT index, BSTR* text)
    {
        if (!text)
            return E_INVALIDARG;
        *text = nullptr;
        if (index >= m_candidates.size())
            return E_INVALIDARG;

        const std::wstring& candidate = m_candidates[index];
        *text = SysAllocStringLen(candidate.data(), static_cast<UINT>(candidate.size()));
        return *text ? S_OK : E_OUTOFMEMORY;
    }

    STDMETHODIMP CandidateListUIElement::GetPageIndex(UINT* index, UINT size,
        UINT* pageCount)
    {
        if (!pageCount || (size && !index))
            return E_INVALIDARG;
        *pageCount = 1;
        if (!size)
            return S_OK;
        index[0] = 0;
        return S_OK;
    }

    STDMETHODIMP CandidateListUIElement::SetPageIndex(UINT* index, UINT pageCount)
    {
        if (pageCount != 1 || !index || index[0] != 0)
            return E_INVALIDARG;
        return S_OK;
    }

    STDMETHODIMP CandidateListUIElement::GetCurrentPage(UINT* page)
    {
        if (!page)
            return E_INVALIDARG;
        *page = 0;
        return S_OK;
    }

    STDMETHODIMP CandidateListUIElement::SetSelection(UINT index)
    {
        if (index >= m_candidates.size())
            return E_INVALIDARG;
        if (m_selection != index) {
            m_selection = index;
            m_updatedFlags |= TF_CLUIE_SELECTION;
        }
        return S_OK;
    }

    STDMETHODIMP CandidateListUIElement::Finalize()
    {
        if (m_selection >= m_candidates.size())
            return S_FALSE;
        if (m_selectionHandler)
            m_selectionHandler(m_handlerContext, m_selection);
        return S_OK;
    }

    STDMETHODIMP CandidateListUIElement::Abort()
    {
        if (m_abortHandler)
            m_abortHandler(m_handlerContext);
        return S_OK;
    }
}
