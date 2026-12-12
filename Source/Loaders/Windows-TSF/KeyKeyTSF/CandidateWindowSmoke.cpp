// Isolated runtime smoke test for CandidateWindow. It never starts the engine
// and uses only literal test strings, never user or bundled data.
#include <windows.h>

#include "CandidateWindow.h"
#include "TsfEngineState.h"

HINSTANCE g_moduleInstance = nullptr;

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    g_moduleInstance = instance;

    KeyKeyTSF::EngineState state;
    state.candidateVisible = true;
    state.candidatePage = L"one\ufffftwo\uffffthree\ufffffour\ufffffive\uffffsix\uffffseven\uffffeight\uffffnine\ufffften";
    state.candidateKeys = L"1234567890";
    state.highlightedCandidate = 2;

    KeyKeyTSF::CandidateWindow candidates;
    const RECT anchor = { 32, 32, 48, 52 };
    candidates.Update(state, anchor);

    unsigned int keyCode = 0;
    const bool passed = candidates.CandidateKeyCodeAt(0, &keyCode) && keyCode == L'1';
    candidates.Hide();
    return passed ? 0 : 2;
}
