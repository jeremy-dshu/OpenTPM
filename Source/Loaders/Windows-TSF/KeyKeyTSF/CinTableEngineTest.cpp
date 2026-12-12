// Command-line regression test for the managed .cin engine.
#include <iostream>
#include <string>

#include "CinTableEngine.h"

namespace
{
    size_t CandidateCount(const std::wstring& candidatePage)
    {
        if (candidatePage.empty())
            return 0;
        size_t count = 1;
        for (wchar_t character : candidatePage) {
            if (character == 0xffff)
                ++count;
        }
        return count;
    }
}

int wmain(int argumentCount, wchar_t* arguments[])
{
    if (argumentCount != 3) {
        std::cerr << "usage: CinTableEngineTest <utf8-cin-path> <code>\n";
        return 64;
    }
    if (!KeyKeyTSF::CinTableEngine::ImportTable(arguments[1])) {
        std::cerr << "cin_import_failed\n";
        return 2;
    }

    KeyKeyTSF::CinTableEngine engine;
    KeyKeyTSF::EngineState state;
    if (!engine.Start() || !engine.Activate()) {
        std::cerr << "cin_activate_failed\n";
        return 3;
    }

    const std::wstring code(arguments[2]);
    for (wchar_t character : code) {
        if (!engine.HandleKey(character, 0, &state)) {
            std::cerr << "cin_code_not_handled\n";
            return 4;
        }
    }
    if (state.candidateVisible || !state.candidatePage.empty() ||
        !state.candidateKeys.empty() || state.highlightedCandidate != 0) {
        std::cerr << "cin_candidate_hidden_until_space_failed\n";
        return 5;
    }

    if (!engine.HandleKey(VK_SPACE, 0, &state) || !state.candidateVisible ||
        CandidateCount(state.candidatePage) != 10 || state.candidateKeys.size() != 10) {
        std::cerr << "cin_selection_mode_failed\n";
        return 6;
    }
    if (!engine.HandleKey(VK_DOWN, 0, &state) || state.highlightedCandidate != 1) {
        std::cerr << "cin_circular_navigation_failed\n";
        return 7;
    }
    const unsigned int selectionKey = state.candidateKeys[state.highlightedCandidate];
    if (!engine.HandleKey(selectionKey, 0, &state) || state.committedText.empty() ||
        state.candidateVisible || !state.compositionText.empty()) {
        std::cerr << "cin_selection_failed\n";
        return 8;
    }

    engine.Deactivate();
    std::cout << "cin_engine_test_passed; candidates=10; selection_requires_space\n";
    return 0;
}
