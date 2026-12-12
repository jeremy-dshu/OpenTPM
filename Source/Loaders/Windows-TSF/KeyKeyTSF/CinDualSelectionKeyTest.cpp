#include <iostream>
#include <string>

#include "CinTableEngine.h"
#include "CinTableStorage.h"

namespace
{
    std::wstring testTable;

    bool VerifySelectionKeys(const wchar_t* primaryKeys, const wchar_t* alternateKeys)
    {
        testTable = L"%selkey ";
        testTable += primaryKeys;
        testTable += L"\n%chardef begin\n";
        for (int index = 1; index <= 12; ++index)
            testTable += L"m v" + std::to_wstring(index) + L"\n";
        testTable += L"m1 number\nma letter\n";
        const std::wstring punctuation = L"!\"%&'(";
        for (wchar_t character : punctuation)
            testTable += std::wstring(L"m") + character + L" punctuation\n";
        testTable += L"%chardef end\n";

        KeyKeyTSF::CinTableEngine engine;
        KeyKeyTSF::EngineState state;
        if (!engine.Start() || !engine.Activate() || engine.CanHandleKey('1') ||
            engine.CanHandleKey('a'))
            return false;

        if (!engine.HandleKey('m', 0, &state) || !engine.CanHandleKey('1') ||
            !engine.HandleKey('1', 0, &state) || state.compositionText != L"m1" ||
            state.candidateVisible || !engine.CancelComposition(&state))
            return false;
        if (!engine.HandleKey('m', 0, &state) || !engine.CanHandleKey('a') ||
            !engine.HandleKey('a', 0, &state) || state.compositionText != L"ma" ||
            state.candidateVisible || !engine.CancelComposition(&state))
            return false;

        for (wchar_t character : punctuation) {
            if (!engine.HandleKey('m', 0, &state) ||
                !engine.HandleKey(VK_SPACE, 0, &state) || !state.candidateVisible ||
                !engine.CanHandleKey(character) || !engine.HandleKey(character, 0, &state) ||
                state.compositionText != std::wstring(L"m") + character ||
                state.candidateVisible || state.compositionError || !state.committedText.empty() ||
                !engine.CancelComposition(&state)) {
                std::cerr << "Punctuation did not continue composition: "
                    << static_cast<char>(character) << '\n';
                return false;
            }
        }

        for (const wchar_t* keys : { primaryKeys, alternateKeys }) {
            for (int index = 0; index < 10; ++index) {
                if (!engine.HandleKey('m', 0, &state) || state.candidateVisible ||
                    !engine.HandleKey(VK_SPACE, 0, &state) ||
                    state.candidateKeys != primaryKeys || !state.candidateVisible ||
                    !engine.CanHandleKey(keys[index]) ||
                    !engine.HandleKey(keys[index], 0, &state) ||
                    state.committedText != L"v" + std::to_wstring(index + 1))
                    return false;
            }
        }

        if (!engine.HandleKey('m', 0, &state) ||
            !engine.HandleKey(VK_SPACE, 0, &state) ||
            !engine.HandleKey(VK_SPACE, 0, &state) ||
            state.candidateKeys != std::wstring(primaryKeys).substr(0, 2) ||
            engine.CanHandleKey(alternateKeys[2]) ||
            !engine.CanHandleKey(alternateKeys[1]) ||
            !engine.HandleKey(alternateKeys[1], 0, &state) ||
            state.committedText != L"v12")
            return false;
        return true;
    }
}

namespace KeyKeyTSF
{
    bool CinTableStorage::GetManagedTablePath(std::wstring*) { return false; }
    bool CinTableStorage::ImportTable(const wchar_t*) { return false; }
    bool CinTableStorage::ReadManagedTable(std::wstring* text, CinTableRevision*)
    {
        if (!text)
            return false;
        *text = testTable;
        return true;
    }
}

int main()
{
    if (!VerifySelectionKeys(L"asdfghjkl;", L"1234567890") ||
        !VerifySelectionKeys(L"1234567890", L"asdfghjkl;")) {
        std::cerr << "Cin dual selection keys failed\n";
        return 1;
    }
    std::cout << "Cin dual selection keys passed\n";
    return 0;
}
