// Hidden synthetic TSF contexts/windows only. No installed TIP or keyboard hook.
#define wmain ResolverContractTests
#include "TsfInputScopeResolverTest.cpp"
#undef wmain
#include "TsfTextService.h"
#include "PopupPlacement.h"
#include "TsfFunctionMenu.h"
#include <cstdio>
#include <vector>
#define OPENTPM_COMMIT_MOCKS_ONLY
#include "TsfCommitCompositionTest.cpp"
#undef OPENTPM_COMMIT_MOCKS_ONLY

HINSTANCE g_moduleInstance = nullptr;
volatile LONG g_moduleReferenceCount = 0;
HINSTANCE WINAPI OpenTPMTestShellExecuteW(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT)
{ return reinterpret_cast<HINSTANCE>(33); }

namespace
{
    unsigned cases = 0, failures = 0, soundCalls = 0;
    void Check(bool passed, const char* name)
    {
        ++cases;
        if (!passed) ++failures;
        std::printf("case=%s passed=%d\n", name, passed);
    }
    void RecordSound(const std::wstring&) { ++soundCalls; }

    class TestView final : public ITfContextView
    {
    public:
        ULONG references = 1;
        HRESULT anchorResult = S_OK;
        RECT caret = { 80, 80, 81, 100 }, document = {};
        HWND owner = nullptr;
        STDMETHODIMP QueryInterface(REFIID iid, void** output) override
        {
            *output = nullptr;
            if (iid != IID_IUnknown && iid != IID_ITfContextView) return E_NOINTERFACE;
            *output = static_cast<ITfContextView*>(this);
            AddRef();
            return S_OK;
        }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override { return --references; }
        STDMETHODIMP GetRangeFromPoint(TfEditCookie, const POINT*, DWORD, ITfRange**) override
        { return E_NOTIMPL; }
        STDMETHODIMP GetTextExt(TfEditCookie, ITfRange*, RECT* bounds, BOOL* clipped) override
        { *bounds = caret; *clipped = FALSE; return anchorResult; }
        STDMETHODIMP GetScreenExt(RECT* output) override
        { *output = document; return IsRectEmpty(&document) ? E_NOTIMPL : S_OK; }
        STDMETHODIMP GetWnd(HWND* output) override { *output = owner; return S_OK; }
    };

    class RecoveryContext final : public CommitContext
    {
    public:
        RecoveryContext() { property.inputScope.count = 1; }
        TestView view;
        bool queueWrites = false;
        bool queueLayouts = false;
        HRESULT writeResult = S_OK;
        HRESULT layoutResult = S_OK;
        UINT writes = 0;
        UINT layoutReads = 0;
        DWORD writeFlags = 0;
        std::vector<ITfEditSession*> pending;
        std::vector<ITfEditSession*> pendingLayouts;
        STDMETHODIMP QueryInterface(REFIID iid, void** output) override
        {
            if (iid == IID_ITfInsertAtSelection) {
                *output = static_cast<ITfInsertAtSelection*>(this);
                AddRef();
                return S_OK;
            }
            return CommitContext::QueryInterface(iid, output);
        }
        STDMETHODIMP_(ULONG) AddRef() override { return FakeContext::AddRef(); }
        STDMETHODIMP_(ULONG) Release() override { return FakeContext::Release(); }
        STDMETHODIMP GetActiveView(ITfContextView** output) override
        { *output = &view; view.AddRef(); return S_OK; }
        STDMETHODIMP RequestEditSession(TfClientId id, ITfEditSession* session, DWORD flags,
            HRESULT* output) override
        {
            if (flags == (TF_ES_ASYNC | TF_ES_READ)) {
                ++layoutReads;
                if (FAILED(layoutResult)) {
                    *output = layoutResult;
                    return S_OK;
                }
                if (queueLayouts) {
                    session->AddRef();
                    pendingLayouts.push_back(session);
                    *output = TF_S_ASYNC;
                    return S_OK;
                }
            }
            if ((flags & TF_ES_READWRITE) != TF_ES_READWRITE)
                return FakeContext::RequestEditSession(id, session, flags, output);
            ++writes;
            writeFlags = flags;
            if (FAILED(writeResult)) { *output = writeResult; return writeResult; }
            if (queueWrites) {
                if (flags & TF_ES_SYNC) { *output = TF_E_SYNCHRONOUS; return S_OK; }
                session->AddRef();
                pending.push_back(session);
                *output = TF_S_ASYNC;
                return S_OK;
            }
            *output = session->DoEditSession(kReadCookie);
            return S_OK;
        }
        STDMETHODIMP InsertEmbeddedAtSelection(TfEditCookie, DWORD, IDataObject*, ITfRange**) override
        { return E_NOTIMPL; }
        void CompletePending()
        {
            while (!pending.empty()) {
                ITfEditSession* session = pending.front();
                pending.erase(pending.begin());
                session->DoEditSession(kReadCookie);
                session->Release();
            }
        }
        void CompleteLayouts()
        {
            while (!pendingLayouts.empty()) {
                ITfEditSession* session = pendingLayouts.front();
                pendingLayouts.erase(pendingLayouts.begin());
                session->DoEditSession(kReadCookie);
                session->Release();
            }
        }
    };
}

namespace KeyKeyTSF
{
    struct CompositionHintWindowTestAccess
    {
        static ULONGLONG Deadline(const CompositionHintWindow& hint)
        { return hint.m_errorRecoveryDeadline; }
        static void TimerMessage(CompositionHintWindow& hint)
        { if (hint.m_window) SendMessageW(hint.m_window, WM_TIMER, 1, 0); }
        static void MakeDue(CompositionHintWindow& hint)
        { if (hint.m_errorRecoveryDeadline) hint.m_errorRecoveryDeadline = GetTickCount64(); }
        static bool Error(const CompositionHintWindow& hint) { return hint.m_compositionError; }
        static bool Hidden(const CompositionHintWindow& hint)
        { return !hint.m_window || !IsWindowVisible(hint.m_window); }
        static bool Bounds(const CompositionHintWindow& hint, RECT* bounds)
        { return hint.m_window && GetWindowRect(hint.m_window, bounds); }
        static bool ShowOnPrivateDesktop(const CompositionHintWindow& hint)
        {
            if (!hint.m_window) return false;
            ShowWindow(hint.m_window, SW_SHOWNOACTIVATE);
            return IsWindowVisible(hint.m_window) != FALSE;
        }
    };
}

