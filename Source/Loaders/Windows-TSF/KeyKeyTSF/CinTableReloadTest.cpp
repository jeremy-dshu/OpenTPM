#include <iostream>
#include <string>

#include "CinTableEngine.h"
#include "CinTableStorage.h"
#include "CinTableValidation.h"

namespace
{
    std::wstring testTable;

    std::wstring MakeTable(const wchar_t* selectionKeys, const wchar_t* candidatePrefix)
    {
        std::wstring table = L"%ename Example\n%selkey ";
        table += selectionKeys;
        table += L"\n%keyname  begin\nm M\n%keyname  end\n";
        table += L"%chardef  begin\n";
        for (int index = 1; index <= 12; ++index)
            table += L"m " + std::wstring(candidatePrefix) +
                std::to_wstring(index) + L"\n";
        table += L"m* wildcard\n%chardef end\n";
        return table;
    }

    bool Select(KeyKeyTSF::CinTableEngine* engine, KeyKeyTSF::EngineState* state,
        wchar_t key, const wchar_t* displayedKeys, const std::wstring& expected)
    {
        return engine->HandleKey('m', 0, state) &&
            state->compositionText == L"M" &&
            engine->HandleKey(VK_SPACE, 0, state) && state->candidateVisible &&
            state->candidateKeys == displayedKeys &&
            engine->CanHandleKey(key) && engine->HandleKey(key, 0, state) &&
            state->committedText == expected;
    }

    bool RejectsMalformedTables()
    {
        const std::wstring noEnd =
            L"%selkey asdfghjkl;\n%chardef begin\nm value\n";
        if (!KeyKeyTSF::ValidateCinTable(noEnd))
            return false;
        const std::wstring noBegin =
            L"%selkey asdfghjkl;\nm value\n%chardef end\n";
        const std::wstring duplicateSelection =
            L"%selkey asdfghjkla\n%chardef begin\nm value\n%chardef end\n";
        const std::wstring tooManySelection =
            L"%selkey asdfghjkl;z\n%chardef begin\nm value\n%chardef end\n";
        const std::wstring tooLongCode =
            L"%selkey 1234567890\n%chardef begin\nabcdefg value\n%chardef end\n";
        const std::wstring noSelection =
            L"%chardef begin\nm value\n%chardef end\n";
        const std::wstring malformedEntry =
            L"%selkey 1234567890\n%chardef begin\nm value\nnot-an-entry\n%chardef end\n";
        const std::wstring tooLongCandidate =
            L"%selkey 1234567890\n%chardef begin\nm " +
            std::wstring(1025, L'x') + L"\n%chardef end\n";
        std::wstring tooManyCandidateUnits =
            L"%selkey 1234567890\n%chardef begin\n";
        const std::wstring largeEntry = L"m " + std::wstring(1024, L'x') + L"\n";
        for (size_t index = 0; index <=
            KeyKeyTSF::CinValidationDetail::kMaxCandidateUnits / 1024; ++index)
            tooManyCandidateUnits += largeEntry;
        tooManyCandidateUnits += L"%chardef end\n";
        std::wstring embeddedNul =
            L"%selkey 1234567890\n%chardef begin\nm value";
        embeddedNul.push_back(L'\0');
        embeddedNul += L"text\n%chardef end\n";
        std::wstring candidateSeparator =
            L"%selkey 1234567890\n%chardef begin\nm value";
        candidateSeparator.push_back(static_cast<wchar_t>(0xffff));
        candidateSeparator += L"\n%chardef end\n";
        const std::wstring unclosedDirect =
            L"%selkey 1234567890\n%direct begin\n, ，\n"
            L"%chardef begin\nm value\n%chardef end\n";
        const std::wstring duplicateDirect =
            L"%selkey 1234567890\n%direct begin\n, ，\n, 。\n"
            L"%direct end\n%chardef begin\nm value\n%chardef end\n";
        const std::wstring overlappingDirect =
            L"%selkey 1234567890\n%direct begin\n, ，\n"
            L"%direct end\n%chardef begin\n, 。\n%chardef end\n";
        const std::wstring* invalidTables[] = { &noBegin, &duplicateSelection,
            &tooManySelection, &tooLongCode, &noSelection,
            &malformedEntry, &tooLongCandidate, &tooManyCandidateUnits,
            &embeddedNul, &candidateSeparator, &unclosedDirect,
            &duplicateDirect, &overlappingDirect };
        for (const std::wstring* invalid : invalidTables) {
            if (KeyKeyTSF::ValidateCinTable(*invalid))
                return false;
        }
        return true;
    }

