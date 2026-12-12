#include "TsfLangBar.h"

#include <oleauto.h>
#include <strsafe.h>

#include "KeyKeyTSFResources.h"
#include "TsfMenuStyle.h"
#include "TsfTextService.h"

namespace
{
    const GUID kChineseEnglishItem =
    { 0x3ad72b6a, 0xe5a2, 0x4a2a, { 0x92, 0x9d, 0xf9, 0x14, 0xf4, 0x61, 0x6f, 0x89 } };
    const GUID kTableItem =
    { 0xc535f7c6, 0x3d82, 0x4f82, { 0x8f, 0x36, 0x8a, 0x6e, 0x1f, 0xc2, 0x10, 0x8d } };
    const wchar_t kChinese[] = L"\x4e2d";
    const wchar_t kEnglish[] = L"\x82f1";
    const wchar_t kEnglishOutput[] = L"En";
    const wchar_t kTraditional[] = L"\x7e41";
    const wchar_t kSimplified[] = L"\x7b80";
    const wchar_t kEasyInput[] = L"\x8f15";

    const wchar_t kTooltip[] =
        L"\x7e41\x9ad4\x4e2d\x6587\xff08\x53f0\x7063\xff09\n"
        L"OpenTPM\n"
        L"\x76ee\x524d\x8868\x683c\xff1a\x8f15\x9b06\x8f38\x5165\x6cd5\n"
        L"\x7e41\x9ad4\x8f38\x5165\xff0c\x7e41\x9ad4\x8f38\x51fa\uff0f"
        L"\x7e41\x9ad4\x8f38\x5165\xff0c\x7c21\x9ad4\x8f38\x51fa\n\n"
        L"\x8981\x5207\x63db\x8f38\x5165\x65b9\x5f0f\xff0c\x8acb\x6309 Windows "
        L"\x9375\x5341\x7a7a\x767d\x9375\x3002";

    const wchar_t* OutputStateTooltip(bool chineseMode, bool simplified, bool fullWidth)
    {
        if (!chineseMode)
            return fullWidth ?
                L"\x82f1\x6587\xff0b\x5168\x5f62\x8f38\x51fa" :
                L"\x82f1\x6587\xff0b\x534a\x5f62\x8f38\x51fa";
        if (simplified)
            return fullWidth ?
                L"\x7c21\x9ad4\x4e2d\x6587\xff0b\x5168\x5f62\x8f38\x51fa" :
                L"\x7c21\x9ad4\x4e2d\x6587\xff0b\x534a\x5f62\x8f38\x51fa";
        return fullWidth ?
            L"\x7e41\x9ad4\x4e2d\x6587\xff0b\x5168\x5f62\x8f38\x51fa" :
            L"\x7e41\x9ad4\x4e2d\x6587\xff0b\x534a\x5f62\x8f38\x51fa";
    }
}

namespace KeyKeyTSF
{
    LangBarItem::LangBarItem(KeyKeyTextService* service, Kind kind)
        : m_referenceCount(1)
        , m_service(service)
        , m_kind(kind)
        , m_menuLanguage(FunctionMenu::Language::English)
        , m_show(TRUE)
        , m_itemSink(nullptr)
        , m_itemSinkCookie(TF_INVALID_COOKIE)
    {
    }

    LangBarItem::~LangBarItem()
    {
        if (m_itemSink)
            m_itemSink->Release();
    }

    STDMETHODIMP LangBarItem::QueryInterface(REFIID iid, void** result)
    {
        if (!result)
            return E_INVALIDARG;
        *result = nullptr;
        if (iid == IID_IUnknown || iid == IID_ITfLangBarItem ||
            iid == IID_ITfLangBarItemButton)
            *result = static_cast<ITfLangBarItemButton*>(this);
        else if (iid == IID_ITfSource)
            *result = static_cast<ITfSource*>(this);
        else
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }

    STDMETHODIMP_(ULONG) LangBarItem::AddRef()
    {
        return static_cast<ULONG>(InterlockedIncrement(&m_referenceCount));
    }