struct KeyKeyTextServiceTestAccess
{
    static KeyKeyTextService* Create(RecoveryContext* context)
    {
        auto service = new KeyKeyTextService();
        service->SetFocusedContext(context);
        service->m_isActive = TRUE;
        service->m_activeEngine = KeyKeyTextService::ActiveEngine::Cin;
        if (!service->m_cinEngine.ReloadTable(
            L"%ename Synthetic\n%selkey 1234567890\n%keyname begin\na A\nb B\nx X\ny Y\nq Q\n"
            L"%keyname end\n%chardef begin\nab Candidate\n%chardef end\n") ||
            !service->m_cinEngine.Activate()) { Destroy(service); return nullptr; }
        return service;
    }
    static void Destroy(KeyKeyTextService* service)
    {
        service->SetFocusedContext(nullptr);
        service->m_isActive = FALSE;
        service->Release();
    }
    static bool Pending(KeyKeyTextService* service) { return service->m_errorRecoveryPending; }
    static KeyKeyTSF::EngineState State(KeyKeyTextService* service) { return service->m_state; }
    static KeyKeyTSF::CompositionHintWindow& Hint(KeyKeyTextService* service)
    { return service->m_compositionHintWindow; }
    static unsigned Generation(KeyKeyTextService* service) { return service->m_stateGeneration; }
    static HRESULT Apply(KeyKeyTextService* service, RecoveryContext* context,
        const KeyKeyTSF::EngineState& state, unsigned generation)
    { return service->ApplyEngineState(kReadCookie, context, state, generation); }
    static void Present(KeyKeyTextService* service, RecoveryContext* context)
    { Apply(service, context, service->m_state, service->m_stateGeneration); }
    static void Seed(KeyKeyTextService* service, RecoveryContext* context, const char* code)
    {
        service->ClearEngineState();
        service->m_cinEngine.HandleKey(VK_ESCAPE, 0, &service->m_state);
        service->m_cinEngine.Activate();
        for (; *code; ++code) service->m_cinEngine.HandleKey(*code, 0, &service->m_state);
        Present(service, context);
    }
    static void Expire(KeyKeyTextService* service)
    {
        KeyKeyTSF::CompositionHintWindowTestAccess::MakeDue(Hint(service));
        KeyKeyTSF::CompositionHintWindowTestAccess::TimerMessage(Hint(service));
    }
    static bool Gate(KeyKeyTextService* service, WPARAM key)
    { return service->DiscardErrorRecoveryKey(key); }
    static void Focus(KeyKeyTextService* service, ITfContext* context) { service->SetFocusedContext(context); }
    static void Invalidate(KeyKeyTextService* service) { ++service->m_stateGeneration; }
    static void Clear(KeyKeyTextService* service) { service->ClearEngineState(); }
    static void UiLess(KeyKeyTextService* service, bool enabled) { service->m_isUiLessMode = enabled; }
    static bool HintCleared(KeyKeyTextService* service)
    { return KeyKeyTSF::CompositionHintWindowTestAccess::Hidden(service->m_compositionHintWindow) &&
        service->m_nativePopup == KeyKeyTextService::NativePopup::Candidate; }
    static bool CandidateBounds(KeyKeyTextService* service, RECT* bounds)
    { return service->m_candidateWindow.GetBounds(bounds); }
    static bool RecheckPending(KeyKeyTextService* service)
    { return service->m_popupRecheckDeadline != 0; }
    static ULONGLONG RecheckDeadline(KeyKeyTextService* service)
    { return service->m_popupRecheckDeadline; }
    static bool Compensating(KeyKeyTextService* service)
    { return service->m_popupLocation.state == KeyKeyTSF::PopupLocationState::Compensating; }
    static void Mouse(UINT message)
    {
        MOUSEHOOKSTRUCT mouse = {};
        KeyKeyTextService::PopupMouseProc(HC_ACTION, message, reinterpret_cast<LPARAM>(&mouse));
    }
    static unsigned Rechecks(KeyKeyTextService* service)
    { return service->m_popupRechecks; }
    static void FireRecheck(KeyKeyTextService* service)
    {
        if (service->m_popupRecheckDeadline)
            service->m_popupRecheckDeadline = GetTickCount64();
        if (service->m_popupRecheckWindow)
            SendMessageW(service->m_popupRecheckWindow, WM_TIMER, 1, 0);
    }
};

namespace
{
    using Access = KeyKeyTextServiceTestAccess;
    using HintAccess = KeyKeyTSF::CompositionHintWindowTestAccess;
    using KeyKeyTSF::CompositionErrorPolicy;
    bool Input(KeyKeyTextService* service, RecoveryContext* context, WPARAM key)
    {
        BOOL tested = FALSE, eaten = FALSE;
        return service->OnTestKeyDown(context, key, 0, &tested) == S_OK && tested &&
            service->OnKeyDown(context, key, 0, &eaten) == S_OK && eaten;
    }
    bool PumpRecovery(KeyKeyTextService* service)
    {
        const ULONGLONG limit = GetTickCount64() + 3000;
        while (Access::Pending(service) && GetTickCount64() < limit) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
            MSG message = {};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                DispatchMessageW(&message);
        }
        return !Access::Pending(service);
    }
}

