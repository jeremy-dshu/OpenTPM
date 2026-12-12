#include "TsfMenuStyle.h"

namespace KeyKeyTSF
{
    namespace { constexpr UINT kPaintMenuFrames = WM_APP + 0x4b; }

    MenuStyle::~MenuStyle()
    {
        if (m_owner) {
            SetWindowLongPtrW(m_owner, GWLP_WNDPROC,
                reinterpret_cast<LONG_PTR>(m_previousProc));
            SetWindowLongPtrW(m_owner, GWLP_USERDATA, 0);
            DestroyWindow(m_owner);
        }
        if (m_font) DeleteObject(m_font);
        if (m_background) DeleteObject(m_background);
    }

    HRESULT MenuStyle::Initialize(HMENU popup, POINT point)
    {
        m_owner = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"OpenTPM",
            WS_POPUP, point.x, point.y, 0, 0, nullptr, nullptr,
            GetModuleHandleW(nullptr), nullptr);
        if (!m_owner)
            return HRESULT_FROM_WIN32(GetLastError());
        SetWindowLongPtrW(m_owner, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        m_previousProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(m_owner,
            GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(WindowProc)));

        HDC dc = GetDC(m_owner);
        const UINT systemDpi = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96;
        if (dc) ReleaseDC(m_owner, dc);
        m_dpi = systemDpi;
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        // Resolve newer DPI APIs dynamically so older TSF hosts still load.
        using GetDpi = UINT(WINAPI*)(HWND);
        const auto getDpi = reinterpret_cast<GetDpi>(GetProcAddress(user32, "GetDpiForWindow"));
        if (getDpi) m_dpi = getDpi(m_owner);
        NONCLIENTMETRICSW metrics = { sizeof(metrics) };
        using GetParameters = BOOL(WINAPI*)(UINT, UINT, PVOID, UINT, UINT);
        const auto getParameters = reinterpret_cast<GetParameters>(
            GetProcAddress(user32, "SystemParametersInfoForDpi"));
        if (!getParameters || !getParameters(SPI_GETNONCLIENTMETRICS,
            sizeof(metrics), &metrics, 0, m_dpi)) {
            if (!SystemParametersInfoW(SPI_GETNONCLIENTMETRICS,
                sizeof(metrics), &metrics, 0))
                return E_FAIL;
            metrics.lfMenuFont.lfHeight = MulDiv(metrics.lfMenuFont.lfHeight,
                m_dpi, systemDpi);
        }
        m_font = CreateFontIndirectW(&metrics.lfMenuFont);
        if (!m_font) return E_FAIL;

