// Windows TSF language-bar markers for the input and output states.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <ctffunc.h>
#include <ctfutb.h>

#include "TsfFunctionMenu.h"

class KeyKeyTextService;

namespace KeyKeyTSF
{
    class LangBarItem final : public ITfLangBarItemButton, public ITfSource
    {
    public:
        enum class Kind
        {
            ChineseEnglish,
            Table,
            OutputState
        };

        LangBarItem(KeyKeyTextService* service, Kind kind);

        STDMETHODIMP QueryInterface(REFIID iid, void** result) override;
        STDMETHODIMP_(ULONG) AddRef() override;
        STDMETHODIMP_(ULONG) Release() override;
        STDMETHODIMP GetInfo(TF_LANGBARITEMINFO* info) override;
        STDMETHODIMP GetStatus(DWORD* status) override;
        STDMETHODIMP Show(BOOL show) override;
        STDMETHODIMP GetTooltipString(BSTR* tooltip) override;
        STDMETHODIMP OnClick(TfLBIClick click, POINT point, const RECT* area) override;
        STDMETHODIMP InitMenu(ITfMenu* menu) override;
        STDMETHODIMP OnMenuSelect(UINT id) override;
        STDMETHODIMP GetIcon(HICON* icon) override;
        STDMETHODIMP GetText(BSTR* text) override;
        STDMETHODIMP AdviseSink(REFIID iid, IUnknown* unknown, DWORD* cookie) override;
        STDMETHODIMP UnadviseSink(DWORD cookie) override;

        void NotifyUpdate(DWORD flags);

    private:
        ~LangBarItem();
        HRESULT ShowContextMenu(POINT point);

        LONG m_referenceCount;
        KeyKeyTextService* m_service;
        Kind m_kind;
        FunctionMenu::Language m_menuLanguage;
        BOOL m_show;
        ITfLangBarItemSink* m_itemSink;
        DWORD m_itemSinkCookie;
    };
}