namespace
{
    void CheckPopupCompensation()
    {
        RecoveryContext context;
        context.view.document = { 30, 30, 580, 440 };
        context.view.caret = { 118, 120, 119, 142 };
        auto service = Access::Create(&context);
        if (!service) { Check(false, "create_compensation_service"); return; }
        Access::Seed(service, &context, "ab");
        Check(Input(service, &context, VK_SPACE) && Input(service, &context, VK_RETURN),
            "commit_from_known_position");
        context.view.caret = {};
        service->OnLayoutChange(&context, TF_LC_CHANGE, &context.view);
        RECT hint = {}, candidate = {};
        Check(Input(service, &context, 'A') && HintAccess::Bounds(Access::Hint(service), &hint) &&
            hint.left == 118 && hint.bottom == 120 && Access::RecheckPending(service),
            "first_missing_caret_after_commit_keeps_hint_and_rechecks");
        const ULONGLONG first = Access::RecheckDeadline(service);
        Access::FireRecheck(service);
        Check(first && Access::RecheckDeadline(service) == first + 80,
            "second_deadline_is_160_from_first_failure");
        Check(Input(service, &context, 'B') && Input(service, &context, VK_SPACE) &&
            Access::CandidateBounds(service, &candidate) && candidate.left == 118 &&
            Access::Rechecks(service) == 1 && Access::RecheckDeadline(service) == first + 80,
            "space_does_not_restart_compensation_or_retry_budget");
        context.view.caret = { 146, 120, 147, 142 };
        const UINT writes = context.writes;
        Access::FireRecheck(service);
        Check(Access::CandidateBounds(service, &candidate) && candidate.left == 146 &&
            !Access::RecheckPending(service) && context.writes == writes,
            "fresh_caret_replaces_compensation_without_replaying_commit");

        Input(service, &context, VK_RETURN);
        context.view.caret = {};
        Input(service, &context, 'A');
        Check(Access::Compensating(service), "next_commit_reuses_new_real_position");
        RECT heldHint = {};
        HintAccess::Bounds(Access::Hint(service), &heldHint);
        const UINT readsBeforeIdle = context.layoutReads;
        Access::FireRecheck(service);
        Access::FireRecheck(service);
        Access::FireRecheck(service);
        Check(!Access::RecheckPending(service) && Access::Compensating(service) &&
            context.layoutReads == readsBeforeIdle + 2 &&
            HintAccess::Bounds(Access::Hint(service), &hint) && EqualRect(&hint, &heldHint),
            "idle_after_two_reads_keeps_hint_at_original_position");
        Check(Input(service, &context, 'B') && Input(service, &context, VK_SPACE) &&
            Access::Compensating(service) && Access::CandidateBounds(service, &candidate) &&
            candidate.left == 146 && !Access::RecheckPending(service),
            "space_after_both_deadlines_keeps_position_without_new_timer");
        context.view.caret = { 171, 110, 172, 132 };
        service->OnLayoutChange(&context, TF_LC_CHANGE, &context.view);
        Check(Access::CandidateBounds(service, &candidate) && candidate.left == 171 &&
            !Access::Compensating(service) && !Access::RecheckPending(service),
            "layout_still_recovers_after_both_deadlines");

        for (UINT message : { WM_LBUTTONDOWN, WM_RBUTTONDOWN, WM_MOUSEWHEEL, WM_MOUSEHWHEEL,
                              VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN, VK_TAB }) {
            context.view.caret = { 118, 120, 119, 142 };
            Access::Seed(service, &context, "ab");
            Input(service, &context, VK_SPACE);
            Input(service, &context, VK_RETURN);
            context.view.caret = {};
            if (message >= WM_MOUSEFIRST)
                Access::Mouse(message);
            else
                service->OnKeyTraceDown(message, 0);
            Check(Input(service, &context, 'A') && !Access::Compensating(service) &&
                HintAccess::Bounds(Access::Hint(service), &hint) && hint.left == 30,
                "pointer_wheel_navigation_or_tab_invalidates_between_commits");
        }
        context.view.caret = { 118, 120, 119, 142 };
        Access::Seed(service, &context, "ab");
        Input(service, &context, VK_SPACE);
        Input(service, &context, VK_RETURN);
        context.view.caret = {};
        Input(service, &context, 'A');
        Access::Mouse(WM_MOUSEMOVE);
        Access::Present(service, &context);
        Check(Access::Compensating(service), "hover_alone_preserves_compensation");
        Access::FireRecheck(service);
        Access::FireRecheck(service);
        const bool heldBeforeWheel = Access::Compensating(service) && !Access::RecheckPending(service);
        Access::Mouse(WM_MOUSEWHEEL);
        Access::Present(service, &context);
        Check(heldBeforeWheel && !Access::Compensating(service) && HintAccess::Bounds(Access::Hint(service), &hint) &&
            hint.left == 30, "wheel_discards_position_even_after_rechecks_stop");

        context.view.caret = { 118, 120, 119, 142 };
        Access::Seed(service, &context, "ab");
        context.view.caret = {};
        service->OnLayoutChange(&context, TF_LC_CHANGE, &context.view);
        Check(Access::Compensating(service), "unchanged_view_relayout_preserves_visual_anchor");
        context.queueLayouts = true;
        const UINT priorWrites = context.writes;
        Access::FireRecheck(service);
        Access::FireRecheck(service);
        Check(context.pendingLayouts.size() == 1 && !Access::RecheckPending(service) &&
            Access::Compensating(service) && HintAccess::Bounds(Access::Hint(service), &hint) &&
            hint.left == 118, "late_host_retains_hint_with_only_one_pending_read");
        context.CompleteLayouts();
        context.queueLayouts = false;
        Check(Access::Compensating(service) && HintAccess::Bounds(Access::Hint(service), &hint) &&
            hint.left == 118 && !Access::RecheckPending(service),
            "late_invalid_read_leaves_hint_in_place");
        context.view.caret = { 151, 120, 152, 142 };
        service->OnLayoutChange(&context, TF_LC_CHANGE, &context.view);
        Check(HintAccess::Bounds(Access::Hint(service), &hint) && hint.left == 151 &&
            context.writes == priorWrites, "late_valid_layout_restores_position_without_editing");
        context.view.caret = {};
        OffsetRect(&context.view.document, 10, 20);
        service->OnLayoutChange(&context, TF_LC_CHANGE, &context.view);
        Check(!Access::Compensating(service) && HintAccess::Bounds(Access::Hint(service), &hint) &&
            hint.left == 40 && hint.bottom == 460, "moved_viewport_rejects_provisional_coordinates");
        context.view.caret = { 151, 120, 152, 142 };
        service->OnLayoutChange(&context, TF_LC_CHANGE, &context.view);
        Check(Input(service, &context, VK_SPACE), "show_candidates_after_layout_restored");
        context.view.caret = {};
        service->OnLayoutChange(&context, TF_LC_CHANGE, &context.view);
        Check(Access::Compensating(service) && Input(service, &context, VK_RETURN) &&
            Input(service, &context, 'A') && !Access::Compensating(service) &&
            HintAccess::Bounds(Access::Hint(service), &hint) && hint.left == 40,
            "provisional_caret_is_not_reused_after_commit");
        context.view.caret = { 130, 120, 131, 142 };
        Access::Seed(service, &context, "ab");
        Input(service, &context, VK_SPACE);
        Input(service, &context, VK_RETURN);
        Access::Focus(service, nullptr);
        Access::Focus(service, &context);
        context.view.caret = {};
        Check(Input(service, &context, 'A') && !Access::Compensating(service) &&
            HintAccess::Bounds(Access::Hint(service), &hint) && hint.left == 40,
            "focus_loss_discards_position_even_when_returning_to_same_view");
        Access::Destroy(service);
    }

