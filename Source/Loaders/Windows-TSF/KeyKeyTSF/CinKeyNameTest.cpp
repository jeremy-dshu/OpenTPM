// Run with LOCALAPPDATA pointing to an isolated test directory.
#include <fstream>
#include <iostream>
#include "CinTableEngine.h"
#include "TsfKeyRouting.h"

int wmain(int argc, wchar_t* argv[])
{
    if (argc != 2)
        return 64;
    {
        std::ofstream fixture(argv[1], std::ios::binary);
        fixture << "%selkey asdfghjkl;\n%keyname begin\na \xe6\x97\xa5\nb \xe6\x9c\x88\n"
            "m multi\no \xe4\xba\xba\n' quote\n. dot\n%keyname end\n%chardef begin\na \xe6\x97\xa5\n"
            "ab \xe6\x98\x8e\no \xe4\xba\xba\no \xe5\x85\xa5\noa \xe6\x9c\x83\n"
            "m g1\nm h2\nm i3\nm j4\nm k5\nm l6\nm m7\nm n8\nm o9\nm p10\n"
            "m q11\nm r12\n"
            "' apostrophe\n. period\nx X\n%chardef end\n";
        if (!fixture)
            return 1;
    }
    KeyKeyTSF::CinTableEngine engine;
    KeyKeyTSF::EngineState state;
    if (!engine.ImportTable(argv[1]) || !engine.Start() || !engine.Activate())
        return 2;
    if (!KeyKeyTSF::IsNativeApplicationKey(VK_TAB) ||
        !KeyKeyTSF::IsNativeApplicationKey(VK_PRIOR) ||
        !KeyKeyTSF::IsNativeApplicationKey(VK_NEXT) ||
        !KeyKeyTSF::IsNativeApplicationKey(VK_END) ||
        !KeyKeyTSF::IsNativeApplicationKey(VK_HOME) ||
        !KeyKeyTSF::IsNativeApplicationKey(VK_LEFT) ||
        !KeyKeyTSF::IsNativeApplicationKey(VK_UP) ||
        !KeyKeyTSF::IsNativeApplicationKey(VK_RIGHT) ||
        !KeyKeyTSF::IsNativeApplicationKey(VK_DOWN) ||
        !KeyKeyTSF::IsNativeApplicationKey(VK_INSERT) ||
        !KeyKeyTSF::IsNativeApplicationKey(VK_DELETE) ||
        KeyKeyTSF::IsNativeApplicationKey(VK_OEM_7) ||
        KeyKeyTSF::IsNativeApplicationKey(VK_OEM_PERIOD))
        return 19;
    if (!engine.CanHandleKey('\'') || !engine.HandleKey('\'', 0, &state) ||
        state.compositionText != L"quote" || !engine.CancelComposition(&state) ||
        !engine.CanHandleKey('.') || !engine.HandleKey('.', 0, &state) ||
        state.compositionText != L"dot" || !engine.CancelComposition(&state))
        return 20;
    if (!engine.CanHandleKey('a') || engine.CanHandleKey('z') ||
        engine.CanHandleKey(VK_BACK) || engine.CanHandleKey(VK_SPACE))
        return 15;
    if (!engine.HandleKey('a', 0, &state) || state.compositionText != L"\x65e5" ||
        !state.committedText.empty() || !state.candidateVisible || !state.candidateKeys.empty())
        return 3;
    if (!engine.CanHandleKey('b') || !engine.CanHandleKey(VK_BACK) ||
        !engine.CanHandleKey(VK_ESCAPE) || !engine.CanHandleKey(VK_SPACE) ||
        engine.CanHandleKey(VK_RETURN))
        return 16;
    if (!engine.HandleKey('b', 0, &state) || state.compositionText != L"\x65e5\x6708" ||
        !state.committedText.empty())
        return 4;
    if (!engine.HandleKey(VK_BACK, 0, &state) || state.compositionText != L"\x65e5")
        return 5;
    if (!engine.HandleKey(VK_ESCAPE, 0, &state) || !state.compositionText.empty() ||
        !state.committedText.empty() || state.candidateVisible)
        return 6;
    if (!engine.HandleKey('a', 0, &state) || !engine.HandleKey('a', 0, &state) ||
        !state.committedText.empty() || !state.compositionText.empty() || state.candidateVisible)
        return 7;
    if (!engine.HandleKey('o', 0, &state) || state.compositionText != L"\x4eba" ||
        !state.candidateVisible || !state.candidateKeys.empty())
        return 8;
    if (!engine.CanHandleKey(VK_SPACE) || engine.CanHandleKey(VK_RETURN))
        return 17;
    if (!engine.HandleKey(VK_SPACE, 0, &state) || state.candidateKeys != L"as")
        return 9;
    if (!engine.CanHandleKey('a') || !engine.CanHandleKey('s') ||
        !engine.CanHandleKey(VK_RETURN) || engine.CanHandleKey('x'))
        return 18;
    if (!engine.HandleKey('s', 0, &state) || state.committedText != L"\x5165" ||
        !state.compositionText.empty() || state.candidateVisible)
        return 10;
    if (!engine.HandleKey('o', 0, &state) || !engine.HandleKey('a', 0, &state) ||
        state.compositionText != L"\x4eba\x65e5" || state.candidatePage != L"\x6703" ||
        !state.candidateKeys.empty())
        return 11;
    if (!engine.HandleKey(VK_SPACE, 0, &state) || state.candidateKeys != L"a" ||
        !engine.HandleKey('a', 0, &state) || state.committedText != L"\x6703" ||
        !state.compositionText.empty() || state.candidateVisible)
        return 12;
    if (!engine.HandleKey('o', 0, &state) || !engine.HandleKey('a', 0, &state) ||
        !engine.HandleKey(VK_SPACE, 0, &state) || !engine.HandleKey(VK_SPACE, 0, &state) ||
        !state.committedText.empty() || state.candidatePage != L"\x6703" ||
        state.candidateKeys != L"a" || !engine.HandleKey(VK_RETURN, 0, &state) ||
        state.committedText != L"\x6703")
        return 21;
    if (!engine.HandleKey('m', 0, &state) ||
        state.candidatePage != L"g1\xffffh2\xffffi3\xffffj4\xffffk5\xffffl6\xffffm7\xffffn8\xffffo9\xffffp10" ||
        !state.candidateKeys.empty() || !engine.HandleKey(VK_SPACE, 0, &state) ||
        state.candidateKeys != L"asdfghjkl;" ||
        state.candidatePage != L"g1\xffffh2\xffffi3\xffffj4\xffffk5\xffffl6\xffffm7\xffffn8\xffffo9\xffffp10")
        return 22;
    if (!engine.HandleKey(VK_SPACE, 0, &state) || !state.committedText.empty() ||
        state.candidatePage != L"q11\xffffr12" || state.candidateKeys != L"as")
        return 23;
    if (!engine.HandleKey(VK_SPACE, 0, &state) || !state.committedText.empty() ||
        state.candidatePage != L"g1\xffffh2\xffffi3\xffffj4\xffffk5\xffffl6\xffffm7\xffffn8\xffffo9\xffffp10" ||
        state.candidateKeys != L"asdfghjkl;")
        return 24;
    if (!engine.HandleKey(VK_RETURN, 0, &state) || state.committedText != L"g1" ||
        !state.compositionText.empty() || state.candidateVisible)
        return 25;
    if (!engine.HandleKey('m', 0, &state) || !engine.HandleKey(VK_SPACE, 0, &state) ||
        !engine.HandleKey(VK_SPACE, 0, &state) || !engine.HandleKey(VK_RETURN, 0, &state) ||
        state.committedText != L"q11" || !state.compositionText.empty() ||
        state.candidateVisible)
        return 26;
    if (!engine.HandleKey('x', 0, &state) || state.compositionText != L"x" ||
        !state.committedText.empty())
        return 13;
    if (!engine.CancelComposition(&state) || engine.CanHandleKey(VK_BACK) ||
        !state.compositionText.empty())
        return 14;
    std::cout << "PASS: raw virtual-key bypass, punctuation, radicals, Space paging, Enter selection, and cancellation\n";
    return 0;
}
