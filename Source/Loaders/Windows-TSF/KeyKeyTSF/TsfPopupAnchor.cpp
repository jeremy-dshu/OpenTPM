#include "TsfPopupAnchor.h"
#include "PopupPlacement.h"

using Microsoft::WRL::ComPtr;

namespace
{
    bool InWindow(HWND parent, HWND child)
    {
        return parent && child && (parent == child || IsChild(parent, child));
    }

    // Windows reports GUITHREADINFO in the caret window's logical client units.
    bool ToPhysicalScreen(HWND window, RECT* rect, bool fromClient)
    {
        if (!window)
            return !fromClient;
        KeyKeyTSF::PopupDpiScope scope(GetWindowDpiAwarenessContext(window));
        POINT points[2] = { { rect->left, rect->top }, { rect->right, rect->bottom } };
        if (fromClient) {
            SetLastError(ERROR_SUCCESS);
            if (!MapWindowPoints(window, nullptr, points, 2) && GetLastError())
                return false;
        }
        if (GetAwarenessFromDpiAwarenessContext(GetWindowDpiAwarenessContext(window))
                != DPI_AWARENESS_PER_MONITOR_AWARE &&
            (!LogicalToPhysicalPointForPerMonitorDPI(window, &points[0]) ||
             !LogicalToPhysicalPointForPerMonitorDPI(window, &points[1])))
            return false;
        *rect = { points[0].x, points[0].y, points[1].x, points[1].y };
        return true;
    }

    bool GetCaretRect(TfEditCookie cookie, ITfContext* context, ITfContextView* view,
        ITfComposition* composition, HWND owner, RECT* caret, ComPtr<ITfRange>& location)
    {
        if (!view)
            return false;
        ComPtr<ITfRange> range;
        TfAnchor insertionEnd = TF_ANCHOR_END;
        if (composition)
            composition->GetRange(&range);
        if (!range) {
            TF_SELECTION selection = {};
            ULONG count = 0;
            const HRESULT hr = context->GetSelection(cookie, TF_DEFAULT_SELECTION, 1, &selection, &count);
            range.Attach(selection.range);
            if (FAILED(hr) || count != 1 || !range)
                return false;
            if (selection.style.ase == TF_AE_START)
                insertionEnd = TF_ANCHOR_START;
        }
        ComPtr<ITfRange> insertion;
        if (SUCCEEDED(range->Clone(&insertion)) && insertion &&
            SUCCEEDED(insertion->Collapse(cookie, insertionEnd)))
            range = insertion;
        else {
            BOOL empty = FALSE;
            if (FAILED(range->IsEmpty(cookie, &empty)) || !empty)
                return false;
        }
        location = range;
        BOOL clipped = FALSE;
        return view->GetTextExt(cookie, range.Get(), caret, &clipped) == S_OK && !clipped &&
            KeyKeyTSF::CaretFits(*caret, nullptr) && ToPhysicalScreen(owner, caret, false);
    }

    bool VisibleEditor(HWND window)
    {
        return IsWindow(window) && IsWindowVisible(window) &&
            !IsIconic(GetAncestor(window, GA_ROOT));
    }
}