    void CheckPopupPlacement()
    {
        using namespace KeyKeyTSF;
        PopupDpiScope physical(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        RECT work = { -1920, -1080, 0, -40 };
        RECT caret = { -80, -100, -80, -80 };
        Check(CaretFits(caret, &work) && !CaretFits({}, &work), "negative_and_zero_width_caret_but_not_all_zero");
        RECT popup = PlacePopup(caret, work, { 300, 400 }, false, nullptr);
        Check(popup.right == work.right && popup.bottom == caret.top, "candidate_flips_inward_on_negative_monitor");
        popup = PlacePopup(caret, work, { 80, 32 }, true, nullptr);
        Check(popup.bottom == caret.top && popup.top < 0, "hint_stays_on_monitor_above_primary");
        RECT document = { -1500, -950, -300, -100 };
        for (int scale : { 100, 150, 200 }) {
            SIZE size = { 2 * scale, 3 * scale };
            popup = PlacePopup(caret, work, size, false, &document);
            Check(popup.left == document.left && popup.bottom == document.bottom &&
                popup.right - popup.left == size.cx && popup.bottom - popup.top == size.cy,
                "whole_scaled_candidate_docks_inside_document");
        }
        HMONITOR left = reinterpret_cast<HMONITOR>(1);
        HMONITOR main = reinterpret_cast<HMONITOR>(2);
        HMONITOR top = reinterpret_cast<HMONITOR>(3);
        HMONITOR right = reinterpret_cast<HMONITOR>(4);
        std::vector<PopupDisplay> displays = {
            { left, {-1920, 0, 0, 1040}, false, 96, {240, 292} },
            { main, {0, 0, 1920, 1040}, true, 96, {240, 292} },
            { top, {0, -1080, 1920, -40}, false, 144, {360, 438} },
            { right, {1920, 0, 3840, 1040}, false, 192, {480, 584} },
        };
        RECT dock = {};
        auto chosen = ChoosePopupDisplay(displays, {1910, 50, 3500, 990}, main, &dock);
        Check(chosen && chosen->monitor == right && dock.left == 1920,
            "four_displays_ignore_ten_pixel_corner_sliver");
        chosen = ChoosePopupDisplay(displays, {-600, 100, 600, 900}, left, &dock);
        Check(chosen && chosen->monitor == main, "primary_wins_equal_usable_document_area");
        chosen = ChoosePopupDisplay(displays, {1620, 200, 2420, 700}, right, &dock);
        Check(chosen && chosen->monitor == main, "smaller_document_slice_wins_when_only_it_fits_at_dpi");
        chosen = ChoosePopupDisplay(displays, {1870, 100, 2100, 290}, main, &dock);
        Check(chosen && chosen->monitor == right && dock.left == 1920,
            "when_no_document_slice_fits_choose_largest_usable_overlap");
        chosen = ChoosePopupDisplay(displays, {0, -30, 400, -1}, top, &dock);
        Check(chosen && chosen->monitor == top && EqualRect(&dock, &displays[2].work),
            "monitor_gap_or_taskbar_uses_editor_work_area");
        chosen = ChoosePopupDisplay(displays, {}, nullptr, &dock);
        Check(chosen && chosen->monitor == main && EqualRect(&dock, &displays[1].work),
            "unknown_editor_monitor_uses_primary_work_area");
        displays.pop_back();
        chosen = ChoosePopupDisplay(displays, {-10, -900, 1800, -50}, main, &dock);
        Check(chosen && chosen->monitor == top && dock.top < 0,
            "three_display_layout_uses_entire_visible_document_above_primary");

        RecoveryContext context;
        TsfPopupAnchor resolver;
        PopupAnchor location;
        context.view.document = { 30, 30, 580, 440 };
        context.view.caret = {};
        Check(resolver.Resolve(kReadCookie, &context, nullptr, &location) && location.state == PopupLocationState::Fallback &&
            location.caret.left == 30 && location.caret.bottom == 440, "first_zero_rect_uses_document_bottom_left");
        context.view.caret = { 100, 90, 100, 112 };
        Check(resolver.Resolve(kReadCookie, &context, nullptr, &location) && location.state == PopupLocationState::Reliable &&
            EqualRect(&location.caret, &context.view.caret), "exact_caret_precedes_fallback");
        context.view.anchorResult = TF_E_NOLAYOUT;
        context.range.equalityResult = S_OK;
        Check(resolver.Resolve(kReadCookie, &context, nullptr, &location) && location.state == PopupLocationState::Reliable &&
            location.caret.left == 100, "same_insertion_can_keep_recent_caret");
        context.range.equalityResult = E_NOTIMPL;
        Check(resolver.Resolve(kReadCookie, &context, nullptr, &location) && location.state == PopupLocationState::Fallback,
            "range_identity_alone_cannot_prove_same_insertion");
        OffsetRect(&context.view.document, 10, 20);
        Check(resolver.Resolve(kReadCookie, &context, nullptr, &location) && location.state == PopupLocationState::Fallback &&
            location.document.left == 40, "moved_document_rejects_stale_cache");
        context.view.anchorResult = S_OK;
        context.view.caret = { 5, 5, 5, 24 };
        Check(resolver.Resolve(kReadCookie, &context, nullptr, &location) && location.state == PopupLocationState::Fallback,
            "foreign_caret_on_screen_but_outside_editor_is_rejected");
        context.view.document = {};
        context.view.caret = {};
        Check(!resolver.Resolve(kReadCookie, &context, nullptr, &location), "no_invented_desktop_origin");
        context.view.document = { 30, 30, 580, 440 };
        auto service = Access::Create(&context);
        if (!service) { Check(false, "create_synthetic_popup_service"); return; }
        Access::Seed(service, &context, "ab");
        RECT hint = {};
        Check(HintAccess::Bounds(Access::Hint(service), &hint) && hint.left == 30 && hint.bottom == 440,
            "native_hint_docks_inward");
        Check(Access::RecheckPending(service), "document_fallback_arms_delayed_read");
        context.view.caret = { 101, 150, 101, 172 };
        UINT writes = context.writes;
        service->OnLayoutChange(&context, TF_LC_CHANGE, &context.view);
        Check(HintAccess::Bounds(Access::Hint(service), &hint) && hint.left == 101 && hint.bottom == 150 &&
            context.writes == writes && (context.requestedFlags & TF_ES_ASYNC),
            "layout_restores_exact_hint_without_editing_document");
        const UINT readsAfterLayout = context.layoutReads;
        Access::FireRecheck(service);
        Check(!Access::RecheckPending(service) && context.layoutReads == readsAfterLayout,
            "layout_success_cancels_timer_and_queued_timer_message");
        Access::Mouse(WM_LBUTTONDOWN);
        context.view.caret = {};
        service->OnLayoutChange(&context, TF_LC_CHANGE, &context.view);
        Check(HintAccess::ShowOnPrivateDesktop(Access::Hint(service)), "hint_really_visible_before_selection");
        Input(service, &context, VK_SPACE);
        RECT candidate = {};
        Check(Access::HintCleared(service) && Access::CandidateBounds(service, &candidate) &&
            candidate.left == 30 && candidate.bottom == 440, "docked_candidate_has_clear_clickable_rows");
        writes = context.writes;
        context.view.caret = { 105, 100, 105, 126 };
        service->OnLayoutChange(&context, TF_LC_CHANGE, &context.view);
        Check(Access::CandidateBounds(service, &candidate) && candidate.left == 105 && candidate.top == 126 &&
            context.writes == writes, "layout_moves_existing_candidate_without_replaying_commit");

        context.view.anchorResult = TF_E_NOLAYOUT;
        Access::Seed(service, &context, "ab");
        const UINT retryStart = context.layoutReads;
        writes = context.writes;
        // Exercise the actual Windows timer and message pump for the first
        // attempt. Later cases advance the clock guard deterministically.
        const ULONGLONG timerLimit = GetTickCount64() + 3000;
        while (context.layoutReads == retryStart && GetTickCount64() < timerLimit) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
            MSG message = {};
            while (context.layoutReads == retryStart && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                DispatchMessageW(&message);
        }
        Check(Access::Rechecks(service) == 1 && Access::RecheckPending(service) &&
            context.layoutReads == retryStart + 1 && context.writes == writes,
            "first_delayed_read_failure_schedules_one_more");
        context.view.anchorResult = S_OK;
        context.view.caret = { 150, 180, 150, 202 };
        Access::FireRecheck(service);
        Check(context.layoutReads == retryStart + 2 && !Access::RecheckPending(service) &&
            HintAccess::Bounds(Access::Hint(service), &hint) && hint.left == 150 && hint.bottom == 180 &&
            context.writes == writes, "second_delayed_read_finds_caret_without_replaying_input");

        context.view.anchorResult = TF_E_NOLAYOUT;
        Access::Seed(service, &context, "ab");
        context.view.anchorResult = S_OK;
        Access::FireRecheck(service);
        Check(Access::Rechecks(service) == 1 && !Access::RecheckPending(service),
            "first_recheck_success_cancels_second");
        context.view.anchorResult = TF_E_NOLAYOUT;
        service->OnLayoutChange(&context, TF_LC_CHANGE, &context.view);
        Access::FireRecheck(service);
        Check(Access::Rechecks(service) == 2 && !Access::RecheckPending(service),
            "transient_layout_success_does_not_renew_same_round_budget");

        context.view.anchorResult = TF_E_NOLAYOUT;
        Access::Seed(service, &context, "ab");
        Input(service, &context, VK_SPACE);
        RECT original = {};
        Check(Access::CandidateBounds(service, &original), "candidate_visible_while_caret_missing");
        const UINT allFailStart = context.layoutReads;
        writes = context.writes;
        Access::FireRecheck(service);
        Access::FireRecheck(service);
        Access::FireRecheck(service);
        Check(context.layoutReads == allFailStart + 2 && Access::Rechecks(service) == 2 &&
            !Access::RecheckPending(service) && context.writes == writes &&
            Access::CandidateBounds(service, &candidate) && EqualRect(&original, &candidate),
            "both_reads_fail_keep_candidates_and_stop_after_two");
        Input(service, &context, VK_SPACE);
        Check(!Access::RecheckPending(service), "paging_does_not_reset_exhausted_retry_budget");
        context.view.anchorResult = S_OK;
        context.view.caret = { 180, 120, 180, 142 };
        service->OnLayoutChange(&context, TF_LC_CHANGE, &context.view);
        Check(Access::CandidateBounds(service, &candidate) && EqualRect(&original, &candidate),
            "paging_locks_candidate_even_when_later_layout_finds_caret");
        OffsetRect(&context.view.document, 20, 30);
        service->OnLayoutChange(&context, TF_LC_CHANGE, &context.view);
        Check(Access::CandidateBounds(service, &candidate) && candidate.left == 180 &&
            candidate.top == 142, "moved_document_invalidates_locked_position");

        context.view.anchorResult = TF_E_NOLAYOUT;
        Access::Seed(service, &context, "ab");
        Input(service, &context, VK_SPACE);
        Check(Access::CandidateBounds(service, &original), "fresh_candidate_visible_on_new_round");
        HWND window = FindWindowW(L"KeyKeyTSFCandidateWindow", nullptr);
        if (window)
            SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(12, 15));
        context.view.anchorResult = S_OK;
        context.view.caret = { 220, 160, 220, 182 };
        Access::FireRecheck(service);
        Check(window && Access::CandidateBounds(service, &candidate) && EqualRect(&original, &candidate),
            "hovering_candidate_row_keeps_click_target_for_round");

        context.view.anchorResult = TF_E_NOLAYOUT;
        Access::Seed(service, &context, "ab");
        Input(service, &context, VK_SPACE);
        context.queueLayouts = true;
        Access::FireRecheck(service);
        Check(context.pendingLayouts.size() == 1, "deferred_layout_can_be_queued");
        Input(service, &context, VK_RETURN);
        writes = context.writes;
        context.CompleteLayouts();
        Check(!Access::CandidateBounds(service, &candidate) && !Access::RecheckPending(service) &&
            context.writes == writes, "late_read_after_selection_cannot_reopen_or_commit");

        Access::Seed(service, &context, "ab");
        Access::FireRecheck(service);
        writes = context.writes;
        Access::Focus(service, nullptr);
        context.CompleteLayouts();
        Check(!Access::CandidateBounds(service, &candidate), "leaving_field_dismisses_candidate");
        Check(!Access::RecheckPending(service) && context.writes == writes,
            "late_read_after_focus_loss_cannot_recreate_popup");
        context.queueLayouts = false;
        Access::Focus(service, &context);
        Access::Seed(service, &context, "ab");
        context.layoutResult = E_FAIL;
        Access::FireRecheck(service);
        Check(Access::RecheckPending(service), "refused_read_still_allows_second_attempt");
        Access::FireRecheck(service);
        Check(!Access::RecheckPending(service), "two_refused_read_requests_stop_retrying");
        context.layoutResult = S_OK;
        Access::Seed(service, &context, "ab");
        Input(service, &context, VK_SPACE);
        context.property.inputScope.scopes[0] = IS_PASSWORD;
        writes = context.writes;
        Access::FireRecheck(service);
        Check(!Access::CandidateBounds(service, &candidate) && !Access::RecheckPending(service) &&
            context.writes == writes, "read_session_dismisses_restricted_field_without_writes");
        context.property.result = E_FAIL;
        BOOL native = TRUE;
        Check(service->OnTestKeyDown(&context, 'A', 0, &native) == S_OK && !native &&
            !service->IsChineseMode() && Access::State(service).compositionText.empty() &&
            !Access::State(service).candidateVisible && context.writes == writes,
            "popup_scope_read_protects_next_key_after_failure");
        context.property.result = S_OK;
        context.property.inputScope.scopes[0] = IS_DEFAULT;
        Access::Destroy(service);
    }

