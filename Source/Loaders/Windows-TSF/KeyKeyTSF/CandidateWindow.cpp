#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "CandidateWindow.h"
#include "PopupPlacement.h"
#include "SecureString.h"

#include <algorithm>

#include "TsfEngineState.h"

extern HINSTANCE g_moduleInstance;

namespace
{
    const wchar_t kCandidateWindowClassName[] = L"KeyKeyTSFCandidateWindow";
    const COLORREF kBackgroundColor = RGB(5, 5, 5);
    const COLORREF kTextColor = RGB(242, 242, 242);
    const COLORREF kHighlightColor = RGB(139, 84, 173);
    const COLORREF kBorderColor = RGB(214, 214, 214);
    const COLORREF kKeyBackgroundColor = RGB(216, 216, 216);
    const COLORREF kHighlightedKeyBackgroundColor = RGB(239, 226, 245);
    const COLORREF kKeyTextColor = RGB(40, 40, 40);
    const int kCornerRadiusDips = 8;
    const int kKeyColumnWidthDips = 29;
    const int kMinimumContentWidthDips = 178;

    HFONT CreateCandidateFont(UINT dpi)
    {
        return CreateFontW(-MulDiv(15, static_cast<int>(dpi), 72), 0, 0, 0,
            FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            L"Microsoft JhengHei UI");
    }

    HFONT CreateKeyFont(UINT dpi)
    {
        return CreateFontW(-MulDiv(12, static_cast<int>(dpi), 72), 0, 0, 0,
            FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            L"Microsoft JhengHei UI");
    }

    bool Utf16CodePointAt(const std::wstring& value, unsigned int* codePoint)
    {
        if (!codePoint || value.empty() || value[0] == L' ')
            return false;

        const wchar_t first = value[0];
        if (first >= 0xd800 && first <= 0xdbff && value.size() > 1) {
            const wchar_t second = value[1];
            if (second >= 0xdc00 && second <= 0xdfff) {
                *codePoint = 0x10000 + ((first - 0xd800) << 10) + (second - 0xdc00);
                return true;
            }
        }

        if (first >= 0xdc00 && first <= 0xdfff)
            return false;
        *codePoint = static_cast<unsigned int>(first);
        return true;
    }
}

namespace KeyKeyTSF
{
    CandidateWindow::CandidateWindow()
        : m_window(nullptr)
        , m_highlightedIndex(0)
        , m_hoveredIndex(kNoHoveredRow)
        , m_rowHeight(29)
        , m_borderWidth(1)
        , m_selectionHandler(nullptr)
        , m_selectionContext(nullptr)
    {
    }

    CandidateWindow::~CandidateWindow()
    {
        Hide();
        if (m_window) {
            DestroyWindow(m_window);
            m_window = nullptr;
        }
        m_selectionHandler = nullptr;
        m_selectionContext = nullptr;
    }

    void CandidateWindow::SetSelectionHandler(SelectionHandler handler, void* context)
    {
        m_selectionHandler = handler;
        m_selectionContext = context;
    }

