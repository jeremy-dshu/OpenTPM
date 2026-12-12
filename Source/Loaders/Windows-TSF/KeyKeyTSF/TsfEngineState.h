// State exchanged between the TSF service and any input engine.
#pragma once

#include <string>

namespace KeyKeyTSF
{
    struct EngineState
    {
        std::wstring committedText;
        std::wstring compositionText;
        std::wstring compositionAttributes;
        std::wstring candidatePage;
        std::wstring candidateKeys;
        unsigned int cursor = 0;
        unsigned int highlightedCandidate = 0;
        bool candidateVisible = false;
        bool candidateChanged = false;
        bool candidateCommitted = false;
        bool compositionError = false;
    };
}
