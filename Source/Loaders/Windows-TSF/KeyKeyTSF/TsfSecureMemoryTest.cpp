// Command-line regression test for TSF-owned sensitive buffers.
#include "TsfSecureMemory.h"

int wmain()
{
    KeyKeyTSF::EngineState state;
    state.committedText = L"committed";
    state.compositionText = L"composition";
    state.compositionAttributes = L"attributes";
    state.candidatePage = L"candidate";
    state.candidateKeys = L"keys";
    state.cursor = 1;
    state.highlightedCandidate = 2;
    state.candidateVisible = true;
    state.candidateChanged = true;
    state.compositionError = true;

    KeyKeyTSF::SecureClearEngineState(&state);
    if (!state.committedText.empty() || !state.compositionText.empty() ||
        !state.compositionAttributes.empty() || !state.candidatePage.empty() ||
        !state.candidateKeys.empty() || state.cursor || state.highlightedCandidate ||
        state.candidateVisible || state.candidateChanged || state.compositionError) {
        return 1;
    }

    wchar_t sensitiveBuffer[] = L"residue";
    {
        const KeyKeyTSF::ScopedSecureWipe clearBuffer(sensitiveBuffer, sizeof(sensitiveBuffer));
    }
    for (wchar_t character : sensitiveBuffer) {
        if (character)
            return 2;
    }
    return 0;
}