    bool VerifyDirect()
    {
        const std::wstring directTable =
            L"%selkey asdfghjkl;\n%direct begin\n, ，\nzz 字\n"
            L"%direct end\n%chardef begin\n,a longer\nczz suffix\nm ordinary\n%chardef end\n";
        KeyKeyTSF::CinTableEngine engine;
        KeyKeyTSF::EngineState state;
        if (!KeyKeyTSF::ValidateCinTable(directTable) ||
            !engine.ReloadTable(directTable) || !engine.Activate() ||
            !engine.CanHandleKey(',') || !engine.HandleKey(',', 0, &state) ||
            state.compositionText != L"," || !state.committedText.empty() ||
            state.candidateVisible || !engine.CanHandleKey(VK_SPACE) ||
            !engine.HandleKey(VK_SPACE, 0, &state) ||
            state.committedText != L"，" || !state.compositionText.empty() ||
            state.candidateVisible || engine.CanHandleKey(VK_SPACE)) {
            return false;
        }

        if (!engine.HandleKey(',', 0, &state) ||
            !engine.HandleKey('a', 0, &state) ||
            !engine.HandleKey(VK_SPACE, 0, &state) || !state.candidateVisible ||
            !engine.HandleKey('a', 0, &state) ||
            state.committedText != L"longer") {
            return false;
        }

        if (!engine.HandleKey('z', 0, &state) ||
            !engine.HandleKey('z', 0, &state) ||
            !engine.HandleKey(VK_SPACE, 0, &state) ||
            state.committedText != L"字" || state.candidateVisible ||
            !engine.HandleKey('c', 0, &state) ||
            !engine.HandleKey('z', 0, &state) ||
            !engine.HandleKey('z', 0, &state) ||
            !engine.HandleKey(VK_SPACE, 0, &state) || !state.candidateVisible ||
            !engine.HandleKey('a', 0, &state) ||
            state.committedText != L"suffix" ||
            !engine.HandleKey('m', 0, &state) ||
            !engine.HandleKey(VK_SPACE, 0, &state) || !state.candidateVisible ||
            !engine.HandleKey('a', 0, &state) ||
            state.committedText != L"ordinary") {
            return false;
        }

        return engine.ReloadTable(MakeTable(L"asdfghjkl;", L"A")) &&
            !engine.CanHandleKey(',') && !engine.CanHandleKey('z');
    }

    bool VerifyHashKey()
    {
        const std::wstring table =
            L"# comment\n%selkey 1234567890\n%keyname begin\n# ＃\n%keyname end\n"
            L"%direct begin\n## #\n%direct end\n# comment\n"
            L"%chardef begin\n# ＃\n%chardef end\n";
        KeyKeyTSF::CinTableEngine engine;
        KeyKeyTSF::EngineState state;
        return engine.ReloadTable(table) && engine.Activate() &&
            engine.CanHandleKey('#') && engine.HandleKey('#', 0, &state) &&
            state.compositionText == L"＃" && !state.compositionError &&
            engine.HandleKey(VK_SPACE, 0, &state) && state.candidateVisible &&
            state.candidatePage == L"＃" && state.committedText.empty() &&
            engine.HandleKey(VK_RETURN, 0, &state) && state.committedText == L"＃" &&
            engine.HandleKey('#', 0, &state) && engine.HandleKey('#', 0, &state) &&
            engine.HandleKey(VK_SPACE, 0, &state) && !state.candidateVisible &&
            state.committedText == L"#";
    }

    bool VerifyReload()
    {
        std::wstring firstTable = MakeTable(L"asdfghjkl;", L"A");
        firstTable.erase(firstTable.rfind(L"%chardef end"));
        const std::wstring secondTable = MakeTable(L"1234567890", L"B");
        testTable = firstTable;

        KeyKeyTSF::CinTableEngine engine;
        KeyKeyTSF::EngineState state;
        if (!KeyKeyTSF::ValidateCinTable(firstTable) ||
            !KeyKeyTSF::ValidateCinTable(secondTable) ||
            !engine.Start() || !engine.Activate() || !engine.IsLoaded()) {
            return false;
        }
        engine.SetDeleteCompositionOnError(false);

        if (!engine.HandleKey('m', 0, &state) ||
            !engine.HandleKey(VK_SPACE, 0, &state) ||
            state.candidateKeys != L"asdfghjkl;" ||
            engine.ReloadTable(L"%selkey 1234567890\n%chardef begin\nbroken\n") ||
            !engine.IsLoaded() || engine.DeleteCompositionOnError() ||
            !engine.HandleKey('1', 0, &state) || state.committedText != L"A1") {
            return false;
        }

        if (!engine.HandleKey('m', 0, &state) ||
            !engine.HandleKey(VK_SPACE, 0, &state) ||
            !engine.ReloadTable(secondTable) || !engine.IsLoaded() ||
            engine.DeleteCompositionOnError() || engine.CanHandleKey(VK_SPACE) ||
            !Select(&engine, &state, L'a', L"1234567890", L"B1") ||
            !Select(&engine, &state, L'2', L"1234567890", L"B2") ||
            !Select(&engine, &state, L'0', L"1234567890", L"B10")) {
            return false;
        }

        if (!engine.HandleKey('m', 0, &state) ||
            !engine.HandleKey('*', 0, &state) ||
            !engine.HandleKey(VK_SPACE, 0, &state) ||
            !engine.HandleKey('1', 0, &state) ||
            state.committedText != L"wildcard") {
            return false;
        }

        engine.UnloadTable();
        if (engine.IsLoaded() || engine.Activate() || engine.CanHandleKey('m') ||
            engine.HandleKey('m', 0, &state) ||
            !engine.ReloadTable(firstTable) || !engine.IsLoaded() ||
            !engine.Activate() ||
            !Select(&engine, &state, L'1', L"asdfghjkl;", L"A1")) {
            return false;
        }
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
    if (!RejectsMalformedTables() || !VerifyDirect() || !VerifyHashKey() || !VerifyReload()) {
        std::cerr << "Cin table reload failed\n";
        return 1;
    }
    std::cout << "Cin table reload passed\n";
    return 0;
}
