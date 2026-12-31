#pragma once
#include <msctf.h>
#include <wrl/client.h>

namespace KeyKeyTSF
{
    enum class PopupLocationState { Reliable, Compensating, Fallback };

    struct PopupAnchor
    {
        HWND owner = nullptr;
        RECT caret = {};
        RECT document = {};
        bool haveDocument = false;
        PopupLocationState state = PopupLocationState::Fallback;
        const RECT* Dock() const { return state == PopupLocationState::Fallback ? &document : nullptr; }
        const RECT* Document() const { return haveDocument ? &document : nullptr; }
    };

    class TsfPopupAnchor final
    {
    public:
        bool Resolve(TfEditCookie cookie, ITfContext* context, ITfComposition* composition,
            PopupAnchor* result, bool allowCompensation = false);
        // A commit moves the insertion point. Its old rectangle is only a visual hint.
        void ForgetInsertion() { m_insertion.Reset(); }
        void Clear() { m_view.Reset(); ForgetInsertion(); }
        bool HasPosition() const { return m_view != nullptr; }
    private:
        Microsoft::WRL::ComPtr<IUnknown> m_view;
        Microsoft::WRL::ComPtr<ITfRange> m_insertion;
        HWND m_owner = nullptr;
        HWND m_focus = nullptr;
        UINT m_dpi = 0;
        HMONITOR m_monitor = nullptr;
        RECT m_work = {};
        RECT m_document = {};
        RECT m_client = {};
        RECT m_caret = {};
    };
}
