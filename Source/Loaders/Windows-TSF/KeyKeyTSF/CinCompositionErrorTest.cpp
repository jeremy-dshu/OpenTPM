#include "CinTableEngine.h"
#include "CinTableStorage.h"
#include "TsfSecureMemory.h"

#include <cstdio>
#include <initializer_list>

namespace KeyKeyTSF
{
    // These tests use only synthetic tables in memory, never the installed store.
    bool CinTableStorage::GetManagedTablePath(std::wstring*) { return false; }
    bool CinTableStorage::ImportTable(const wchar_t*) { return false; }
    bool CinTableStorage::ReadManagedTable(std::wstring*, CinTableRevision*) { return false; }
}

int main()
{
    unsigned int cases = 0;
    unsigned int failures = 0;
    const auto check = [&](bool passed, const char* name) {
        ++cases;
        std::printf("case=%s passed=%d\n", name, passed);
        if (!passed)
            ++failures;
    };
    for (bool cangjie : { false, true }) {
        for (bool deleteOnError : { false, true }) {
            std::wstring table = L"%ename Synthetic\n%selkey ";
            table += cangjie ? L"1234567890" : L"asdfghjkl;";
            table += L"\n%keyname begin\n";
            table += cangjie ? L"a 日\nb 月\nx 難\ny 卜\nq 手\n"
                : L"a A\nb B\nx X\ny Y\nq Q\n";
            table += L"%keyname end\n%chardef begin\nab 明\nxy 卞\n%chardef end\n";
            KeyKeyTSF::CinTableEngine engine;
            KeyKeyTSF::EngineState state;
            engine.SetDeleteCompositionOnError(deleteOnError);
            check(engine.ReloadTable(table) && engine.Activate(), "synthetic_table_loaded");
            const auto key = [&](unsigned int code, const char* name) {
                const bool canHandle = engine.CanHandleKey(code);
                const bool handled = engine.HandleKey(code, 0, &state);
                check(canHandle && handled, name);
            };
            const std::wstring a = cangjie ? L"日" : L"A";
            const std::wstring x = cangjie ? L"難" : L"X";
            key('A', "valid_prefix_key");
            check(state.compositionText == a && !state.compositionError &&
                !state.candidateVisible, "unfinished_valid_prefix_is_normal");
            key('X', "invalid_combination_is_handled");
            check(state.compositionText == a + x && state.compositionError &&
                !state.candidateVisible && state.committedText.empty(), "invalid_roots_retained_and_marked");
            key(VK_SPACE, "error_space_is_handled");
            check(state.compositionText == a + x && state.compositionError &&
                !state.candidateVisible && state.committedText.empty(), "error_space_does_not_commit_or_delete");
            key(VK_BACK, "correction_backspace");
            check(state.compositionText == a && !state.compositionError,
                "backspace_restores_valid_prefix");
            key('B', "exact_match_key");
            check(!state.compositionError && !state.candidateVisible,
                "exact_match_is_normal_before_space");
            key(VK_SPACE, "valid_selection_space");
            check(state.candidateVisible && !state.compositionError,
                "candidate_mode_has_no_error");
            key(cangjie ? 'A' : '1', "alternate_selection_key");
            check(state.committedText == L"明" && state.compositionText.empty() &&
                !state.compositionError, "selection_clears_error_state");
            key('Q', "root_defined_only_in_keyname");
            check(state.compositionError && state.compositionText ==
                (cangjie ? L"手" : L"Q"), "unused_root_is_error_not_native_text");
            key(VK_BACK, "delete_first_root");
            check(state.compositionText.empty() && !state.compositionError &&
                !engine.CanHandleKey(VK_BACK), "last_backspace_clears_error");
            key('A', "begin_escape_case");
            key('X', "begin_error_case");
            key(VK_ESCAPE, "escape_error");
            check(state.compositionText.empty() && !state.compositionError,
                "escape_clears_error_and_roots");
            for (int index = 0; index < 6; ++index)
                key('X', "six_root_limit_input");
            const std::wstring sixRoots = state.compositionText;
            key('X', "seventh_root_is_consumed");
            check(sixRoots.size() == 6 && state.compositionText == sixRoots &&
                state.compositionError, "six_roots_bounded_without_deletion");
            for (int index = 0; index < 6; ++index)
                key(VK_BACK, "six_roots_can_be_deleted");
            check(state.compositionText.empty() && !state.compositionError,
                "all_six_roots_deleted");
            key('A', "begin_cancel_case");
            key('X', "cancel_error_case");
            check(engine.CancelComposition(&state) && state.compositionText.empty() &&
                !state.compositionError, "cancellation_clears_error");
            key('A', "begin_deactivate_case");
            key('X', "deactivate_error_case");
            engine.Deactivate();
            check(!engine.CanHandleKey('A') && engine.Activate(), "deactivate_resets_input");
            key('A', "reactivation_normal_input");
            check(state.compositionText == a && !state.compositionError,
                "reactivation_does_not_reuse_error");
            key('X', "reload_error_case");
            check(engine.ReloadTable(table), "reload_clears_composition");
            key('A', "reload_normal_input");
            check(state.compositionText == a && !state.compositionError,
                "reload_does_not_reuse_error");
            check(!engine.CanHandleKey('Z') && !engine.CanHandleKey('7'),
                "non_table_letters_and_digits_remain_native");
            state.compositionError = true;
            KeyKeyTSF::SecureClearEngineState(&state);
            check(!state.compositionError && state.compositionText.empty(),
                "secure_state_clear_resets_error");
        }
    }
    std::printf("composition_error_cases=%u failures=%u\n", cases, failures);
    return failures ? 1 : 0;
}
