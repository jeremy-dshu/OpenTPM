// All popup placement uses signed physical desktop coordinates.
#pragma once
#include <windows.h>
#include <algorithm>
#include <vector>

namespace KeyKeyTSF
{
    class PopupDpiScope final
    {
    public:
        explicit PopupDpiScope(DPI_AWARENESS_CONTEXT context)
            : m_previous(context ? SetThreadDpiAwarenessContext(context) : nullptr) {}
        ~PopupDpiScope() { if (m_previous) SetThreadDpiAwarenessContext(m_previous); }
        PopupDpiScope(const PopupDpiScope&) = delete;
        PopupDpiScope& operator=(const PopupDpiScope&) = delete;
    private:
        DPI_AWARENESS_CONTEXT m_previous;
    };

    inline UINT DpiForWindow(HWND window)
    {
        const UINT dpi = window ? GetDpiForWindow(window) : 0;
        return dpi ? dpi : 96;
    }

    inline int ScaleForDpi(int logicalPixels, UINT dpi)
    {
        return (std::max)(1, MulDiv(logicalPixels, static_cast<int>(dpi), 96));
    }

    inline bool CaretFits(const RECT& caret, const RECT* view)
    {
        if (caret.right < caret.left || caret.bottom <= caret.top)
            return false;
        return !view || (caret.left >= view->left && caret.left < view->right &&
            caret.bottom > view->top && caret.top < view->bottom);
    }

    // At a monitor seam use the insertion point, including a zero-width caret.
    inline HMONITOR CaretMonitor(const RECT& caret)
    {
        POINT point = { caret.left, caret.top + (caret.bottom - caret.top - 1) / 2 };
        return MonitorFromPoint(point, MONITOR_DEFAULTTONULL);
    }

    inline bool ContainsRect(const RECT& outer, const RECT& inner)
    {
        return !IsRectEmpty(&inner) && inner.left >= outer.left && inner.top >= outer.top &&
            inner.right <= outer.right && inner.bottom <= outer.bottom;
    }

    struct PopupDisplay
    {
        HMONITOR monitor = nullptr;
        RECT work = {};
        bool primary = false;
        UINT dpi = 0;
        SIZE size = {};
    };

    inline BOOL CALLBACK CollectPopupDisplays(HMONITOR monitor, HDC, LPRECT, LPARAM data)
    {
        MONITORINFO info = { sizeof(info) };
        if (GetMonitorInfoW(monitor, &info) && !IsRectEmpty(&info.rcWork))
            reinterpret_cast<std::vector<PopupDisplay>*>(data)->push_back(
                { monitor, info.rcWork, (info.dwFlags & MONITORINFOF_PRIMARY) != 0 });
        return TRUE;
    }

    inline bool FitsSize(const RECT& area, SIZE size)
    {
        return size.cx <= area.right - area.left && size.cy <= area.bottom - area.top;
    }

    // Prefer a complete popup inside the visible document. If none fits there,
    // prefer one that fits the work area, then the largest document overlap.
    // A primary display wins only an otherwise equal comparison.
    inline const PopupDisplay* ChoosePopupDisplay(const std::vector<PopupDisplay>& displays,
        const RECT& document, HMONITOR editorMonitor, RECT* dock)
    {
        const PopupDisplay* best = nullptr;
        int bestFit = -1;
        LONGLONG bestArea = 0;
        for (const auto& display : displays) {
            RECT visible = {};
            if (!IntersectRect(&visible, &display.work, &document))
                continue;
            const int fit = FitsSize(visible, display.size) ? 2 :
                (FitsSize(display.work, display.size) ? 1 : 0);
            const LONGLONG area = static_cast<LONGLONG>(visible.right - visible.left) *
                (visible.bottom - visible.top);
            if (!best || fit > bestFit || (fit == bestFit && (area > bestArea ||
                (area == bestArea && display.primary && !best->primary)))) {
                best = &display;
                bestFit = fit;
                bestArea = area;
                *dock = visible;
            }
        }
        if (best)
            return best;
        for (const auto& display : displays) {
            if (editorMonitor && display.monitor == editorMonitor) {
                *dock = display.work;
                return &display;
            }
            if (display.primary)
                best = &display;
        }
        if (best)
            *dock = best->work;
        return best;
    }