    DWORD WINAPI CheckPrivateDesktop(void* desktop)
    {
        if (!SetThreadDesktop(static_cast<HDESK>(desktop)) ||
            FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
        KeyKeyTSF::PopupDpiScope dpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        BYTE keyboard[256] = {};
        SetKeyboardState(keyboard);
        CheckPopupPlacement();
        CheckPopupCompensation();
        HWND editor = CreateWindowExW(0, L"STATIC", L"", WS_POPUP | WS_VISIBLE,
            30, 40, 560, 420, nullptr, nullptr, g_moduleInstance, nullptr);
        HWND field = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
            10, 20, 450, 320, editor, nullptr, g_moduleInstance, nullptr);
        HWND sibling = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
            0, 0, 100, 100, editor, nullptr, g_moduleInstance, nullptr);
        SetFocus(field);
        const bool initialized = GetFocus() == field && field &&
            CreateCaret(field, nullptr, 2, 16) && SetCaretPos(24, 26);
        RecoveryContext context;
        context.view.owner = editor;
        context.view.anchorResult = TF_E_NOLAYOUT;
        KeyKeyTSF::TsfPopupAnchor resolver;
        KeyKeyTSF::PopupAnchor anchor;
        POINT expected = { 24, 26 };
        ClientToScreen(field, &expected);
        Check(initialized && resolver.Resolve(kReadCookie, &context, nullptr, &anchor) &&
            anchor.state == KeyKeyTSF::PopupLocationState::Reliable && anchor.owner == field &&
            anchor.caret.left == expected.x && anchor.caret.top == expected.y,
            "windows_caret_from_focused_child_maps_to_screen");
        resolver.Clear();
        context.view.owner = sibling;
        Check(resolver.Resolve(kReadCookie, &context, nullptr, &anchor) && anchor.state == KeyKeyTSF::PopupLocationState::Fallback,
            "sibling_windows_caret_never_positions_popup_in_other_field");
        DestroyCaret();
        DestroyWindow(editor);
        CoUninitialize();
        return 0;
    }
}

