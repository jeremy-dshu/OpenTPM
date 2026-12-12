// Composition-code hint shown by the TSF service while a .cin code is active.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include "TsfErrorSound.h"

namespace KeyKeyTSF
{
    class CompositionHintWindow final
    {
    public:
        CompositionHintWindow();
        ~CompositionHintWindow();

        CompositionHintWindow(const CompositionHintWindow&) = delete;
        CompositionHintWindow& operator=(const CompositionHintWindow&) = delete;

        bool Update(const std::wstring& text, const RECT& anchor,
            const RECT* avoidedBounds = nullptr, bool compositionError = false,
            HWND owner = nullptr, const RECT* document = nullptr);
        bool Reposition(const RECT& anchor, HWND owner, const RECT* document,
            const RECT* avoidedBounds = nullptr);
        void Hide();
        void SetLayoutChangedHandler(void (CALLBACK* handler)(void*), void* context);
        void SetErrorRecoveryHandler(void (CALLBACK* handler)(void*), void* context);
        bool StartErrorRecoveryTimer();
        void CancelErrorRecoveryTimer();
        void CompleteErrorRecoveryIfDue();

    private:
#if defined(KEYKEY_TSF_HINT_TEST)
        friend struct CompositionHintWindowTestAccess;
#endif
        bool EnsureWindow(HWND owner);
        SIZE GetWindowSize(UINT dpi) const;
        void Paint(HDC deviceContext);
        LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
        static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam,
            LPARAM lParam);

        HWND m_window;
        std::wstring m_text;
        bool m_compositionError = false;
        ErrorSound m_errorSound;
        void (CALLBACK* m_errorRecoveryHandler)(void*) = nullptr;
        void* m_errorRecoveryContext = nullptr;
        ULONGLONG m_errorRecoveryDeadline = 0;
        bool m_positioning = false;
        void (CALLBACK* m_layoutChangedHandler)(void*) = nullptr;
        void* m_layoutChangedContext = nullptr;
    };
}
