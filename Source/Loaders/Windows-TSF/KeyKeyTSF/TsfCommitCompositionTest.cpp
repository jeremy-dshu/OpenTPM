// Synthetic documents only. No registered TIP, installed stores or keyboard hook.
#if !defined(OPENTPM_COMMIT_MOCKS_ONLY)
#define wmain ResolverContractTests
#include "TsfInputScopeResolverTest.cpp"
#undef wmain
#include "TsfTextService.h"
#include "TsfFunctionMenu.h"
#include <cstdio>
HINSTANCE g_moduleInstance = nullptr;
volatile LONG g_moduleReferenceCount = 0;
HINSTANCE WINAPI OpenTPMTestShellExecuteW(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT)
{ return reinterpret_cast<HINSTANCE>(33); }
#endif
#include <string>
#include <vector>

namespace
{
    class CommitContext;
    class CommitRange final : public ITfRange
    {
    public:
        CommitRange(CommitContext* owner, LONG first, LONG last)
            : context(owner), start(first), end(last) {}
        ULONG references = 1;
        CommitContext* context;
        LONG start, end;
        STDMETHODIMP QueryInterface(REFIID, void** output) override { *output = nullptr; return E_NOINTERFACE; }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override { const ULONG left = --references; if (!left) delete this; return left; }
        STDMETHODIMP GetText(TfEditCookie, DWORD, WCHAR*, ULONG, ULONG*) override { return E_NOTIMPL; }
        STDMETHODIMP SetText(TfEditCookie, DWORD, const WCHAR*, LONG) override;
        STDMETHODIMP GetFormattedText(TfEditCookie, IDataObject**) override { return E_NOTIMPL; }
        STDMETHODIMP GetEmbedded(TfEditCookie, REFGUID, REFIID, IUnknown**) override { return E_NOTIMPL; }
        STDMETHODIMP InsertEmbedded(TfEditCookie, DWORD, IDataObject*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftStart(TfEditCookie, LONG, LONG*, const TF_HALTCOND*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftEnd(TfEditCookie, LONG, LONG*, const TF_HALTCOND*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftStartToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftEndToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftStartRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftEndRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP IsEmpty(TfEditCookie, BOOL* output) override { *output = start == end; return S_OK; }
        STDMETHODIMP Collapse(TfEditCookie, TfAnchor anchor) override
        { if (anchor == TF_ANCHOR_END) start = end; else end = start; return S_OK; }
        STDMETHODIMP IsEqualStart(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP IsEqualEnd(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP CompareStart(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
        STDMETHODIMP CompareEnd(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
        STDMETHODIMP AdjustForInsert(TfEditCookie, ULONG, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP GetGravity(TfGravity*, TfGravity*) override { return E_NOTIMPL; }
        STDMETHODIMP SetGravity(TfEditCookie, TfGravity, TfGravity) override { return E_NOTIMPL; }
        STDMETHODIMP Clone(ITfRange** output) override { *output = new CommitRange(context, start, end); return S_OK; }
        STDMETHODIMP GetContext(ITfContext**) override;
    };

    class CommitComposition final : public ITfComposition
    {
    public:
        CommitComposition(CommitContext* owner, CommitRange* source, ITfCompositionSink* callback);
        ~CommitComposition();
        ULONG references = 1;
        CommitContext* context;
        CommitRange* range;
        ITfCompositionSink* sink;
        bool ended = false;
        STDMETHODIMP QueryInterface(REFIID, void** output) override { *output = nullptr; return E_NOINTERFACE; }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override { const ULONG left = --references; if (!left) delete this; return left; }
        STDMETHODIMP GetRange(ITfRange** output) override { *output = range; range->AddRef(); return S_OK; }
        STDMETHODIMP ShiftStart(TfEditCookie, ITfRange*) override { return E_NOTIMPL; }
        STDMETHODIMP ShiftEnd(TfEditCookie, ITfRange*) override { return E_NOTIMPL; }
        STDMETHODIMP EndComposition(TfEditCookie) override;
    };

    class CommitContext : public FakeContext, public ITfInsertAtSelection, public ITfContextComposition
    {
    public:
        CommitContext() { property.inputScope.count = 1; }
        std::wstring document = L"Existing document";
        LONG caret = static_cast<LONG>(document.size());
        LONG selectedEnd = caret;
        HRESULT startResult = S_OK, textResult = S_OK, cursorResult = S_OK, endResult = S_OK;
        bool nullComposition = false, notifyEnd = false, refuseFirstWrite = false;
        unsigned queries = 0, starts = 0, inserts = 0, emptyWrites = 0, ends = 0;
        unsigned writeRequests = 0, liveCompositions = 0;
        bool queriedWithoutText = true, startedEmpty = true;
        bool holdAsync = false;
        HRESULT asyncRequest = S_OK, asyncResult = TF_S_ASYNC;
        std::vector<ITfEditSession*> pending;
        CommitComposition* active = nullptr;
        TfEditCookie lastEndCookie = TF_INVALID_COOKIE;
        std::vector<std::string> trace;
        HRESULT RunNextEnd()
        {
            if (pending.empty()) return E_FAIL;
            ITfEditSession* session = pending.front();
            pending.erase(pending.begin());
            const HRESULT result = session->DoEditSession(kReadCookie + 1);
            session->Release();
            return result;
        }
        STDMETHODIMP QueryInterface(REFIID iid, void** output) override
        {
            if (iid == IID_ITfInsertAtSelection) *output = static_cast<ITfInsertAtSelection*>(this);
            else if (iid == IID_ITfContextComposition) *output = static_cast<ITfContextComposition*>(this);
            else return FakeContext::QueryInterface(iid, output);
            AddRef(); return S_OK;
        }
        STDMETHODIMP_(ULONG) AddRef() override { return FakeContext::AddRef(); }
        STDMETHODIMP_(ULONG) Release() override { return FakeContext::Release(); }
        STDMETHODIMP InsertTextAtSelection(TfEditCookie, DWORD flags, const WCHAR* text,
            LONG length, ITfRange** output) override
        {
            ++queries; trace.push_back("query");
            queriedWithoutText &= flags == TF_IAS_QUERYONLY && text == nullptr && length == 0;
            *output = nullptr;
            if (!queriedWithoutText) return E_INVALIDARG;
            *output = new CommitRange(this, caret, selectedEnd);
            return S_OK;
        }
        STDMETHODIMP InsertEmbeddedAtSelection(TfEditCookie, DWORD, IDataObject*, ITfRange**) override
        { return E_NOTIMPL; }
        STDMETHODIMP StartComposition(TfEditCookie, ITfRange* source,
            ITfCompositionSink* sink, ITfComposition** output) override
        {
            ++starts; trace.push_back("start"); *output = nullptr;
            auto range = static_cast<CommitRange*>(source);
            startedEmpty &= range->start == range->end;
            if (FAILED(startResult)) return startResult;
            if (holdAsync && active) return TF_E_LOCKED;
            if (!nullComposition) *output = active = new CommitComposition(this, range, sink);
            return S_OK;
        }
        STDMETHODIMP EnumCompositions(IEnumITfCompositionView**) override { return E_NOTIMPL; }
        STDMETHODIMP FindComposition(TfEditCookie, ITfRange*, IEnumITfCompositionView**) override { return E_NOTIMPL; }
        STDMETHODIMP TakeOwnership(TfEditCookie, ITfCompositionView*, ITfCompositionSink*, ITfComposition**) override
        { return E_NOTIMPL; }
        STDMETHODIMP SetSelection(TfEditCookie, ULONG count, const TF_SELECTION* selection) override
        {
            trace.push_back("cursor");
            if (FAILED(cursorResult)) return cursorResult;
            if (count != 1) return E_INVALIDARG;
            auto range = static_cast<CommitRange*>(selection->range);
            caret = range->start; selectedEnd = range->end;
            return S_OK;
        }
        STDMETHODIMP RequestEditSession(TfClientId client, ITfEditSession* session,
            DWORD flags, HRESULT* result) override
        {
            if ((flags & TF_ES_READWRITE) != TF_ES_READWRITE)
                return FakeContext::RequestEditSession(client, session, flags, result);
            ++writeRequests;
            if (holdAsync && (flags & TF_ES_ASYNC)) {
                if (flags != (TF_ES_ASYNC | TF_ES_READWRITE)) return E_INVALIDARG;
                *result = asyncResult;
                if (SUCCEEDED(asyncRequest) && asyncResult == TF_S_ASYNC) {
                    session->AddRef();
                    pending.push_back(session);
                }
                return asyncRequest;
            }
            if (refuseFirstWrite && writeRequests == 1 && (flags & TF_ES_SYNC)) {
                *result = TF_E_SYNCHRONOUS; return S_OK;
            }
            *result = session->DoEditSession(kReadCookie); return S_OK;
        }
    };

    STDMETHODIMP CommitRange::SetText(TfEditCookie, DWORD, const WCHAR* text, LONG length)
    {
        if (FAILED(context->textResult)) return context->textResult;
        ++context->inserts;
        if (!length) ++context->emptyWrites;
        context->trace.push_back("write");
        context->document.replace(start, end - start, text, static_cast<size_t>(length));
        end = start + length;
        return S_OK;
    }
    STDMETHODIMP CommitRange::GetContext(ITfContext** output)
    { *output = static_cast<ITfContext*>(context); context->AddRef(); return S_OK; }
    CommitComposition::CommitComposition(CommitContext* owner, CommitRange* source,
        ITfCompositionSink* callback) : context(owner), range(source), sink(callback)
    { range->AddRef(); if (sink) sink->AddRef(); ++context->liveCompositions; }
    CommitComposition::~CommitComposition()
    {
        if (context->active == this) context->active = nullptr;
        range->Release(); if (sink) sink->Release(); --context->liveCompositions;
    }
    STDMETHODIMP CommitComposition::EndComposition(TfEditCookie cookie)
    {
        ++context->ends; context->trace.push_back("end");
        context->lastEndCookie = cookie;
        if (ended) return E_UNEXPECTED;
        if (SUCCEEDED(context->endResult)) {
            ended = true;
            if (context->active == this) context->active = nullptr;
        }
        if (context->notifyEnd && sink) sink->OnCompositionTerminated(cookie, this);
        return context->endResult;
    }
}

#if !defined(OPENTPM_COMMIT_MOCKS_ONLY)
struct KeyKeyTextServiceTestAccess
{
    static KeyKeyTextService* Create(CommitContext* context)
    {
        auto service = new KeyKeyTextService();
        service->SetFocusedContext(context); service->m_isActive = TRUE;
        service->m_activeEngine = KeyKeyTextService::ActiveEngine::Cin;
        if (!service->m_cinEngine.ReloadTable(L"%ename Test\n%selkey 1234567890\n%keyname begin\na A\n%keyname end\n%chardef begin\na Synthetic\n%chardef end\n") ||
            !service->m_cinEngine.Activate()) { Destroy(service); return nullptr; }
        return service;
    }
    static void Destroy(KeyKeyTextService* service)
    { service->SetFocusedContext(nullptr); service->m_isActive = FALSE; service->Release(); }
    static HRESULT Commit(KeyKeyTextService* service, CommitContext* context, const wchar_t* text, bool* accepted)
    { return service->CommitText(kReadCookie, context, text, accepted); }
    static HRESULT Request(KeyKeyTextService* service, CommitContext* context, bool* accepted)
    { service->m_state.committedText = L"Synthetic"; return service->RequestCompositionUpdate(context, false, accepted); }
    static unsigned Generation(KeyKeyTextService* service) { return service->m_stateGeneration; }
    static bool NoComposition(KeyKeyTextService* service) { return service->m_composition == nullptr; }
    static void UseFirefox(KeyKeyTextService* service) { service->m_deferFirefoxCandidateEnd = true; }
    static void Focus(KeyKeyTextService* service, CommitContext* context) { service->SetFocusedContext(context); }
    static bool Select(KeyKeyTextService* service, CommitContext* context)
    {
        service->m_cinEngine.HandleKey('a', 0, &service->m_state);
        service->m_cinEngine.HandleKey(VK_SPACE, 0, &service->m_state);
        BOOL eaten = FALSE;
        return service->OnKeyDown(context, '1', 0, &eaten) == S_OK && eaten;
    }
};

int wmain()
{
    using Access = KeyKeyTextServiceTestAccess;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) return 2;
    g_moduleInstance = GetModuleHandleW(nullptr);
    wchar_t temporary[MAX_PATH] = {};
    if (!GetTempPathW(MAX_PATH, temporary)) return 2;
    const std::wstring suffix = std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    const std::wstring directory = std::wstring(temporary) + L"CommitTest-" + suffix;
    const std::wstring registry = L"Software\\OpenTPM\\Tests\\Commit-" + suffix;
    HKEY settings = nullptr; DWORD disposition = 0;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, registry.c_str(), 0, nullptr, 0,
        KEY_QUERY_VALUE | KEY_SET_VALUE | DELETE | KEY_WOW64_64KEY, nullptr, &settings,
        &disposition) != ERROR_SUCCESS || disposition != REG_CREATED_NEW_KEY) return 2;
    KeyKeyTSF::CinTableStorage::SetTestManagedDirectory(directory + L"\\Tables");
    KeyKeyTSF::FunctionMenu::SetTestSettingsKey(registry);
    BYTE previousKeyboard[256] = {}, keyboard[256] = {};
    if (!GetKeyboardState(previousKeyboard) || !SetKeyboardState(keyboard)) return 2;
    unsigned cases = 0, failures = 0;
    const auto check = [&](bool passed, const char* name) {
        ++cases; if (!passed) ++failures; std::printf("case=%s passed=%d\n", name, passed);
    };
    {
        CommitContext context; auto service = Access::Create(&context); if (!service) return 2;
        const auto original = context.document; bool accepted = false;
        check(SUCCEEDED(Access::Commit(service, &context, L"\x65e5", &accepted)) && accepted,
            "first_confirmed_character_is_accepted");
        check(SUCCEEDED(Access::Commit(service, &context, L"\x6708", &accepted)) &&
            context.document == original + L"\x65e5\x6708" && context.caret == static_cast<LONG>(context.document.size()),
            "second_commit_preserves_both_characters_and_right_hand_caret");
        check(context.trace == std::vector<std::string>{"query","start","write","cursor","end","query","start","write","cursor","end"} &&
            context.startedEmpty && context.queriedWithoutText && context.emptyWrites == 0 && context.liveCompositions == 0,
            "empty_query_ranges_and_explicit_lifecycle_do_not_write_roots");
        Access::Destroy(service);
    }
    {
        CommitContext context; context.notifyEnd = true; auto service = Access::Create(&context); if (!service) return 2;
        const unsigned generation = Access::Generation(service); bool accepted = false;
        check(SUCCEEDED(Access::Commit(service, &context, L"Synthetic", &accepted)) && accepted &&
            Access::Generation(service) == generation && Access::NoComposition(service) &&
            context.ends == 1 && context.emptyWrites == 0,
            "synchronous_end_callback_does_not_cancel_confirmed_text_or_clear_engine");
        Access::Destroy(service);
    }
    {
        CommitContext context; context.document = L"ABCD"; context.caret = 1; context.selectedEnd = 3;
        auto service = Access::Create(&context); if (!service) return 2; bool accepted = false;
        check(SUCCEEDED(Access::Commit(service, &context, L"\xd840\xdc00", &accepted)) && accepted &&
            context.document == L"A\xd840\xdc00" L"D" && context.caret == 3 && context.selectedEnd == 3,
            "selection_is_replaced_once_and_surrogate_pair_caret_collapses_to_actual_end");
        Access::Destroy(service);
    }
    for (bool nullComposition : {false, true}) {
        CommitContext context; context.startResult = nullComposition ? S_OK : E_FAIL;
        context.nullComposition = nullComposition; auto service = Access::Create(&context); if (!service) return 2;
        const auto original = context.document; bool accepted = true;
        check(FAILED(Access::Commit(service, &context, L"Synthetic", &accepted)) && !accepted &&
            context.document == original && context.inserts == 0 && context.ends == 0,
            nullComposition ? "null_composition_never_writes" : "start_failure_never_writes");
        Access::Destroy(service);
    }
    {
        CommitContext context; context.textResult = E_FAIL; auto service = Access::Create(&context); if (!service) return 2;
        const auto original = context.document; bool accepted = true;
        check(FAILED(Access::Commit(service, &context, L"Synthetic", &accepted)) && !accepted &&
            context.document == original && context.ends == 1 && context.liveCompositions == 0,
            "write_failure_still_ends_empty_composition_without_changing_document");
        Access::Destroy(service);
    }
    for (bool cursorFailure : {false, true}) {
        CommitContext context;
        if (cursorFailure) context.cursorResult = TF_E_LOCKED; else context.endResult = TF_E_LOCKED;
        auto service = Access::Create(&context); if (!service) return 2; bool accepted = false;
        const HRESULT result = Access::Request(service, &context, &accepted);
        check(FAILED(result) && accepted && context.inserts == 1 && context.ends == 1 &&
            context.writeRequests == 1 && context.liveCompositions == 0,
            cursorFailure ? "cursor_failure_after_write_is_not_retried" : "end_failure_after_write_is_not_retried");
        Access::Destroy(service);
    }
    {
        CommitContext context; context.refuseFirstWrite = true;
        auto service = Access::Create(&context); if (!service) return 2; bool accepted = false;
        check(SUCCEEDED(Access::Request(service, &context, &accepted)) && accepted &&
            context.inserts == 1 && context.writeRequests == 2,
            "refused_unexecuted_sync_session_can_fall_back_once");
        Access::Destroy(service);
    }
    for (bool cursorFailure : {false, true}) {
        CommitContext context;
        if (cursorFailure) context.cursorResult = E_FAIL; else context.endResult = E_FAIL;
        auto service = Access::Create(&context); if (!service) return 2;
        check(Access::Select(service, &context) && context.inserts == 1 && context.ends == 1,
            cursorFailure ? "cursor_partial_success_keeps_selection_key_eaten" : "end_partial_success_keeps_selection_key_eaten");
        Access::Destroy(service);
    }
    {
        CommitContext context; context.holdAsync = true; context.notifyEnd = true;
        auto service = Access::Create(&context); if (!service) return 2;
        Access::UseFirefox(service);
        const auto original = context.document;
        check(Access::Select(service, &context) && context.pending.size() == 1 &&
            context.trace == std::vector<std::string>{"query","start","write","cursor"} &&
            context.document == original + L"Synthetic" && context.caret == static_cast<LONG>(context.document.size()),
            "firefox_candidate_written_once_before_end_in_separate_session");
        check(SUCCEEDED(context.RunNextEnd()) && context.ends == 1 &&
            context.lastEndCookie == kReadCookie + 1 && !context.active && !context.liveCompositions &&
            context.inserts == 1 && !context.emptyWrites,
            "deferred_end_uses_new_write_cookie_and_never_edits_text_or_selection");
        Access::Destroy(service);
    }
    {
        CommitContext context; context.holdAsync = true;
        auto service = Access::Create(&context); if (!service) return 2;
        Access::UseFirefox(service);
        const auto original = context.document;
        const bool selectedTwice = Access::Select(service, &context) && Access::Select(service, &context);
        check(selectedTwice && context.pending.size() == 2 && context.ends == 1 &&
            context.document == original + L"SyntheticSynthetic", "fast_second_commit_finishes_only_previous_composition");
        check(SUCCEEDED(context.RunNextEnd()) && context.active && context.ends == 1 &&
            SUCCEEDED(context.RunNextEnd()) && !context.active && context.ends == 2 && !context.emptyWrites,
            "late_first_end_cannot_close_second_composition");
        Access::Destroy(service);
    }
    {
        CommitContext first, second; first.holdAsync = true;
        auto service = Access::Create(&first); if (!service) return 2;
        Access::UseFirefox(service);
        const auto untouched = second.document;
        Access::Select(service, &first);
        Access::Focus(service, &second);
        Access::Destroy(service);
        check(SUCCEEDED(first.RunNextEnd()) && first.ends == 1 && first.inserts == 1 && !first.emptyWrites &&
            second.document == untouched && second.trace.empty() && !first.liveCompositions,
            "focus_change_and_service_release_end_original_composition_only");
    }
    for (const bool methodFailure : {false, true}) {
        CommitContext context; context.holdAsync = true;
        if (methodFailure) context.asyncRequest = E_FAIL; else context.asyncResult = TF_E_LOCKED;
        auto service = Access::Create(&context); if (!service) return 2;
        Access::UseFirefox(service);
        check(Access::Select(service, &context) && context.writeRequests == 2 && context.pending.empty() &&
            context.ends == 1 && context.lastEndCookie == kReadCookie && context.inserts == 1 && !context.active,
            methodFailure ? "queue_request_failure_finishes_without_reinsertion" :
                "refused_queue_result_finishes_without_reinsertion");
        Access::Destroy(service);
    }
    {
        CommitContext context; context.holdAsync = true;
        auto service = Access::Create(&context); if (!service) return 2;
        Access::UseFirefox(service);
        Access::Select(service, &context);
        if (auto hostTerminated = context.active) {
            hostTerminated->AddRef();
            hostTerminated->ended = true;
            context.active = nullptr;
            service->OnCompositionTerminated(kReadCookie, hostTerminated);
            hostTerminated->Release();
        }
        check(SUCCEEDED(context.RunNextEnd()) && !context.ends && !context.liveCompositions &&
            context.inserts == 1 && !context.emptyWrites, "host_termination_makes_late_end_harmless");
        Access::Destroy(service);
    }
    {
        CommitContext context; context.holdAsync = true;
        auto service = Access::Create(&context); if (!service) return 2;
        Access::UseFirefox(service);
        Access::Select(service, &context);
        context.endResult = TF_E_LOCKED;
        const HRESULT firstEnd = context.RunNextEnd();
        context.endResult = S_OK;
        check(FAILED(firstEnd) && Access::Select(service, &context) && SUCCEEDED(context.RunNextEnd()) &&
            context.inserts == 2 && context.ends == 3 && context.active == nullptr,
            "failed_deferred_end_can_finish_at_next_write_without_replaying_text");
        Access::Destroy(service);
    }
    {
        CommitContext context; context.holdAsync = true;
        auto service = Access::Create(&context); if (!service) return 2;
        Access::UseFirefox(service);
        bool accepted = false;
        check(SUCCEEDED(Access::Request(service, &context, &accepted)) && accepted &&
            context.pending.empty() && context.ends == 1 && context.inserts == 1,
            "direct_output_keeps_original_single_session");
        Access::Destroy(service);
    }
    SetKeyboardState(previousKeyboard);
    RegCloseKey(settings);
    check(RegDeleteKeyExW(HKEY_CURRENT_USER, registry.c_str(), KEY_WOW64_64KEY, 0) == ERROR_SUCCESS,
        "only_owned_test_settings_are_removed");
    check(GetFileAttributesW(directory.c_str()) == INVALID_FILE_ATTRIBUTES,
        "no_table_files_or_live_stores_are_written");
    CoUninitialize();
    std::printf("commit_composition_cases=%u failures=%u\n", cases, failures);
    return failures ? 1 : 0;
}
#endif