        HIGHCONTRASTW contrast = { sizeof(contrast) };
        if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
            (contrast.dwFlags & HCF_HIGHCONTRASTON)) {
            m_backgroundColor = GetSysColor(COLOR_MENU);
            m_textColor = GetSysColor(COLOR_MENUTEXT);
            m_selectionColor = GetSysColor(COLOR_HIGHLIGHT);
            m_selectionTextColor = GetSysColor(COLOR_HIGHLIGHTTEXT);
            m_disabledColor = GetSysColor(COLOR_GRAYTEXT);
            m_separatorHighlight = GetSysColor(COLOR_3DHILIGHT);
            m_separatorShadow = GetSysColor(COLOR_3DSHADOW);
            m_frameHighlight = GetSysColor(COLOR_3DHILIGHT);
            m_frameShadow = GetSysColor(COLOR_WINDOWFRAME);
        }
        m_background = CreateSolidBrush(m_backgroundColor);
        if (!m_background) return E_FAIL;
        MENUINFO info = { sizeof(info) };
        info.fMask = MIM_BACKGROUND | MIM_APPLYTOSUBMENUS;
        info.hbrBack = m_background;
        if (!SetMenuInfo(popup, &info))
            return HRESULT_FROM_WIN32(GetLastError());
        return Apply(popup);
    }

    HRESULT MenuStyle::Apply(HMENU menu)
    {
        m_menus.push_back(menu);
        const int count = GetMenuItemCount(menu);
        for (int index = 0; index < count; ++index) {
            wchar_t label[128] = {};
            MENUITEMINFOW item = { sizeof(item) };
            item.fMask = MIIM_FTYPE | MIIM_STRING | MIIM_SUBMENU;
            item.dwTypeData = label;
            item.cch = ARRAYSIZE(label);
            if (!GetMenuItemInfoW(menu, index, TRUE, &item))
                return HRESULT_FROM_WIN32(GetLastError());
            m_items.push_back({ label, (item.fType & MFT_SEPARATOR) != 0 });
            item.fMask = MIIM_FTYPE | MIIM_DATA;
            item.fType |= MFT_OWNERDRAW;
            item.dwItemData = reinterpret_cast<ULONG_PTR>(&m_items.back());
            if (!SetMenuItemInfoW(menu, index, TRUE, &item))
                return HRESULT_FROM_WIN32(GetLastError());
            if (item.hSubMenu) {
                const HRESULT hr = Apply(item.hSubMenu);
                if (FAILED(hr)) return hr;
            }
        }
        return S_OK;
    }

    UINT MenuStyle::Track(HMENU popup, POINT point, UINT flags)
    {
        // Native tracking owns all input and positioning. A coalesced repaint
        // runs after Windows finishes drawing the items and its default frame.
        m_tracking = true;
        const UINT selected = TrackPopupMenu(popup, flags, point.x, point.y,
            0, m_owner, nullptr);
        m_tracking = false;
        m_framePending = false;
        return selected;
    }

    bool MenuStyle::OwnsPopup(HWND window) const
    {
        wchar_t name[16] = {};
        GetClassNameW(window, name, ARRAYSIZE(name));
        if (wcscmp(name, L"#32768")) return false;
        RECT bounds = {};
        if (!GetWindowRect(window, &bounds)) return false;
        for (HMENU menu : m_menus) {
            RECT row = {};
            if (GetMenuItemRect(m_owner, menu, 0, &row) && !IsRectEmpty(&row) &&
                row.left >= bounds.left && row.right <= bounds.right &&
                row.top >= bounds.top && row.bottom <= bounds.bottom)
                return true;
        }
        return false;
    }

    void MenuStyle::DrawFrame(HDC dc, RECT bounds) const
    {
        const int saved = SaveDC(dc);
        const int edge = Scale(1);
        SetDCBrushColor(dc, m_frameHighlight);
        RECT top = { bounds.left, bounds.top, bounds.right, bounds.top + edge };
        RECT left = { bounds.left, bounds.top, bounds.left + edge, bounds.bottom };
        HBRUSH brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        FillRect(dc, &top, brush);
        FillRect(dc, &left, brush);
        SetDCBrushColor(dc, m_frameShadow);
        RECT bottom = { bounds.left, bounds.bottom - edge, bounds.right, bounds.bottom };
        RECT right = { bounds.right - edge, bounds.top, bounds.right, bounds.bottom };
        FillRect(dc, &bottom, brush);
        FillRect(dc, &right, brush);
        RestoreDC(dc, saved);
    }

    void MenuStyle::PaintPopupFrame(HWND window) const
    {
        if (!IsWindowVisible(window) || !OwnsPopup(window)) return;
        RECT bounds = {};
        if (!GetWindowRect(window, &bounds)) return;
        HDC dc = GetWindowDC(window);
        if (dc) {
            DrawFrame(dc, { 0, 0, bounds.right - bounds.left, bounds.bottom - bounds.top });
            ReleaseDC(window, dc);
        }
    }

    BOOL CALLBACK MenuStyle::PaintPopup(HWND window, LPARAM data)
    {
        reinterpret_cast<const MenuStyle*>(data)->PaintPopupFrame(window);
        return TRUE;
    }

    void MenuStyle::Measure(MEASUREITEMSTRUCT& item) const
    {
        const auto data = reinterpret_cast<const Item*>(item.itemData);
        if (data->separator) {
            item.itemWidth = Scale(32);
            item.itemHeight = Scale(7);
            return;
        }
        HDC dc = GetDC(m_owner);
        HGDIOBJ previous = SelectObject(dc, m_font);
        SIZE size = {};
        GetTextExtentPoint32W(dc, data->label.c_str(),
            static_cast<int>(data->label.size()), &size);
        SelectObject(dc, previous);
        ReleaseDC(m_owner, dc);
        item.itemWidth = size.cx + Scale(32);
        item.itemHeight = size.cy + Scale(10);
    }

    void MenuStyle::Draw(const DRAWITEMSTRUCT& item) const
    {
        const auto data = reinterpret_cast<const Item*>(item.itemData);
        const bool disabled = (item.itemState & (ODS_DISABLED | ODS_GRAYED)) != 0;
        const bool selected = (item.itemState & ODS_SELECTED) && !disabled;
        const int saved = SaveDC(item.hDC);
        IntersectClipRect(item.hDC, item.rcItem.left, item.rcItem.top,
            item.rcItem.right, item.rcItem.bottom);
        SetDCBrushColor(item.hDC, data->separator ? m_backgroundColor :
            (selected ? m_selectionColor : m_backgroundColor));
        FillRect(item.hDC, &item.rcItem, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        if (data->separator) {
            const int left = item.rcItem.left + Scale(6);
            const int right = item.rcItem.right - Scale(6);
            const int middle = (item.rcItem.top + item.rcItem.bottom - 1) / 2;
            if (right > left) {
                HGDIOBJ previous = SelectObject(item.hDC, GetStockObject(DC_PEN));
                SetDCPenColor(item.hDC, m_separatorShadow);
                MoveToEx(item.hDC, left, middle, nullptr);
                LineTo(item.hDC, right, middle);
                SetDCPenColor(item.hDC, m_separatorHighlight);
                MoveToEx(item.hDC, left, middle + 1, nullptr);
                LineTo(item.hDC, right, middle + 1);
                SelectObject(item.hDC, previous);
            }
            RestoreDC(item.hDC, saved);
            return;
        }
        SelectObject(item.hDC, m_font);
        SetBkMode(item.hDC, TRANSPARENT);
        SetTextColor(item.hDC, disabled ? m_disabledColor :
            (selected ? m_selectionTextColor : m_textColor));
        RECT text = item.rcItem;
        text.left += Scale(8);
        text.right -= Scale(24);
        DrawTextW(item.hDC, data->label.c_str(), static_cast<int>(data->label.size()),
            &text, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
        // Windows draws submenu arrows and retains native menu navigation.
        RestoreDC(item.hDC, saved);
    }

    LRESULT CALLBACK MenuStyle::WindowProc(HWND window, UINT message,
        WPARAM wParam, LPARAM lParam)
    {
        const auto style = reinterpret_cast<MenuStyle*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == kPaintMenuFrames) {
            style->m_framePending = false;
            if (style->m_tracking)
                EnumThreadWindows(GetCurrentThreadId(), PaintPopup, reinterpret_cast<LPARAM>(style));
            return 0;
        }
        if (message == WM_MEASUREITEM && lParam) {
            auto item = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
            if (item->CtlType == ODT_MENU && item->itemData) {
                style->Measure(*item);
                return TRUE;
            }
        }
        if (message == WM_DRAWITEM && lParam) {
            const auto item = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
            if (item->CtlType == ODT_MENU && item->itemData) {
                style->Draw(*item);
                if (style->m_tracking && !style->m_framePending) {
                    style->m_framePending = PostMessageW(window, kPaintMenuFrames, 0, 0) != FALSE;
                }
                return TRUE;
            }
        }
        return CallWindowProcW(style->m_previousProc, window, message, wParam, lParam);
    }
}
