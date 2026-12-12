// TSF UI-less candidate-list bridge for hosts that render the candidate UI.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <msctf.h>

#include <cstddef>
#include <string>
#include <vector>

namespace KeyKeyTSF
{
    struct EngineState;

    class CandidateListUIElement final : public ITfCandidateListUIElementBehavior
    {
    public:
        typedef void (CALLBACK* SelectionHandler)(void* context, size_t candidateIndex);
        typedef void (CALLBACK* AbortHandler)(void* context);
        typedef void (CALLBACK* VisibilityHandler)(void* context, bool shown);

        CandidateListUIElement();

        CandidateListUIElement(const CandidateListUIElement&) = delete;
        CandidateListUIElement& operator=(const CandidateListUIElement&) = delete;

        void SetHandlers(SelectionHandler selectionHandler, AbortHandler abortHandler,
            VisibilityHandler visibilityHandler, void* context);
        void Update(const EngineState& state, ITfDocumentMgr* documentManager);
        void Clear();
        void SetShown(bool shown);

        STDMETHODIMP QueryInterface(REFIID iid, void** result) override;
        STDMETHODIMP_(ULONG) AddRef() override;
        STDMETHODIMP_(ULONG) Release() override;

        STDMETHODIMP GetDescription(BSTR* description) override;
        STDMETHODIMP GetGUID(GUID* guid) override;
        STDMETHODIMP Show(BOOL show) override;
        STDMETHODIMP IsShown(BOOL* show) override;

        STDMETHODIMP GetUpdatedFlags(DWORD* flags) override;
        STDMETHODIMP GetDocumentMgr(ITfDocumentMgr** documentManager) override;
        STDMETHODIMP GetCount(UINT* count) override;
        STDMETHODIMP GetSelection(UINT* index) override;
        STDMETHODIMP GetString(UINT index, BSTR* text) override;
        STDMETHODIMP GetPageIndex(UINT* index, UINT size, UINT* pageCount) override;
        STDMETHODIMP SetPageIndex(UINT* index, UINT pageCount) override;
        STDMETHODIMP GetCurrentPage(UINT* page) override;

        STDMETHODIMP SetSelection(UINT index) override;
        STDMETHODIMP Finalize() override;
        STDMETHODIMP Abort() override;

    private:
        ~CandidateListUIElement();

        void SetCandidates(const EngineState& state);
        void ClearCandidates();
        void MarkAllUpdated();

        LONG m_referenceCount;
        ITfDocumentMgr* m_documentManager;
        std::vector<std::wstring> m_candidates;
        UINT m_selection;
        DWORD m_updatedFlags;
        bool m_shown;
        SelectionHandler m_selectionHandler;
        AbortHandler m_abortHandler;
        VisibilityHandler m_visibilityHandler;
        void* m_handlerContext;
    };
}