    STDMETHODIMP_(ULONG) LangBarItem::Release()
    {
        const LONG references = InterlockedDecrement(&m_referenceCount);
        if (!references)
            delete this;
        return static_cast<ULONG>(references);
    }

    STDMETHODIMP LangBarItem::AdviseSink(REFIID iid, IUnknown* unknown, DWORD* cookie)
    {
        if (!cookie)
            return E_INVALIDARG;
        *cookie = TF_INVALID_COOKIE;
        if (iid != IID_ITfLangBarItemSink || !unknown)
            return E_NOINTERFACE;
        if (m_itemSink)
            return E_FAIL;

        HRESULT hr = unknown->QueryInterface(IID_ITfLangBarItemSink,
            reinterpret_cast<void**>(&m_itemSink));
        if (FAILED(hr))
            return hr;
        m_itemSinkCookie = 1;
        *cookie = m_itemSinkCookie;
        return S_OK;
    }

    STDMETHODIMP LangBarItem::UnadviseSink(DWORD cookie)
    {
        if (!m_itemSink || cookie != m_itemSinkCookie)
            return E_INVALIDARG;
        m_itemSink->Release();
        m_itemSink = nullptr;
        m_itemSinkCookie = TF_INVALID_COOKIE;
        return S_OK;
    }

    void LangBarItem::NotifyUpdate(DWORD flags)
    {
        if (m_itemSink)
            m_itemSink->OnUpdate(flags);
    }

    STDMETHODIMP LangBarItem::GetInfo(TF_LANGBARITEMINFO* info)
    {
        if (!info)
            return E_INVALIDARG;
        ZeroMemory(info, sizeof(*info));
        info->clsidService = CLSID_KeyKeyTextService;
        info->guidItem = m_kind == Kind::OutputState ? GUID_LBI_INPUTMODE :
            (m_kind == Kind::ChineseEnglish ? kChineseEnglishItem : kTableItem);
        info->dwStyle = TF_LBI_STYLE_BTN_BUTTON | TF_LBI_TEXT | TF_LBI_TOOLTIP;
        if (m_kind == Kind::Table)
            info->dwStyle |= TF_LBI_ICON | TF_LBI_STYLE_BTN_TOGGLE |
                TF_LBI_STYLE_SHOWNINTRAY;
        else if (m_kind == Kind::OutputState)
            info->dwStyle = TF_LBI_STYLE_BTN_BUTTON | TF_LBI_ICON | TF_LBI_TOOLTIP;
        info->ulSort = m_kind == Kind::ChineseEnglish ? 0 :
            (m_kind == Kind::OutputState ? 1 : 2);
        StringCchCopyW(info->szDescription, ARRAYSIZE(info->szDescription),
            m_kind == Kind::ChineseEnglish ? L"KeyKey Chinese/English" :
            (m_kind == Kind::OutputState ? L"KeyKey input mode" :
                L"KeyKey table"));
        return S_OK;
    }

    STDMETHODIMP LangBarItem::GetStatus(DWORD* status)
    {
        if (!status)
            return E_INVALIDARG;
        *status = m_show ? 0 : TF_LBI_STATUS_HIDDEN;
        if (m_service && m_kind == Kind::ChineseEnglish && !m_service->IsChineseMode())
            *status |= TF_LBI_STATUS_BTN_TOGGLED;
        if (m_kind == Kind::OutputState && !m_service)
            *status |= TF_LBI_STATUS_HIDDEN;
        return S_OK;
    }

    STDMETHODIMP LangBarItem::Show(BOOL show)
    {
        m_show = show;
        return S_OK;
    }

    STDMETHODIMP LangBarItem::GetTooltipString(BSTR* tooltip)
    {
        if (!tooltip)
            return E_INVALIDARG;
        const wchar_t* value = m_kind == Kind::Table ? kTooltip :
            (m_kind == Kind::OutputState ?
                OutputStateTooltip(m_service && m_service->IsChineseMode(),
                    m_service && m_service->IsSimplifiedOutput(),
                    m_service && m_service->IsFullWidthMode()) :
                (m_service && m_service->IsChineseMode() ? kChinese : kEnglish));
        *tooltip = SysAllocString(value);
        return *tooltip ? S_OK : E_OUTOFMEMORY;
    }

