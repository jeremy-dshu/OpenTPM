// Isolated visual test for CandidateWindow.  It uses fixed sample text only;
// it never starts the legacy engine or opens any user data.
#include <windows.h>

#include "CandidateWindow.h"
#include "TsfEngineState.h"

HINSTANCE g_moduleInstance = nullptr;

namespace
{
    HWND g_status = nullptr;
    KeyKeyTSF::CandidateWindow* g_candidates = nullptr;

    void CALLBACK CandidateSelected(void*, size_t candidateIndex)
    {
        wchar_t status[80] = {};
        wsprintfW(status, L"Selection callback verified: row %u", static_cast<unsigned int>(candidateIndex + 1));
        SetWindowTextW(g_status, status);
    }

    LRESULT CALLBACK HarnessWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_DESTROY) {
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand)
{
    g_moduleInstance = instance;

    const wchar_t className[] = L"KeyKeyTSFCandidateWindowHarness";
    WNDCLASSW windowClass = {};
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    windowClass.lpfnWndProc = HarnessWindowProc;
    windowClass.lpszClassName = className;
    RegisterClassW(&windowClass);

    HWND window = CreateWindowExW(0, className, L"KeyKey TSF — isolated candidate-window test",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, 180, 140, 510, 190,
        nullptr, nullptr, instance, nullptr);
    if (!window)
        return 1;

    CreateWindowW(L"STATIC", L"Fixed test data only — the legacy engine and user data are not loaded.",
        WS_CHILD | WS_VISIBLE, 18, 18, 450, 25, window, nullptr, instance, nullptr);
    g_status = CreateWindowW(L"STATIC", L"Selection callback: waiting for a candidate click",
        WS_CHILD | WS_VISIBLE, 18, 55, 450, 25, window, nullptr, instance, nullptr);
    ShowWindow(window, showCommand);
    UpdateWindow(window);

    KeyKeyTSF::EngineState state;
    state.candidateVisible = true;
    state.candidatePage = L"中\uffff忠\uffff種\uffff終\uffff鐘\uffff鍾\uffff眾\uffff重\uffff仲\uffff衷";
    state.candidateKeys = L"1234567890";
    state.highlightedCandidate = 2;

    KeyKeyTSF::CandidateWindow candidates;
    g_candidates = &candidates;
    candidates.SetSelectionHandler(CandidateSelected, nullptr);
    const RECT anchor = { 210, 240, 230, 262 };
    candidates.Update(state, anchor);

    unsigned int keyCode = 0;
    if (candidates.CandidateKeyCodeAt(0, &keyCode) && keyCode == L'1')
        SetWindowTextW(g_status, L"Candidate key mapping verified — click a row to test selection.");

    MSG message = {};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    g_candidates = nullptr;
    return 0;
}
