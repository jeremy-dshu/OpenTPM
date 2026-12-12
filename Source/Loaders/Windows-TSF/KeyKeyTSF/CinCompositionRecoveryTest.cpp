// Recovery uses synthetic tables only; no import or installed DPAPI store.
#include "CinTableEngine.h"
#include "CinTableStorage.h"
#include <cstdio>
#include <initializer_list>

namespace KeyKeyTSF
{
    bool CinTableStorage::GetManagedTablePath(std::wstring*) { return false; }
    bool CinTableStorage::ImportTable(const wchar_t*) { return false; }
    bool CinTableStorage::ReadManagedTable(std::wstring*, CinTableRevision*) { return false; }
}

int main()
{
    using namespace KeyKeyTSF;
    unsigned cases = 0, failures = 0;
    const auto check = [&](bool passed, const char* name) {
        ++cases;
        if (!passed) ++failures;
        std::printf("case=%s passed=%d\n", name, passed);
    };
    for (bool named : { false, true }) {
        for (bool nativeCancellation : { false, true }) {
            const std::wstring table = L"%ename Synthetic\n%selkey 1234567890\n%keyname begin\n" +
                std::wstring(named ? L"a 日月\nb 月\nx 難\ny 卜\nq 手\nd 大\nz 竹\n" :
                    L"a A\nb B\nx X\ny Y\nq Q\nd D\nz Z\n") +
                L"%keyname end\n%direct begin\ndz Direct\n%direct end\n"
                L"%chardef begin\nab 明\naxz 字\n%chardef end\n";
            CinTableEngine engine;
            EngineState state;
            engine.SetDeleteCompositionOnError(nativeCancellation);
            check(engine.ReloadTable(table) && engine.Activate(), "load_synthetic_table");
            const auto type = [&](const char* code) {
                engine.HandleKey(VK_ESCAPE, 0, &state);
                for (; *code; ++code) engine.HandleKey(*code, 0, &state);
            };
            const std::wstring a = named ? L"日月" : L"A";
            const std::wstring x = named ? L"難" : L"X";
            const std::wstring b = named ? L"月" : L"B";
            type("axy");
            check(state.compositionError && engine.RecoverCompositionError(
                CompositionErrorPolicy::DeleteInvalid, &state) && state.compositionText == a + x &&
                !state.compositionError && !state.candidateVisible && state.committedText.empty(),
                "prefer_removing_one_raw_root_even_when_two_would_also_work");
            type("ayq");
            check(engine.RecoverCompositionError(CompositionErrorPolicy::DeleteInvalid, &state) &&
                state.compositionText == a && !state.compositionError, "remove_exactly_two_raw_roots");
            type("qxy");
            const std::wstring original = state.compositionText;
            check(!engine.RecoverCompositionError(CompositionErrorPolicy::DeleteInvalid, &state) &&
                state.compositionText == original && state.compositionError, "failed_checks_do_not_mutate_roots");
            check(!engine.RecoverCompositionError(CompositionErrorPolicy::Keep, &state) &&
                state.compositionText == original && state.compositionError, "keep_policy_never_changes_roots");
            check(engine.RecoverCompositionError(CompositionErrorPolicy::DeleteAll, &state) &&
                state.compositionText.empty() && !state.compositionError && state.committedText.empty(),
                "clear_all_only_clears_uncommitted_engine_roots");
            type("q");
            check(!engine.RecoverCompositionError(CompositionErrorPolicy::DeleteInvalid, &state) &&
                !state.compositionText.empty() && state.compositionError, "empty_string_is_not_a_table_prefix");
            type("abx");
            check(engine.RecoverCompositionError(CompositionErrorPolicy::DeleteInvalid, &state) &&
                state.compositionText == a + b && !state.candidateVisible && state.committedText.empty(),
                "restore_exact_entry_without_automatic_commit");
            check(engine.HandleKey(VK_SPACE, 0, &state) && state.candidateVisible &&
                engine.HandleKey('1', 0, &state) && state.committedText == L"明",
                "recovered_entry_keeps_space_and_selection_semantics");
            type("dq");
            check(engine.RecoverCompositionError(CompositionErrorPolicy::DeleteInvalid, &state) &&
                state.compositionText == (named ? L"大" : L"D") && !state.compositionError,
                "direct_mapping_prefix_is_accepted");
            check(engine.HandleKey('z', 0, &state) && engine.HandleKey(VK_SPACE, 0, &state) &&
                state.committedText == L"Direct", "recovered_direct_prefix_still_commits_on_space");
            type("aqxxxx");
            const std::wstring six = state.compositionText;
            check(!engine.RecoverCompositionError(CompositionErrorPolicy::DeleteInvalid, &state) &&
                state.compositionText == six && state.compositionError, "never_guess_by_deleting_more_than_two");
            type("ab");
            check(!engine.RecoverCompositionError(CompositionErrorPolicy::DeleteAll, &state) &&
                state.compositionText == a + b && !state.compositionError, "valid_composition_is_never_deleted");
            type("aq");
            engine.Deactivate();
            check(!engine.RecoverCompositionError(CompositionErrorPolicy::DeleteAll, &state),
                "inactive_engine_rejects_recovery");
            engine.Activate();
            check(engine.DeleteCompositionOnError() == nativeCancellation,
                "new_recovery_preserves_old_native_key_cancellation_setting");
            engine.UnloadTable();
            check(!engine.RecoverCompositionError(CompositionErrorPolicy::DeleteAll, &state),
                "unloaded_engine_rejects_recovery");
        }
    }
    std::printf("cases=%u failures=%u\n", cases, failures);
    return failures ? 1 : 0;
}
