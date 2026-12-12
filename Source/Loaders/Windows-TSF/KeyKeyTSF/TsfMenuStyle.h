#pragma once

#include <windows.h>
#include <deque>
#include <string>
#include <vector>

namespace KeyKeyTSF
{
    // Per-popup owner and GDI resources; never changes Windows-wide menu colors.
    class MenuStyle
    {
    public:
        MenuStyle() = default;
        ~MenuStyle();
        MenuStyle(const MenuStyle&) = delete;
        MenuStyle& operator=(const MenuStyle&) = delete;

        HRESULT Initialize(HMENU popup, POINT point);
        UINT Track(HMENU popup, POINT point, UINT flags);
        HWND Owner() const { return m_owner; }

    private:
        struct Item
        {
            std::wstring label;
            bool separator = false;
        };
        HRESULT Apply(HMENU menu);
        void Measure(MEASUREITEMSTRUCT& item) const;
        void Draw(const DRAWITEMSTRUCT& item) const;
        void DrawFrame(HDC dc, RECT bounds) const;
        bool OwnsPopup(HWND window) const;
        void PaintPopupFrame(HWND window) const;
        int Scale(int value) const { return MulDiv(value, m_dpi, 96); }
        static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);
        static BOOL CALLBACK PaintPopup(HWND, LPARAM);
        friend struct MenuStyleTestAccess;

        std::vector<HMENU> m_menus;
        bool m_tracking = false;
        bool m_framePending = false;

        HWND m_owner = nullptr;
        WNDPROC m_previousProc = nullptr;
        HFONT m_font = nullptr;
        HBRUSH m_background = nullptr;
        UINT m_dpi = 96;
        COLORREF m_backgroundColor = RGB(134, 134, 134);
        COLORREF m_textColor = RGB(0, 0, 0);
        COLORREF m_selectionColor = RGB(0, 69, 196);
        COLORREF m_selectionTextColor = RGB(255, 255, 255);
        COLORREF m_disabledColor = RGB(96, 96, 96);
        COLORREF m_separatorHighlight = RGB(182, 182, 182);
        COLORREF m_separatorShadow = RGB(108, 108, 108);
        COLORREF m_frameHighlight = RGB(206, 206, 206);
        COLORREF m_frameShadow = RGB(72, 72, 72);
        // Menu itemData pointers must stay valid while further items are added.
        std::deque<Item> m_items;
    };
}
