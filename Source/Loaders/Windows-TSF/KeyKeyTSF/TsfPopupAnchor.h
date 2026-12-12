#pragma once
#include <msctf.h>
#include <wrl/client.h>

namespace KeyKeyTSF
{
    struct PopupAnchor
    {
        HWND owner = nullptr;
        RECT caret = {};
        RECT document = {};
        bool haveDocument = false;
        bool atDocumentBottom = false;
        const RECT* Dock() const { return atDocumentBottom ? &document : nullptr; }
        const RECT* Document() const { return haveDocument ? &document : nullptr; }
    };

    class TsfPopupAnchor final
    {
    public:
        bool Resolve(TfEditCookie cookie, ITfContext* context, ITfComposition* composition,
            PopupAnchor* result);
        void Clear() { m_view.Reset(); m_insertion.Reset(); }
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