bool KeyKeyTSF::TsfPopupAnchor::Resolve(TfEditCookie cookie, ITfContext* context,
    ITfComposition* composition, PopupAnchor* result, bool allowCompensation)
{
    *result = {};
    ComPtr<ITfContextView> view;
    if (!context) {
        Clear();
        return false;
    }
    if (FAILED(context->GetActiveView(&view)))
        view.Reset();
    HWND owner = nullptr;
    if (!view || FAILED(view->GetWnd(&owner)) || !IsWindow(owner))
        owner = nullptr;
    // The active TSF context can be windowless. Its own thread's focused
    // editor still provides bounds and DPI for validating the reported extent.
    if (!owner) {
        const HWND focused = GetFocus();
        if (VisibleEditor(focused))
            owner = focused;
    }
    if (owner && !VisibleEditor(owner)) {
        Clear();
        return false;
    }

    GUITHREADINFO gui = { sizeof(gui) };
    if (owner)
        GetGUIThreadInfo(GetWindowThreadProcessId(owner, nullptr), &gui);
    if (owner && gui.hwndFocus &&
        GetAncestor(owner, GA_ROOT) != GetAncestor(gui.hwndFocus, GA_ROOT)) {
        Clear();
        return false;
    }
    HWND editor = InWindow(owner, gui.hwndFocus) ? gui.hwndFocus : owner;
    result->owner = editor;
    RECT client = {}, document = {}, caret = {};
    ComPtr<ITfRange> location;
    bool haveClient = false, haveDocument = false, haveCaret = false;
    {
        PopupDpiScope dpi(owner ? GetWindowDpiAwarenessContext(owner) : nullptr);
        if (editor) {
            PopupDpiScope editorDpi(GetWindowDpiAwarenessContext(editor));
            haveClient = GetClientRect(editor, &client) && !IsRectEmpty(&client) &&
                ToPhysicalScreen(editor, &client, true);
        }
        haveDocument = view && view->GetScreenExt(&document) == S_OK && !IsRectEmpty(&document) &&
            ToPhysicalScreen(owner, &document, false);
        if (haveDocument && haveClient)
            haveDocument = IntersectRect(&document, &document, &client) != FALSE;
        if (!haveDocument && haveClient) {
            document = client;
            haveDocument = true;
        }
        haveCaret = GetCaretRect(cookie, context, view.Get(), composition, owner, &caret, location);
    }
    PopupDpiScope physical(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    result->haveDocument = haveDocument;
    if (haveDocument)
        result->document = document;
    const RECT* bounds = haveDocument ? &document : nullptr;
    bool exact = haveCaret && CaretFits(caret, bounds) && CaretMonitor(caret);
    if (!exact && InWindow(owner, gui.hwndFocus) && InWindow(gui.hwndFocus, gui.hwndCaret)) {
        caret = gui.rcCaret;
        exact = ToPhysicalScreen(gui.hwndCaret, &caret, true) &&
            CaretFits(caret, bounds) && CaretMonitor(caret);
    }

    ComPtr<IUnknown> identity;
    if (view)
        view.As(&identity);
    const UINT dpi = editor ? GetDpiForWindow(editor) : 0;
    MONITORINFO info = { sizeof(info) };
    HMONITOR monitor = exact ? CaretMonitor(caret) : CaretMonitor(m_caret);
    bool haveWork = monitor && GetMonitorInfoW(monitor, &info);
    if (exact) {
        result->state = PopupLocationState::Reliable;
        result->caret = caret;
        Clear();
        if (haveDocument && identity && haveWork) {
            m_view = identity;
            m_insertion = location;
            m_owner = owner;
            m_focus = gui.hwndFocus;
            m_client = client;
            m_document = document;
            m_dpi = dpi;
            m_monitor = monitor;
            m_work = info.rcWork;
            m_caret = caret;
        }
        return true;
    }
    if (m_view && identity.Get() == m_view.Get() && haveDocument &&
        owner == m_owner && gui.hwndFocus == m_focus && dpi == m_dpi &&
        EqualRect(&client, &m_client) && EqualRect(&document, &m_document) &&
        monitor == m_monitor && haveWork && EqualRect(&info.rcWork, &m_work) &&
        CaretFits(m_caret, bounds)) {
        BOOL sameInsertion = FALSE;
        const bool compared = location && m_insertion &&
            SUCCEEDED(location->IsEqualStart(cookie, m_insertion.Get(), TF_ANCHOR_START, &sameInsertion));
        if (compared && sameInsertion) {
            result->state = PopupLocationState::Reliable;
            result->caret = m_caret;
            return true;
        }
        // Between the strict insertion check and docking, keep feedback visible
        // near the last real caret. Never override a known change of insertion.
        if (!compared && allowCompensation) {
            result->state = PopupLocationState::Compensating;
            result->caret = m_caret;
            return true;
        }
    }
    Clear();
    if (!haveDocument && !VisibleEditor(editor))
        return false;
    // The presenter measures its own content at each display's DPI before
    // choosing the usable document slice. With no document, it docks to the
    // editor's work area or the primary work area.
    if (haveDocument)
        result->caret = { document.left, document.bottom - 1, document.left, document.bottom };
    result->state = PopupLocationState::Fallback;
    return true;
}
