#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "CompositionHintWindow.h"
#include "PopupPlacement.h"

#include <algorithm>

extern HINSTANCE g_moduleInstance;

namespace
{
    const wchar_t kWindowClassName[] = L"KeyKeyTSFCompositionHintWindow";
    const COLORREF kBackgroundColor = RGB(48, 48, 48);
    const COLORREF kTextColor = RGB(242, 242, 242);
    const COLORREF kErrorTextColor = RGB(139, 0, 0); // #8B0000
    const COLORREF kBorderColor = RGB(214, 214, 214);
    const UINT_PTR kErrorRecoveryTimer = 1;
    const UINT kErrorRecoveryDelayMs = 500;

    bool RectanglesOverlap(const RECT& left, const RECT& right)
    {
        return left.left < right.right && left.right > right.left &&
            left.top < right.bottom && left.bottom > right.top;
    }

    HFONT CreateHintFont(UINT dpi)
    {
        return CreateFontW(-MulDiv(12, static_cast<int>(dpi), 72), 0, 0, 0,
            FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            L"Microsoft JhengHei UI");
    }
}

namespace KeyKeyTSF
{
    CompositionHintWindow::CompositionHintWindow()
        : m_window(nullptr)
    {
    }

    CompositionHintWindow::~CompositionHintWindow()
    {
        Hide();
        if (m_window) {
            DestroyWindow(m_window);
            m_window = nullptr;
        }
    }

    bool CompositionHintWindow::EnsureWindow(HWND owner)
    {
        if (m_window) {
            if (GetWindow(m_window, GW_OWNER) != owner)
                SetWindowLongPtrW(m_window, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
            return true;
        }

        WNDCLASSEXW windowClass = {};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = WindowProc;
        windowClass.hInstance = g_moduleInstance;
        windowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
        windowClass.lpszClassName = kWindowClassName;
        if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return false;

        m_window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            kWindowClassName, L"", WS_POPUP, 0, 0, 1, 1, owner, nullptr,
            g_moduleInstance, this);
        return m_window != nullptr;
    }

    bool CompositionHintWindow::Update(const std::wstring& text, const RECT& anchor,
        const RECT* avoidedBounds, bool compositionError, HWND owner, const RECT* document)
    {
        if (text.empty()) {
            Hide();
            return false;
        }
        m_text = text;
        m_compositionError = compositionError;
        if (!Reposition(anchor, owner, document, avoidedBounds))
            return false;
        m_errorSound.Update(compositionError);
        InvalidateRect(m_window, nullptr, FALSE);
        UpdateWindow(m_window);
        return true;
    }

    SIZE CompositionHintWindow::GetWindowSize(UINT dpi) const
    {
        const int padding = ScaleForDpi(8, dpi);
        const int height = ScaleForDpi(27, dpi);
        SIZE textSize = {};
        HDC deviceContext = GetDC(m_window);
        if (deviceContext) {
            HFONT font = CreateHintFont(dpi);
            HGDIOBJ oldFont = font ? SelectObject(deviceContext, font) : nullptr;
            GetTextExtentPoint32W(deviceContext, m_text.c_str(),
                static_cast<int>(m_text.size()), &textSize);
            if (oldFont)
                SelectObject(deviceContext, oldFont);
            if (font)
                DeleteObject(font);
            ReleaseDC(m_window, deviceContext);
        }

        const int width = std::max(ScaleForDpi(36, dpi),
            static_cast<int>(textSize.cx) + padding * 2);
        return { width, height };
    }

