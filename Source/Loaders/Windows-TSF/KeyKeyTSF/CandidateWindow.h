// Custom TSF candidate presenter. It never calls the legacy IMM UI.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstddef>
#include <string>
#include <vector>

namespace KeyKeyTSF
{
    struct EngineState;

    class CandidateWindow final
    {
    public:
        typedef void (CALLBACK* SelectionHandler)(void* context, size_t candidateIndex);

        CandidateWindow();
        ~CandidateWindow();

        CandidateWindow(const CandidateWindow&) = delete;
        CandidateWindow& operator=(const CandidateWindow&) = delete;

        void SetSelectionHandler(SelectionHandler handler, void* context);
        bool Update(const EngineState& state, const RECT& anchor, HWND owner = nullptr,
            const RECT* document = nullptr, const RECT* visibleDocument = nullptr);
        bool Reposition(const RECT& anchor, HWND owner, const RECT* document,
            const RECT* visibleDocument = nullptr);
        void LockPosition() { m_positionLocked = true; }
        void SetLayoutChangedHandler(void (CALLBACK* handler)(void*), void* context);
        void Hide();
        bool GetBounds(RECT* bounds) const;
        bool CandidateKeyCodeAt(size_t candidateIndex, unsigned int* keyCode) const;

    private:
        static const size_t kVisibleRowCount = 10;
        static const unsigned int kNoHoveredRow = 0xffffffffu;

        bool EnsureWindow(HWND owner);
        void SetCandidates(const EngineState& state);
        void ClearCandidates();
        SIZE GetWindowSize(UINT dpi) const;
        void LockPositionIfPointerOnRow();
        void ApplyRoundedWindowRegion();
        void Paint(HDC deviceContext);
        LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

        static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam,
            LPARAM lParam);


        HWND m_window;
        std::vector<std::wstring> m_candidates;
        std::vector<std::wstring> m_candidateKeys;
        unsigned int m_highlightedIndex;
        unsigned int m_hoveredIndex;
        int m_rowHeight;
        int m_borderWidth;
        SelectionHandler m_selectionHandler;
        void* m_selectionContext;
        bool m_positionLocked = false;
        bool m_positioning = false;
        HWND m_lastOwner = nullptr;
        RECT m_lastOwnerBounds = {};
        RECT m_lastDocument = {};
        RECT m_lastWork = {};
        HMONITOR m_lastMonitor = nullptr;
        UINT m_lastDpi = 0;
        void (CALLBACK* m_layoutChangedHandler)(void*) = nullptr;
        void* m_layoutChangedContext = nullptr;
    };
}