    STDMETHODIMP LangBarItem::OnClick(TfLBIClick click, POINT point, const RECT*)
    {
        if (!m_service)
            return E_UNEXPECTED;
        if (click == TF_LBI_CLK_RIGHT &&
            (m_kind == Kind::ChineseEnglish || m_kind == Kind::OutputState))
            return ShowContextMenu(point);
        if (click != TF_LBI_CLK_LEFT)
            return S_OK;
        if (m_kind == Kind::ChineseEnglish || m_kind == Kind::OutputState)
            m_service->ToggleChineseModeFromLangBar();
        else if (m_kind == Kind::Table)
            m_service->ToggleSimplifiedOutputFromLangBar();
        return S_OK;
    }

    STDMETHODIMP LangBarItem::InitMenu(ITfMenu* menu)
    {
        if (!menu || (m_kind != Kind::ChineseEnglish &&
            m_kind != Kind::OutputState))
            return S_OK;
        m_menuLanguage = FunctionMenu::UserLanguage();
        KeyKeyTextService* service = m_service;
        if (service) service->AddRef();
        HMENU root = FunctionMenu::Load(m_menuLanguage,
            service && service->IsSimplifiedOutput());
        if (service) service->Release();
        if (!root)
            return HRESULT_FROM_WIN32(GetLastError());
        const HRESULT hr = FunctionMenu::CopyToTsf(GetSubMenu(root, 0), menu);
        DestroyMenu(root);
        return hr;
    }

    STDMETHODIMP LangBarItem::OnMenuSelect(UINT id)
    {
        if (!m_service)
            return E_UNEXPECTED;
        if (id == IDM_ERROR_REPORT)
            m_service->OpenErrorReport();
        else if (id == IDM_ABOUT)
            return FunctionMenu::ShowAbout(m_menuLanguage);
        else if (id == IDM_ERROR_SOUND_ENABLE)
            return ErrorSound::SetEnabled(!ErrorSound::Enabled()) ? S_OK : E_FAIL;
        else if (id == IDM_ADD_SOUND || id == IDM_SELECT_SOUND)
            return ErrorSound::ChooseFile(GetForegroundWindow(),
                m_menuLanguage == FunctionMenu::Language::TraditionalChinese, id == IDM_SELECT_SOUND);
        else if (id == IDM_DEFAULT_SOUND)
            return ErrorSound::UseDefault() ? S_OK : E_FAIL;
        else if (id == IDM_LEAVE_RADICALS || id == IDM_DELETE_INVALID_RADICALS || id == IDM_CLEAR_RADICALS)
            return m_service->SetCompositionErrorPolicy(id == IDM_CLEAR_RADICALS ?
                CompositionErrorPolicy::DeleteAll : id == IDM_DELETE_INVALID_RADICALS ?
                CompositionErrorPolicy::DeleteInvalid : CompositionErrorPolicy::Keep);
        else if (id == IDM_SIMPLIFIED_OUTPUT || id == IDM_TRADITIONAL_OUTPUT)
            return m_service->SetSimplifiedOutputFromLangBar(id == IDM_SIMPLIFIED_OUTPUT) ?
                S_OK : S_FALSE;
        else if (id == IDM_MENU_LANGUAGE) {
            const auto language = m_menuLanguage == FunctionMenu::Language::TraditionalChinese ?
                FunctionMenu::Language::English : FunctionMenu::Language::TraditionalChinese;
            const HRESULT hr = FunctionMenu::SetLanguage(language);
            if (SUCCEEDED(hr)) m_menuLanguage = language;
            return hr;
        }
        return S_OK;
    }