    bool CompositionHintWindow::Reposition(const RECT& anchor, HWND owner,
        const RECT* document, const RECT* avoidedBounds)
    {
        PopupDpiScope coordinates(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (m_text.empty() || !EnsureWindow(owner ? GetAncestor(owner, GA_ROOT) : nullptr))
            return false;
        PopupDisplay display;
        RECT dock = {};
        if (!PreparePopupPlacement(m_window, anchor, owner, document,
            [this](UINT dpi) { return GetWindowSize(dpi); }, &display, &dock))
            return false;
        RECT target = PlacePopup(anchor, display.work, display.size, true, document ? &dock : nullptr);
        if (avoidedBounds && RectanglesOverlap(target, *avoidedBounds)) {
            target = PlacePopup(*avoidedBounds, display.work, display.size, true, nullptr);
            if (RectanglesOverlap(target, *avoidedBounds))
                return false;
        }
        UINT flags = SWP_NOACTIVATE | SWP_NOOWNERZORDER;
#if !defined(KEYKEY_TSF_HINT_TEST)
        flags |= SWP_SHOWWINDOW;
#endif
        m_positioning = true;
        const bool positioned = PositionPopup(m_window, target, display.work, flags);
        m_positioning = false;
        return positioned;
    }

    void CompositionHintWindow::SetLayoutChangedHandler(void (CALLBACK* handler)(void*), void* context)
    {
        m_layoutChangedHandler = handler;
        m_layoutChangedContext = context;
    }

    void CompositionHintWindow::SetErrorRecoveryHandler(void (CALLBACK* handler)(void*), void* context)
    {
        m_errorRecoveryHandler = handler;
        m_errorRecoveryContext = context;
    }

    bool CompositionHintWindow::StartErrorRecoveryTimer()
    {
        if (!m_window || !m_compositionError || !m_errorRecoveryHandler)
            return false;
        if (m_errorRecoveryDeadline)
            return true;
        if (!SetTimer(m_window, kErrorRecoveryTimer, kErrorRecoveryDelayMs, nullptr))
            return false;
        m_errorRecoveryDeadline = GetTickCount64() + kErrorRecoveryDelayMs;
        return true;
    }

    void CompositionHintWindow::CancelErrorRecoveryTimer()
    {
        if (m_errorRecoveryDeadline && m_window)
            KillTimer(m_window, kErrorRecoveryTimer);
        m_errorRecoveryDeadline = 0;
    }

    void CompositionHintWindow::CompleteErrorRecoveryIfDue()
    {
        // KillTimer does not remove queued messages. A new/cancelled timer must
        // not run early, and continuous input must not starve low-priority WM_TIMER.
        if (!m_errorRecoveryDeadline || GetTickCount64() < m_errorRecoveryDeadline)
            return;
        CancelErrorRecoveryTimer();
        if (m_errorRecoveryHandler)
            m_errorRecoveryHandler(m_errorRecoveryContext);
    }

    void CompositionHintWindow::Hide()
    {
        CancelErrorRecoveryTimer();
        m_errorSound.Reset();
        if (m_window)
            ShowWindow(m_window, SW_HIDE);
        if (!m_text.empty())
            SecureZeroMemory(m_text.data(), m_text.size() * sizeof(wchar_t));
        m_text.clear();
        m_compositionError = false;
    }

    void CompositionHintWindow::Paint(HDC deviceContext)
    {
        RECT clientRect = {};
        GetClientRect(m_window, &clientRect);
        HBRUSH background = CreateSolidBrush(kBackgroundColor);
        FillRect(deviceContext, &clientRect, background);
        DeleteObject(background);

        const UINT dpi = DpiForWindow(m_window);
        const int padding = ScaleForDpi(8, dpi);
        RECT textRect = clientRect;
        textRect.left += padding;
        textRect.right -= padding;
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, m_compositionError ? kErrorTextColor : kTextColor);
        HFONT font = CreateHintFont(dpi);
        HGDIOBJ oldFont = font ? SelectObject(deviceContext, font) : nullptr;
        DrawTextW(deviceContext, m_text.c_str(), static_cast<int>(m_text.size()), &textRect,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (oldFont)
            SelectObject(deviceContext, oldFont);
        if (font)
            DeleteObject(font);
        HBRUSH border = CreateSolidBrush(kBorderColor);
        FrameRect(deviceContext, &clientRect, border);
        DeleteObject(border);
    }

    LRESULT CompositionHintWindow::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message) {
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
        case WM_SETTINGCHANGE:
            if (!m_positioning && IsWindowVisible(m_window) && m_layoutChangedHandler &&
                (message != WM_SETTINGCHANGE || wParam == SPI_SETWORKAREA)) {
                m_layoutChangedHandler(m_layoutChangedContext);
                return 0;
            }
            break;
        case WM_TIMER:
            if (wParam == kErrorRecoveryTimer) {
                CompleteErrorRecoveryIfDue();
                return 0;
            }
            break;
        case WM_NCCREATE:
            return TRUE;
        case WM_PAINT:
        {
            PAINTSTRUCT paint = {};
            HDC deviceContext = BeginPaint(m_window, &paint);
            Paint(deviceContext);
            EndPaint(m_window, &paint);
            return 0;
        }
        case WM_ERASEBKGND:
            return TRUE;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        default:
            break;
        }
        return DefWindowProcW(m_window, message, wParam, lParam);
    }

    LRESULT CALLBACK CompositionHintWindow::WindowProc(HWND window, UINT message,
        WPARAM wParam, LPARAM lParam)
    {
        CompositionHintWindow* hint = reinterpret_cast<CompositionHintWindow*>(
            GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            const CREATESTRUCTW* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            hint = static_cast<CompositionHintWindow*>(create->lpCreateParams);
            hint->m_window = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(hint));
        }
        if (message == WM_NCDESTROY && hint) {
            hint->m_window = nullptr;
            hint->m_errorRecoveryDeadline = 0;
            SetWindowLongPtrW(window, GWLP_USERDATA, 0);
            return DefWindowProcW(window, message, wParam, lParam);
        }
        return hint ? hint->HandleMessage(message, wParam, lParam)
            : DefWindowProcW(window, message, wParam, lParam);
    }
}