    bool CandidateWindow::EnsureWindow(HWND owner)
    {
        if (m_window) {
            if (GetWindow(m_window, GW_OWNER) != owner)
                SetWindowLongPtrW(m_window, GWLP_HWNDPARENT,
                    reinterpret_cast<LONG_PTR>(owner));
            return true;
        }

        WNDCLASSEXW windowClass = {};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = WindowProc;
        windowClass.hInstance = g_moduleInstance;
        windowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
        windowClass.lpszClassName = kCandidateWindowClassName;

        if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return false;

        m_window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            kCandidateWindowClassName, L"", WS_POPUP, 0, 0, 1, 1, owner, nullptr,
            g_moduleInstance, this);
        return m_window != nullptr;
    }

    void CandidateWindow::ClearCandidates()
    {
        for (std::wstring& candidate : m_candidates)
            SecureClearString(&candidate);
        for (std::wstring& key : m_candidateKeys)
            SecureClearString(&key);
        m_candidates.clear();
        m_candidateKeys.clear();
        m_highlightedIndex = 0;
        m_hoveredIndex = kNoHoveredRow;
    }

    void CandidateWindow::SetCandidates(const EngineState& state)
    {
        // The CIN engine separates candidates in the shared EngineState with
        // U+FFFF. Keep that state format at the presenter boundary.
        if (!state.candidatePage.empty()) {
            ClearCandidates();
            size_t start = 0;
            for (size_t index = 0; index <= state.candidatePage.size() &&
                m_candidates.size() < kVisibleRowCount; ++index) {
                if (index == state.candidatePage.size() ||
                    state.candidatePage[index] == 0xffff) {
                    if (index > start)
                        m_candidates.emplace_back(state.candidatePage, start, index - start);
                    start = index + 1;
                }
            }
        }
        else if (!state.candidateKeys.empty()) {
            for (std::wstring& key : m_candidateKeys)
                SecureClearString(&key);
            m_candidateKeys.clear();
        }

        for (size_t index = 0; index < state.candidateKeys.size();) {
            size_t length = 1;
            const wchar_t first = state.candidateKeys[index];
            if (first >= 0xd800 && first <= 0xdbff &&
                index + 1 < state.candidateKeys.size() &&
                state.candidateKeys[index + 1] >= 0xdc00 &&
                state.candidateKeys[index + 1] <= 0xdfff) {
                length = 2;
            }
            m_candidateKeys.emplace_back(state.candidateKeys, index, length);
            index += length;
        }

        m_highlightedIndex = state.highlightedCandidate;
    }

    SIZE CandidateWindow::GetWindowSize(UINT dpi) const
    {
        const int border = ScaleForDpi(1, dpi);
        const int rowHeight = ScaleForDpi(29, dpi);
        const int padding = ScaleForDpi(8, dpi);
        const int keyColumnWidth = ScaleForDpi(kKeyColumnWidthDips, dpi);
        int contentWidth = ScaleForDpi(kMinimumContentWidthDips, dpi);

        HDC deviceContext = GetDC(m_window);
        if (deviceContext) {
            HFONT font = CreateCandidateFont(dpi);
            HGDIOBJ oldFont = font ? SelectObject(deviceContext, font) : nullptr;
            for (const std::wstring& candidate : m_candidates) {
                SIZE textSize = {};
                GetTextExtentPoint32W(deviceContext, candidate.c_str(),
                    static_cast<int>(candidate.size()), &textSize);
                contentWidth = std::max(contentWidth,
                    keyColumnWidth + padding * 2 + static_cast<int>(textSize.cx));
            }
            if (oldFont)
                SelectObject(deviceContext, oldFont);
            if (font)
                DeleteObject(font);
            ReleaseDC(m_window, deviceContext);
        }

        return { contentWidth + border * 2, rowHeight * static_cast<int>(kVisibleRowCount) + border * 2 };
    }

    void CandidateWindow::ApplyRoundedWindowRegion()
    {
        RECT clientRect = {};
        GetClientRect(m_window, &clientRect);
        const int cornerDiameter = ScaleForDpi(kCornerRadiusDips, DpiForWindow(m_window)) * 2;
        HRGN region = CreateRoundRectRgn(clientRect.left, clientRect.top,
            clientRect.right, clientRect.bottom, cornerDiameter, cornerDiameter);
        if (region && !SetWindowRgn(m_window, region, TRUE))
            DeleteObject(region);
    }

    bool CandidateWindow::Update(const EngineState& state, const RECT& anchor, HWND owner,
        const RECT* document, const RECT* visibleDocument)
    {
        if (!state.candidateVisible) {
            Hide();
            return false;
        }

        LockPositionIfPointerOnRow();
        SetCandidates(state);
        if (!Reposition(anchor, owner, document, visibleDocument)) {
            Hide();
            return false;
        }
        InvalidateRect(m_window, nullptr, FALSE);
        return true;
    }

    bool CandidateWindow::Reposition(const RECT& anchor, HWND owner, const RECT* document,
        const RECT* visibleDocument)
    {
        PopupDpiScope dpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const HWND root = owner ? GetAncestor(owner, GA_ROOT) : nullptr;
        RECT ownerBounds = {};
        if (root)
            GetWindowRect(root, &ownerBounds);
        if (m_candidates.empty() || !EnsureWindow(root))
            return false;
        LockPositionIfPointerOnRow();
        RECT current = {};
        const bool wasVisible = GetBounds(&current);
        PopupDisplay display;
        RECT dock = {}, target = {};
        MONITORINFO oldMonitor = { sizeof(oldMonitor) };
        const bool keep = m_positionLocked && wasVisible && m_lastOwner == root &&
            EqualRect(&m_lastOwnerBounds, &ownerBounds) &&
            (!visibleDocument || IsRectEmpty(&m_lastDocument) ||
                EqualRect(&m_lastDocument, visibleDocument)) &&
            m_lastMonitor && GetMonitorInfoW(m_lastMonitor, &oldMonitor) &&
            EqualRect(&m_lastWork, &oldMonitor.rcWork) &&
            ContainsRect(m_lastWork, current) && GetDpiForWindow(m_window) == m_lastDpi;
        if (keep) {
            // Keep the rows and left edge stable while the user is choosing.
            // A wider page can grow to the right within the same work area.
            display = { m_lastMonitor, m_lastWork, false, m_lastDpi, GetWindowSize(m_lastDpi) };
            target = current;
            target.right = (std::min)(display.work.right,
                (std::max)(current.right, current.left + display.size.cx));
        }
        else {
            if (!PreparePopupPlacement(m_window, anchor, owner, document,
                [this](UINT targetDpi) { return GetWindowSize(targetDpi); }, &display, &dock))
                return false;
            target = PlacePopup(anchor, display.work, display.size, false, document ? &dock : nullptr);
        }
        m_borderWidth = ScaleForDpi(1, display.dpi);
        m_rowHeight = ScaleForDpi(29, display.dpi);
        const LONG height = target.bottom - target.top;
        if (height < display.size.cy)
            m_rowHeight = (std::max)(1, static_cast<int>(height - 2 * m_borderWidth) / static_cast<int>(kVisibleRowCount));
        m_positioning = true;
        const bool positioned = PositionPopup(m_window, target, display.work,
            SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
        m_positioning = false;
        if (!positioned)
            return false;
        const bool resizeRegion = !wasVisible || m_lastDpi != display.dpi ||
            current.right - current.left != target.right - target.left ||
            current.bottom - current.top != target.bottom - target.top;
        m_lastOwner = root;
        m_lastOwnerBounds = ownerBounds;
        if (visibleDocument)
            m_lastDocument = *visibleDocument;
        else if (!keep)
            m_lastDocument = {};
        m_lastMonitor = display.monitor;
        m_lastWork = display.work;
        m_lastDpi = display.dpi;
        if (resizeRegion)
            ApplyRoundedWindowRegion();
        return true;
    }

    void CandidateWindow::LockPositionIfPointerOnRow()
    {
        PopupDpiScope dpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        RECT bounds = {};
        POINT cursor = {};
        if (GetBounds(&bounds) && GetCursorPos(&cursor) && PtInRect(&bounds, cursor) &&
            cursor.y >= bounds.top + m_borderWidth &&
            cursor.y < bounds.top + m_borderWidth + static_cast<LONG>(m_candidates.size()) * m_rowHeight)
            LockPosition();
    }

    void CandidateWindow::Hide()
    {
        if (m_window)
            ShowWindow(m_window, SW_HIDE);
        ClearCandidates();
        m_positionLocked = false;
        m_lastDocument = {};
    }

    bool CandidateWindow::GetBounds(RECT* bounds) const
    {
        PopupDpiScope dpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        return bounds && m_window && IsWindowVisible(m_window) &&
            GetWindowRect(m_window, bounds) != FALSE;
    }

    void CandidateWindow::SetLayoutChangedHandler(void (CALLBACK* handler)(void*), void* context)
    {
        m_layoutChangedHandler = handler;
        m_layoutChangedContext = context;
    }

    bool CandidateWindow::CandidateKeyCodeAt(size_t candidateIndex, unsigned int* keyCode) const
    {
        if (candidateIndex >= m_candidates.size() || candidateIndex >= m_candidateKeys.size())
            return false;
        return Utf16CodePointAt(m_candidateKeys[candidateIndex], keyCode);
    }

    void CandidateWindow::Paint(HDC deviceContext)
    {
        RECT clientRect = {};
        GetClientRect(m_window, &clientRect);
        HBRUSH background = CreateSolidBrush(kBackgroundColor);
        FillRect(deviceContext, &clientRect, background);
        DeleteObject(background);

        // If an unusually small work area forced shorter rows, scale the
        // glyphs/padding to the actual row height as well.
        const UINT dpi = (std::min)(DpiForWindow(m_window),
            static_cast<UINT>((std::max)(1, MulDiv(m_rowHeight, 96, 29))));
        const int cornerDiameter = ScaleForDpi(kCornerRadiusDips, dpi) * 2;
        const int padding = ScaleForDpi(8, dpi);
        const int keyColumnWidth = ScaleForDpi(kKeyColumnWidthDips, dpi);
        HFONT candidateFont = CreateCandidateFont(dpi);
        HFONT keyFont = CreateKeyFont(dpi);
        HGDIOBJ oldFont = nullptr;
        SetBkMode(deviceContext, TRANSPARENT);

        for (size_t index = 0; index < kVisibleRowCount; ++index) {
            const int top = m_borderWidth + static_cast<int>(index) * m_rowHeight;
            RECT rowRect = { m_borderWidth, top, clientRect.right - m_borderWidth,
                top + m_rowHeight };
            const bool hasCandidate = index < m_candidates.size();
            const bool highlighted = hasCandidate &&
                (index == m_hoveredIndex ||
                    (m_hoveredIndex == kNoHoveredRow && index == m_highlightedIndex));
            if (highlighted) {
                HBRUSH highlight = CreateSolidBrush(kHighlightColor);
                FillRect(deviceContext, &rowRect, highlight);
                DeleteObject(highlight);
            }
            if (!hasCandidate)
                continue;

            RECT keyRect = { rowRect.left + padding / 2, rowRect.top + padding / 2,
                rowRect.left + keyColumnWidth, rowRect.bottom - padding / 2 };
            HBRUSH keyBackground = CreateSolidBrush(highlighted
                ? kHighlightedKeyBackgroundColor : kKeyBackgroundColor);
            FillRect(deviceContext, &keyRect, keyBackground);
            DeleteObject(keyBackground);

            RECT keyTextRect = keyRect;
            SetTextColor(deviceContext, kKeyTextColor);
            oldFont = keyFont ? SelectObject(deviceContext, keyFont) : nullptr;
            const wchar_t* keyText = index < m_candidateKeys.size()
                ? m_candidateKeys[index].c_str() : L"";
            DrawTextW(deviceContext, keyText, -1, &keyTextRect,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            if (oldFont)
                SelectObject(deviceContext, oldFont);

            RECT candidateRect = { rowRect.left + keyColumnWidth + padding,
                rowRect.top, rowRect.right - padding, rowRect.bottom };
            SetTextColor(deviceContext, kTextColor);
            oldFont = candidateFont ? SelectObject(deviceContext, candidateFont) : nullptr;
            DrawTextW(deviceContext, m_candidates[index].c_str(),
                static_cast<int>(m_candidates[index].size()), &candidateRect,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            if (oldFont)
                SelectObject(deviceContext, oldFont);
        }

        if (candidateFont)
            DeleteObject(candidateFont);
        if (keyFont)
            DeleteObject(keyFont);
        HRGN borderRegion = CreateRoundRectRgn(clientRect.left, clientRect.top,
            clientRect.right, clientRect.bottom, cornerDiameter, cornerDiameter);
        HBRUSH border = CreateSolidBrush(kBorderColor);
        if (borderRegion && border)
            FrameRgn(deviceContext, borderRegion, border, m_borderWidth, m_borderWidth);
        if (border)
            DeleteObject(border);
        if (borderRegion)
            DeleteObject(borderRegion);
    }

    LRESULT CandidateWindow::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam)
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
        case WM_MOUSEMOVE:
        {
            TRACKMOUSEEVENT tracking = { sizeof(tracking), TME_LEAVE, m_window, 0 };
            TrackMouseEvent(&tracking);
            const int y = static_cast<short>(HIWORD(lParam));
            const int candidateIndex = (y - m_borderWidth) / m_rowHeight;
            const unsigned int hovered = candidateIndex >= 0 &&
                static_cast<size_t>(candidateIndex) < m_candidates.size()
                ? static_cast<unsigned int>(candidateIndex) : kNoHoveredRow;
            if (hovered != kNoHoveredRow)
                LockPosition();
            if (hovered != m_hoveredIndex) {
                m_hoveredIndex = hovered;
                InvalidateRect(m_window, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (m_hoveredIndex != kNoHoveredRow) {
                m_hoveredIndex = kNoHoveredRow;
                InvalidateRect(m_window, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP:
        {
            const int y = static_cast<short>(HIWORD(lParam));
            const int candidateIndex = (y - m_borderWidth) / m_rowHeight;
            if (candidateIndex >= 0 &&
                static_cast<size_t>(candidateIndex) < m_candidates.size() &&
                m_selectionHandler) {
                m_selectionHandler(m_selectionContext, static_cast<size_t>(candidateIndex));
            }
            return 0;
        }
        case WM_LBUTTONDOWN:
            LockPositionIfPointerOnRow();
            return 0;
        default:
            break;
        }
        return DefWindowProcW(m_window, message, wParam, lParam);
    }

    LRESULT CALLBACK CandidateWindow::WindowProc(HWND window, UINT message, WPARAM wParam,
        LPARAM lParam)
    {
        CandidateWindow* candidateWindow = reinterpret_cast<CandidateWindow*>(
            GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            const CREATESTRUCTW* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            candidateWindow = static_cast<CandidateWindow*>(create->lpCreateParams);
            candidateWindow->m_window = window;
            SetWindowLongPtrW(window, GWLP_USERDATA,
                reinterpret_cast<LONG_PTR>(candidateWindow));
        }

        if (message == WM_NCDESTROY && candidateWindow) {
            candidateWindow->m_window = nullptr;
            SetWindowLongPtrW(window, GWLP_USERDATA, 0);
            return DefWindowProcW(window, message, wParam, lParam);
        }
        return candidateWindow ? candidateWindow->HandleMessage(message, wParam, lParam)
            : DefWindowProcW(window, message, wParam, lParam);
    }
}