    STDMETHODIMP LangBarItem::GetIcon(HICON* icon)
    {
        if (!icon)
            return E_INVALIDARG;
        *icon = nullptr;
        if (m_kind == Kind::ChineseEnglish)
            return S_OK;

        const bool capsLock = (GetKeyState(VK_CAPITAL) & 0x0001) != 0;
        UINT iconResource = capsLock ?
            IDI_EASY_INPUT_CAPS_LOCK : IDI_EASY_INPUT_PROFILE;
        if (m_kind == Kind::OutputState) {
            const bool chineseMode = m_service && m_service->IsChineseMode();
            const bool simplified = m_service && m_service->IsSimplifiedOutput();
            const bool fullWidth = m_service && m_service->IsFullWidthMode();
            if (!chineseMode) {
                iconResource = capsLock ?
                    (fullWidth ? IDI_EASY_INPUT_ENGLISH_FULL_WIDTH_CAPS_LOCK :
                        IDI_EASY_INPUT_ENGLISH_HALF_WIDTH_CAPS_LOCK) :
                    (fullWidth ? IDI_EASY_INPUT_ENGLISH_FULL_WIDTH :
                        IDI_EASY_INPUT_ENGLISH_HALF_WIDTH);
            }
            else {
                iconResource = simplified ?
                    (capsLock ?
                        (fullWidth ? IDI_EASY_INPUT_SIMPLIFIED_FULL_WIDTH_CAPS_LOCK :
                            IDI_EASY_INPUT_SIMPLIFIED_HALF_WIDTH_CAPS_LOCK) :
                        (fullWidth ? IDI_EASY_INPUT_SIMPLIFIED_FULL_WIDTH :
                            IDI_EASY_INPUT_SIMPLIFIED_HALF_WIDTH)) :
                    (capsLock ?
                        (fullWidth ? IDI_EASY_INPUT_TRADITIONAL_FULL_WIDTH_CAPS_LOCK :
                            IDI_EASY_INPUT_TRADITIONAL_HALF_WIDTH_CAPS_LOCK) :
                        (fullWidth ? IDI_EASY_INPUT_TRADITIONAL_FULL_WIDTH :
                            IDI_EASY_INPUT_TRADITIONAL_HALF_WIDTH));
            }
        }
        const int width = GetSystemMetrics(SM_CXSMICON);
        const int height = GetSystemMetrics(SM_CYSMICON);
        HICON loaded = static_cast<HICON>(LoadImageW(g_moduleInstance,
            MAKEINTRESOURCEW(iconResource), IMAGE_ICON, width, height, LR_DEFAULTCOLOR));
        if (!loaded)
            return HRESULT_FROM_WIN32(GetLastError());
        *icon = loaded;
        return S_OK;
    }

    STDMETHODIMP LangBarItem::GetText(BSTR* text)
    {
        if (!text)
            return E_INVALIDARG;
        const wchar_t* value = kEasyInput;
        if (m_kind == Kind::ChineseEnglish)
            value = m_service && m_service->IsChineseMode() ? kChinese : kEnglish;
        else if (m_kind == Kind::OutputState)
            value = !m_service || !m_service->IsChineseMode() ? kEnglishOutput :
                (m_service->IsSimplifiedOutput() ? kSimplified : kTraditional);
        *text = SysAllocString(value);
        return *text ? S_OK : E_OUTOFMEMORY;
    }

    HRESULT LangBarItem::ShowContextMenu(POINT point)
    {
        // Menu tracking can pump TSF messages, so retain the item and service.
        AddRef();
        KeyKeyTextService* service = m_service;
        service->AddRef();
        m_menuLanguage = FunctionMenu::UserLanguage();
        HMENU root = FunctionMenu::Load(m_menuLanguage,
            service->IsSimplifiedOutput());
        if (!root) {
            const HRESULT result = HRESULT_FROM_WIN32(GetLastError());
            service->Release();
            Release();
            return result;
        }
        HRESULT hr;
        {
            MenuStyle style;
            hr = style.Initialize(GetSubMenu(root, 0), point);
            if (SUCCEEDED(hr)) {
                HWND owner = style.Owner();
                SetForegroundWindow(owner);
                const UINT selected = style.Track(GetSubMenu(root, 0), point,
                    TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY);
                PostMessageW(owner, WM_NULL, 0, 0);
                DestroyMenu(root);
                root = nullptr;
                hr = selected ? OnMenuSelect(selected) : S_OK;
            }
        }
        if (root) DestroyMenu(root);
        service->Release();
        Release();
        return hr;
    }
}