int wmain()
{
    using namespace KeyKeyTSF;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) return 2;
    g_moduleInstance = GetModuleHandleW(nullptr);
    wchar_t temporary[MAX_PATH] = {};
    if (!GetTempPathW(MAX_PATH, temporary)) return 2;
    const std::wstring suffix = std::to_wstring(GetCurrentProcessId()) + L"-" +
        std::to_wstring(GetTickCount64());
    const std::wstring directory = std::wstring(temporary) + L"RecoveryTest-" + suffix;
    const std::wstring registry = L"Software\\OpenTPM\\Tests\\Recovery-" + suffix;
    HKEY settings = nullptr;
    DWORD disposition = 0;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, registry.c_str(), 0, nullptr, 0,
        KEY_QUERY_VALUE | KEY_SET_VALUE | DELETE | KEY_WOW64_64KEY, nullptr, &settings,
        &disposition) != ERROR_SUCCESS || disposition != REG_CREATED_NEW_KEY) return 2;
    CinTableStorage::SetTestManagedDirectory(directory + L"\\Tables");
    FunctionMenu::SetTestSettingsKey(registry);
    ErrorSound::SetTestStorage(directory, registry);
    ErrorSound::SetTestBackground(false);
    ErrorSound::SetTestPlayback(RecordSound);
    BYTE savedKeyboard[256] = {}, keyboard[256] = {};
    if (!GetKeyboardState(savedKeyboard) || !SetKeyboardState(keyboard)) return 2;
    const std::wstring desktopName = L"OpenTPMPopupTest-" + suffix;
    HDESK desktop = CreateDesktopW(desktopName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    HANDLE worker = desktop ? CreateThread(nullptr, 0, CheckPrivateDesktop, desktop, 0, nullptr) : nullptr;
    DWORD workerExit = 1;
    if (worker) {
        WaitForSingleObject(worker, INFINITE);
        GetExitCodeThread(worker, &workerExit);
        CloseHandle(worker);
    }
    if (desktop) CloseDesktop(desktop);
    Check(workerExit == 0, "popup_checks_run_on_private_desktop");

    for (bool soundEnabled : { false, true }) {
        ErrorSound::SetEnabled(soundEnabled);
        RecoveryContext context;
        auto service = Access::Create(&context);
        if (!service) return 2;
        service->SetCompositionErrorPolicy(CompositionErrorPolicy::Keep);
        Check(Input(service, &context, 'A') && Input(service, &context, 'X') &&
            !Access::Pending(service) && Access::State(service).compositionError &&
            HintAccess::Error(Access::Hint(service)), "keep_shows_red_without_timer_or_gate");
        Check(Input(service, &context, VK_BACK) && !Access::State(service).compositionError,
            "keep_still_allows_manual_backspace_correction");
        service->SetCompositionErrorPolicy(CompositionErrorPolicy::DeleteInvalid);
        const unsigned playedBefore = soundCalls;
        Check(Input(service, &context, 'X') && Access::Pending(service) &&
            HintAccess::Error(Access::Hint(service)), "invalid_policy_arms_only_after_red_hint");
        const ULONGLONG deadline = HintAccess::Deadline(Access::Hint(service));
        const auto redState = Access::State(service);
        const auto redGeneration = Access::Generation(service);
        Check(deadline >= GetTickCount64() + 400 && deadline <= GetTickCount64() + 500 &&
            soundCalls == playedBefore + (soundEnabled ? 1U : 0U), "half_second_is_independent_of_audio_enable");
        Access::Present(service, &context);
        HintAccess::TimerMessage(Access::Hint(service));
        Check(Access::Pending(service) && HintAccess::Deadline(Access::Hint(service)) == deadline,
            "repeated_red_update_or_stale_timer_message_neither_restarts_nor_fires_early");
        const WPARAM ordinaryKeys[] = { 'A', '7', VK_SPACE, VK_BACK, VK_RETURN, VK_ESCAPE, VK_TAB,
            VK_DELETE, VK_INSERT, VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN, VK_HOME, VK_END,
            VK_PRIOR, VK_NEXT, VK_OEM_1, VK_NUMPAD0 };
        for (WPARAM key : ordinaryKeys) {
            BOOL testDown = FALSE, down = FALSE, testUp = FALSE, up = FALSE;
            service->OnKeyTraceDown(key, 0);
            service->OnTestKeyDown(&context, key, 0, &testDown);
            service->OnKeyDown(&context, key, 0, &down);
            service->OnTestKeyUp(&context, key, 0, &testUp);
            service->OnKeyUp(&context, key, 0, &up);
            service->OnKeyTraceUp(key, 0);
            Check(testDown && down && testUp && up && Access::State(service).compositionText == L"AX" &&
                Access::Pending(service) && context.inserts == 0, "ordinary_key_events_are_discarded_without_engine_or_host_mutation");
        }
        service->OnKeyTraceDown(VK_SHIFT, 0);
        service->OnKeyTraceUp(VK_SHIFT, 0);
        Check(service->IsChineseMode() && Access::Pending(service), "shift_tap_during_red_does_not_change_mode");
        for (unsigned modifier : { VK_CONTROL, VK_MENU, VK_LWIN, VK_RWIN }) {
            keyboard[modifier] = 0x80;
            SetKeyboardState(keyboard);
            Check(!Access::Gate(service, 'A'), "system_command_chords_are_not_globally_blocked");
            keyboard[modifier] = 0;
            SetKeyboardState(keyboard);
        }
        for (WPARAM key : { VK_CAPITAL, VK_SHIFT, VK_CONTROL, VK_MENU, VK_LWIN, VK_F1, VK_VOLUME_UP })
            Check(!Access::Gate(service, key), "modifiers_caps_and_system_keys_remain_native");
        Access::Expire(service);
        Check(!Access::Pending(service) && Access::State(service).compositionText == L"A" &&
            !Access::State(service).compositionError && !HintAccess::Error(Access::Hint(service)) &&
            context.writeFlags == (TF_ES_ASYNC | TF_ES_READWRITE) && context.inserts == 0,
            "expiry_removes_one_root_and_restores_normal_hint_via_async_edit");
        Check(Access::Apply(service, &context, redState, redGeneration) == S_OK &&
            !Access::Pending(service) && !HintAccess::Error(Access::Hint(service)),
            "queued_old_red_snapshot_cannot_resurrect_error_or_gate");
        EngineState committed = redState;
        committed.committedText = L"Already accepted";
        Check(Access::Apply(service, &context, committed, redGeneration) == S_OK &&
            context.document == L"Existing documentAlready accepted" && context.inserts == 1,
            "presentation_guard_does_not_discard_previously_accepted_document_commits");
        Check(Input(service, &context, 'B') && Access::State(service).compositionText == L"AB" &&
            !Access::Pending(service), "input_resumes_with_no_replay_of_discarded_keys");
        Access::Seed(service, &context, "ayq");
        Access::Expire(service);
        Check(!Access::Pending(service) && Access::State(service).compositionText == L"A" &&
            !Access::State(service).compositionError, "expiry_can_remove_two_invalid_roots");
        Access::Seed(service, &context, "qxy");
        Access::Expire(service);
        Check(!Access::Pending(service) && Access::State(service).compositionText == L"QXY" &&
            Access::State(service).compositionError && HintAccess::Error(Access::Hint(service)),
            "unsalvageable_roots_remain_red_and_unlock");
        Access::Present(service, &context);
        Check(Input(service, &context, VK_SPACE) && !Access::Pending(service),
            "unchanged_failed_error_does_not_loop_or_rearm_on_space");
        Check(Input(service, &context, 'A') && Access::Pending(service),
            "newly_changed_invalid_code_can_start_a_new_error_interval");
        Access::Expire(service);
        service->SetCompositionErrorPolicy(CompositionErrorPolicy::DeleteAll);
        Access::Seed(service, &context, "ax");
        Check(Access::Pending(service), "clear_all_starts_the_same_red_interval");
        Access::Expire(service);
        Check(!Access::Pending(service) && Access::State(service).compositionText.empty() &&
            !Access::State(service).compositionError && context.document == L"Existing documentAlready accepted",
            "clear_all_never_deletes_existing_or_committed_document_text");
        Access::Destroy(service);
        Check(context.references == 1 && context.view.references == 1,
            "timer_and_edit_sessions_release_context_references");
    }

    ErrorSound::SetEnabled(false);
    RecoveryContext context, other;
    auto service = Access::Create(&context);
    if (!service) return 2;
    service->SetCompositionErrorPolicy(CompositionErrorPolicy::DeleteAll);
    Access::Seed(service, &context, "ax");
    const ULONGLONG start = HintAccess::Deadline(Access::Hint(service)) - 500;
    const bool recovered = PumpRecovery(service);
    const ULONGLONG elapsed = GetTickCount64() - start;
    std::printf("error_recovery_elapsed_ms=%llu\n", elapsed);
    Check(recovered && elapsed >= 500 && elapsed < 3000 && Access::State(service).compositionText.empty(),
        "real_hidden_window_timer_recovers_without_new_keys_or_blocking_ui_thread");
    Access::Seed(service, &context, "ax");
    HintAccess::MakeDue(Access::Hint(service));
    Check(!Access::Gate(service, 'A') && !Access::Pending(service) &&
        Access::State(service).compositionText.empty(), "busy_key_stream_also_completes_due_timer_instead_of_starving_it");
    Access::Seed(service, &context, "ax");
    service->SetCompositionErrorPolicy(CompositionErrorPolicy::Keep);
    service->SetCompositionErrorPolicy(CompositionErrorPolicy::DeleteAll);
    Access::Present(service, &context);
    HintAccess::TimerMessage(Access::Hint(service));
    Check(Access::Pending(service) && Access::State(service).compositionText == L"AX",
        "queued_timer_from_cancelled_interval_cannot_expire_new_interval_early");
    Access::Expire(service);
    Access::Seed(service, &context, "ax");
    Access::Focus(service, &other);
    HintAccess::TimerMessage(Access::Hint(service));
    Check(!Access::Pending(service) && Access::State(service).compositionText.empty() &&
        other.writes == 0 && context.document == L"Existing document", "context_switch_cancels_old_timer_without_touching_new_field");
    Access::Focus(service, &context);
    Access::Seed(service, &context, "ax");
    const unsigned oldGeneration = Access::Generation(service);
    const auto oldState = Access::State(service);
    Access::Invalidate(service);
    Access::Expire(service);
    Check(!Access::Pending(service) && Access::State(service).compositionText == L"AX" &&
        Access::Apply(service, &context, oldState, oldGeneration) == S_OK,
        "stale_generation_timer_and_edit_are_ignored");
    for (InputScope scope : { IS_PASSWORD, IS_NUMERIC_PASSWORD, IS_PRIVATE, IS_DIGITS,
        IS_NUMERIC_PIN, IS_ALPHANUMERIC_PIN, IS_ALPHANUMERIC_PIN_SET }) {
        Access::Seed(service, &context, "ax");
        context.property.inputScope.scopes[0] = scope;
        BOOL eaten = TRUE;
        service->OnTestKeyDown(&context, 'A', 0, &eaten);
        HintAccess::TimerMessage(Access::Hint(service));
        Check(!eaten && !Access::Pending(service) && Access::State(service).compositionText.empty(),
            "secure_or_numeric_scope_transition_cancels_gate_and_preserves_native_input");
        context.property.inputScope.scopes[0] = IS_DEFAULT;
        service->OnTestKeyDown(&context, VK_CAPITAL, 0, &eaten);
    }
    Access::Seed(service, &context, "ax");
    context.property.inputScope.scopes[0] = IS_PASSWORD;
    Access::Expire(service);
    Check(!Access::Pending(service) && Access::State(service).compositionText.empty() && context.inserts == 0,
        "timer_itself_rechecks_scope_before_recovery");
    context.property.inputScope.scopes[0] = IS_DEFAULT;
    BOOL eaten = FALSE;
    service->OnTestKeyDown(&context, VK_CAPITAL, 0, &eaten);
    Access::Seed(service, &context, "ax");
    service->SetCompositionErrorPolicy(CompositionErrorPolicy::Keep);
    Check(!Access::Pending(service) && Access::State(service).compositionText == L"AX",
        "changing_policy_cancels_old_timer_without_deleting_roots");
    service->SetCompositionErrorPolicy(CompositionErrorPolicy::DeleteAll);
    context.view.anchorResult = TF_E_NOLAYOUT;
    Access::Seed(service, &context, "ax");
    Check(!Access::Pending(service) && !Access::Gate(service, 'A'), "unavailable_anchor_never_creates_invisible_input_lock");
    context.view.anchorResult = S_OK;
    Access::Present(service, &context);
    Check(Access::Pending(service), "recovered_layout_can_start_red_timer");
    Access::Clear(service);
    Access::UiLess(service, true);
    Access::Seed(service, &context, "ax");
    Check(!Access::Pending(service) && !Access::Gate(service, 'A'), "ui_less_host_without_red_hint_is_not_silently_locked");
    Access::UiLess(service, false);
    Access::Present(service, &context);
    context.writeResult = E_FAIL;
    Access::Expire(service);
    Check(!Access::Pending(service) && Access::State(service).compositionText.empty(),
        "failed_recovery_edit_request_never_leaves_input_locked");
    context.writeResult = S_OK;
    context.queueWrites = true;
    Access::Seed(service, &context, "ax");
    Access::Expire(service);
    Check(!Access::Pending(service) && !context.pending.empty(), "async_recovery_can_be_queued_without_holding_gate");
    Access::Focus(service, &other);
    context.CompletePending();
    Check(other.writes == 0 && other.inserts == 0 && Access::State(service).compositionText.empty(),
        "queued_recovery_edit_after_focus_change_cannot_modify_new_field");
    context.queueWrites = false;
    Access::Focus(service, &context);
    Access::Seed(service, &context, "ax");
    service->Deactivate();
    HintAccess::TimerMessage(Access::Hint(service));
    Check(!Access::Pending(service) && !HintAccess::Deadline(Access::Hint(service)), "deactivation_stops_timer_before_releasing_service");
    Access::Destroy(service);
    Check(context.references == 1 && other.references == 1 && context.view.references == 1 &&
        g_moduleReferenceCount == 0, "no_context_or_service_reference_leaks");
    SetKeyboardState(savedKeyboard);
    ErrorSound::SetTestPlayback(nullptr);
    ErrorSound::SetTestStorage({}, {});
    RegCloseKey(settings);
    Check(RegDeleteKeyExW(HKEY_CURRENT_USER, registry.c_str(), KEY_WOW64_64KEY, 0) == ERROR_SUCCESS,
        "only_owned_isolated_settings_key_removed");
    Check(GetFileAttributesW(directory.c_str()) == INVALID_FILE_ATTRIBUTES,
        "no_table_or_sound_files_imported_or_live_store_touched");
    CoUninitialize();
    std::printf("cases=%u failures=%u\n", cases, failures);
    return failures ? 1 : 0;
}