    inline UINT PopupMonitorDpi(HWND popup, const PopupDisplay& display)
    {
        if (MonitorFromWindow(popup, MONITOR_DEFAULTTONULL) == display.monitor)
            return GetDpiForWindow(popup);
        // Measure at the destination DPI without moving the visible popup
        // (including when measuring several competing displays).
        HWND probe = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"",
            WS_POPUP, display.work.left, display.work.top, 1, 1, nullptr, nullptr,
            GetModuleHandleW(nullptr), nullptr);
        if (!probe)
            return 0;
        const UINT dpi = MonitorFromWindow(probe, MONITOR_DEFAULTTONULL) == display.monitor
            ? GetDpiForWindow(probe) : 0;
        DestroyWindow(probe);
        return dpi;
    }

    // The caller is per-monitor DPI aware. The measurement callback uses a
    // physical DPI and returns the same size used when painting the popup.
    template<class Measure>
    bool PreparePopupPlacement(HWND popup, const RECT& anchor, HWND editor,
        const RECT* document, Measure measure, PopupDisplay* selected, RECT* dock)
    {
        std::vector<PopupDisplay> displays;
        if (!document) {
            const HMONITOR monitor = CaretMonitor(anchor);
            if (monitor)
                CollectPopupDisplays(monitor, nullptr, nullptr, reinterpret_cast<LPARAM>(&displays));
        }
        else {
            EnumDisplayMonitors(nullptr, nullptr, CollectPopupDisplays,
                reinterpret_cast<LPARAM>(&displays));
        }
        for (auto& display : displays) {
            display.dpi = PopupMonitorDpi(popup, display);
            if (display.dpi)
                display.size = measure(display.dpi);
        }
        displays.erase(std::remove_if(displays.begin(), displays.end(),
            [](const PopupDisplay& display) { return !display.dpi; }), displays.end());
        if (displays.empty())
            return false;
        if (!document) {
            *selected = displays.front();
            return true;
        }
        const HMONITOR editorMonitor = editor
            ? MonitorFromWindow(editor, MONITOR_DEFAULTTONULL) : nullptr;
        const PopupDisplay* choice = ChoosePopupDisplay(displays, *document, editorMonitor, dock);
        if (!choice)
            return false;
        *selected = *choice;
        return true;
    }

    inline RECT PlacePopup(const RECT& anchor, const RECT& work, SIZE size,
        bool preferAbove, const RECT* document)
    {
        size.cx = (std::min)(size.cx, work.right - work.left);
        size.cy = (std::min)(size.cy, work.bottom - work.top);
        LONG x = anchor.left;
        LONG y = preferAbove ? anchor.top - size.cy : anchor.bottom;
        if (document) {
            x = document->left;
            y = document->bottom - size.cy;
        }
        else if (preferAbove && y < work.top) {
            y = anchor.bottom;
        }
        else if (!preferAbove && y + size.cy > work.bottom) {
            y = anchor.top - size.cy;
        }
        x = (std::clamp)(x, work.left, work.right - size.cx);
        y = (std::clamp)(y, work.top, work.bottom - size.cy);
        return { x, y, x + size.cx, y + size.cy };
    }

    inline bool PositionPopup(HWND popup, const RECT& target, const RECT& work, UINT flags)
    {
        RECT actual = {};
        if ((!IsWindowVisible(popup) && (flags & SWP_SHOWWINDOW)) ||
            !GetWindowRect(popup, &actual) || !EqualRect(&target, &actual)) {
            if (!SetWindowPos(popup, HWND_TOPMOST, target.left, target.top,
                target.right - target.left, target.bottom - target.top, flags))
                return false;
        }
        return GetWindowRect(popup, &actual) && EqualRect(&target, &actual) &&
            ContainsRect(work, actual);
    }
}
