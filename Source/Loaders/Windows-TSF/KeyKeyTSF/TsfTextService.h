// Yahoo! KeyKey TSF text-service adapter.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <msctf.h>
#include <inputscope.h>
#include <memory>
#include <vector>
#include <wrl/client.h>

#include "CandidateListUIElement.h"
#include "CandidateWindow.h"
#include "CinTableEngine.h"
#include "CinTableStorage.h"
#include "CompositionHintWindow.h"
#include "TsfHanConvert.h"
#include "TsfEngineState.h"
#include "TsfInputScopePolicy.h"
#include "TsfLangBar.h"
#include "TsfPopupAnchor.h"

extern HINSTANCE g_moduleInstance;
extern volatile LONG g_moduleReferenceCount;

// These identifiers are intentionally new. A TSF profile is a COM identity,
// not a legacy IMM keyboard-layout identifier.
extern const CLSID CLSID_KeyKeyTextService;
extern const GUID GUID_KeyKeyTraditionalChineseProfile;

#if defined(KEYKEY_TSF_SCOPE_DIAGNOSTICS)
namespace KeyKeyTSF { struct InputScopeReadDiagnostics; }
#endif

class KeyKeyTextService final : public ITfTextInputProcessorEx,
                                 public ITfKeyEventSink,
                                 public ITfKeyTraceEventSink,
                                 public ITfThreadMgrEventSink,
                                 public ITfTextLayoutSink,
                                 public ITfCompartmentEventSink,
                                 public ITfCompositionSink
#if defined(OPENTPM_STANDARD_INSTALL)
                               , public ITfActiveLanguageProfileNotifySink
#endif
{
public:
    static HRESULT CreateInstance(IUnknown* outer, REFIID iid, void** result);

    STDMETHODIMP QueryInterface(REFIID iid, void** result) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    STDMETHODIMP Activate(ITfThreadMgr* threadManager, TfClientId clientId) override;
    STDMETHODIMP ActivateEx(ITfThreadMgr* threadManager, TfClientId clientId,
        DWORD flags) override;
    STDMETHODIMP Deactivate() override;

    STDMETHODIMP OnSetFocus(BOOL foreground) override;
    STDMETHODIMP OnTestKeyDown(ITfContext* context, WPARAM wParam, LPARAM lParam, BOOL* eaten) override;
    STDMETHODIMP OnTestKeyUp(ITfContext* context, WPARAM wParam, LPARAM lParam, BOOL* eaten) override;
    STDMETHODIMP OnKeyDown(ITfContext* context, WPARAM wParam, LPARAM lParam, BOOL* eaten) override;
    STDMETHODIMP OnKeyUp(ITfContext* context, WPARAM wParam, LPARAM lParam, BOOL* eaten) override;
    STDMETHODIMP OnPreservedKey(ITfContext* context, REFGUID guid, BOOL* eaten) override;
    STDMETHODIMP OnKeyTraceDown(WPARAM wParam, LPARAM lParam) override;
    STDMETHODIMP OnKeyTraceUp(WPARAM wParam, LPARAM lParam) override;

    STDMETHODIMP OnInitDocumentMgr(ITfDocumentMgr* documentManager) override;
    STDMETHODIMP OnUninitDocumentMgr(ITfDocumentMgr* documentManager) override;
    STDMETHODIMP OnSetFocus(ITfDocumentMgr* focusDocumentManager, ITfDocumentMgr* previousFocusDocumentManager) override;
    STDMETHODIMP OnPushContext(ITfContext* context) override;
    STDMETHODIMP OnPopContext(ITfContext* context) override;
    STDMETHODIMP OnLayoutChange(ITfContext* context, TfLayoutCode code, ITfContextView* view) override;

    STDMETHODIMP OnChange(REFGUID compartment) override;

    STDMETHODIMP OnCompositionTerminated(TfEditCookie editCookie, ITfComposition* composition) override;
#if defined(OPENTPM_STANDARD_INSTALL)
    STDMETHODIMP OnActivated(REFCLSID service, REFGUID profile, BOOL active) override;
#endif

    // Called by the Windows TSF language-bar items. These methods intentionally
    // expose only the first-stage states.
    bool IsChineseMode() const;
    bool IsSimplifiedOutput() const;
    bool IsFullWidthMode() const;
    void ToggleChineseModeFromLangBar();
    void ToggleSimplifiedOutputFromLangBar();
    bool SetSimplifiedOutputFromLangBar(bool enabled);
    HRESULT SetCompositionErrorPolicy(KeyKeyTSF::CompositionErrorPolicy policy);
    void OpenErrorReport();
    KeyKeyTSF::InputMethod CurrentInputMethod();
    HRESULT SwitchInputMethod(KeyKeyTSF::InputMethod method, bool replaceTable = false);

private:
#if defined(KEYKEY_TSF_SHIFT_DIAGNOSTICS)
    class DiagnosticCallbackScope;
#endif
    class EditSession;
    class CompositionCancellationEditSession;
    class DeferredCommitEnd;
    class PopupLayoutSession;
#if defined(KEYKEY_TSF_RELOAD_TEST)
    friend struct KeyKeyTextServiceTestAccess;
#endif

    enum class ActiveEngine
    {
        None,
        Cin,
    };

    KeyKeyTextService();
    ~KeyKeyTextService();

    HRESULT ActivateWithFlags(ITfThreadMgr* threadManager, TfClientId clientId,
        DWORD flags);
    HRESULT ApplyEngineState(TfEditCookie editCookie, ITfContext* context,
        const KeyKeyTSF::EngineState& state, unsigned int stateGeneration,
        bool* textAccepted = nullptr);
    HRESULT CommitText(TfEditCookie editCookie, ITfContext* context, const wchar_t* text,
        bool* textAccepted = nullptr, bool candidateCommitted = false);
    HRESULT FinishPreviousCommit(TfEditCookie editCookie, ITfContext* context);
    HRESULT QueueCommitEnd(TfEditCookie editCookie, ITfContext* context, ITfComposition* composition);
    HRESULT EndComposition(TfEditCookie editCookie);
    HRESULT SetCompositionCursor(TfEditCookie editCookie, ITfContext* context,
        ITfRange* compositionRange);
    HRESULT RequestCompositionUpdate(ITfContext* context, bool asynchronous = false,
        bool* textAccepted = nullptr);
    HRESULT RequestCompositionCancellation(ITfContext* context, bool forTableReload = false);
    void OnReloadCancellationFinished(ITfContext* context, ITfComposition* composition,
        unsigned int generation, HRESULT result);
    void UpdateCompositionHint(TfEditCookie editCookie, ITfContext* context,
        const KeyKeyTSF::EngineState& state);
    void UpdateCandidateWindow(TfEditCookie editCookie, ITfContext* context,
        const KeyKeyTSF::EngineState& state);
    enum class NativePopup { None, Hint, Candidate };
    void SetNativePopup(NativePopup popup, bool afterCommit = false);
    bool IsCurrentPopup(ITfContext* context) const;
    void DismissNativePopup();
    bool ResolvePopupAnchor(TfEditCookie cookie, ITfContext* context, KeyKeyTSF::PopupAnchor* anchor);
    void TrackPopupLocation(bool positioned, const KeyKeyTSF::PopupAnchor& anchor);
    void ClearPopupAnchor();
    void InvalidatePopupPosition();
    void DockInvalidatedPopup();
    static LRESULT CALLBACK PopupMouseProc(int code, WPARAM message, LPARAM data);
    void SchedulePopupRecheck();
    void CancelPopupRecheck();
    HRESULT RequestPopupLayout();
    void OnPopupRecheck();
    static LRESULT CALLBACK PopupRecheckWindowProc(HWND window, UINT message,
        WPARAM wParam, LPARAM lParam);
    static void CALLBACK PopupDisplayChangedHandler(void* context);
    void EndCandidateUiElement();
    void SetFocusedContext(ITfContext* context);
    void RefreshFocusedContext();
    void LogFocusSnapshot(const char* eventName) const;
    void LogEditSessionResult(HRESULT result);
    void LogDiagnosticEvent(const char* eventName, long long argument1, long long argument2) const;
#if defined(KEYKEY_TSF_SCOPE_DIAGNOSTICS)
    void LogInputScopeDiagnostics(KeyKeyTSF::InputScopePolicy policy,
        const KeyKeyTSF::InputScopeReadDiagnostics& diagnostics) const;
#endif
    void OnCandidateSelected(size_t candidateIndex);
    void OnCandidateUiAborted();
    void OnCandidateUiVisibilityChanged(bool shown);
    static void CALLBACK CandidateSelectionHandler(void* context, size_t candidateIndex);
    static void CALLBACK CandidateAbortHandler(void* context);
    static void CALLBACK CandidateVisibilityHandler(void* context, bool shown);

    bool IsRoutableKey(WPARAM virtualKey) const;
    bool ShouldRouteKey(WPARAM virtualKey) const;
    bool TranslateKey(WPARAM virtualKey, unsigned int* keyCode, unsigned int* modifiers) const;
    bool HasCommandModifier() const;
    bool TryGetOutputModeShortcut(WPARAM virtualKey, bool* simplifiedOutput) const;
    bool IsFullWidthToggleKey(WPARAM virtualKey) const;
    bool SetSimplifiedOutput(bool enabled);
    bool ToggleFullWidthMode();
    bool CommitDirectKey(ITfContext* context, WPARAM virtualKey);
    KeyKeyTSF::InputScopePolicy GetInputScopePolicy(ITfContext* context);
    bool IsDirectInputMode() const;
    bool IsSecureInputMode() const;
    void CancelCompositionForNativeKey(WPARAM virtualKey);
    void ClearEngineState();
    void CancelErrorRecovery();
    void BeginErrorRecovery();
    void OnErrorRecoveryTimer();
    bool DiscardErrorRecoveryKey(WPARAM virtualKey);
    static void CALLBACK ErrorRecoveryHandler(void* context);
    bool StartActiveEngine();
    bool RefreshManagedTable();
    HRESULT PrepareInputMethod(const KeyKeyTSF::InputMethodConfiguration& configuration,
        bool publishSelection, const KeyKeyTSF::InputMethodConfiguration* expected = nullptr);
    void CompleteInputMethodSwitch();
    bool ActivateActiveEngine();
    void DeactivateActiveEngine();
    bool HandleActiveEngineKey(unsigned int keyCode, unsigned int modifiers,
        KeyKeyTSF::EngineState* state);
    void EnterDirectInputMode(ITfContext* context,
        KeyKeyTSF::InputScopePolicy policy);
    bool ResumeEngineForTextInput();
    bool InitializeInputModeCompartment();
    bool InitializeGlobalModeCompartment();
    void ReleaseInputModeCompartment();
    void ReleaseGlobalModeCompartment();
    bool ReadChineseModeFromCompartment(ITfCompartment* compartment,
        bool* chineseMode, LONG* conversionMode) const;
    bool WriteChineseModeToCompartment(ITfCompartment* compartment,
        LONG* conversionMode);
    void SynchronizeChineseModeAtActivation();
    void SetChineseMode(bool chineseMode);
    bool RegisterLangBarItems();
    void UnregisterLangBarItems();

    LONG m_referenceCount;
    ITfThreadMgr* m_threadManager;
    ITfUIElementMgr* m_uiElementManager;
    TfClientId m_clientId;
    DWORD m_threadManagerSinkCookie;
    DWORD m_keyTraceSinkCookie;
#if defined(OPENTPM_STANDARD_INSTALL)
    DWORD m_profileSinkCookie = TF_INVALID_COOKIE;
    KeyKeyTSF::InputMethod m_profileMethod = KeyKeyTSF::InputMethod::Easy;
#endif
    ITfCompartment* m_inputModeCompartment;
    DWORD m_inputModeSinkCookie;
    ITfCompartment* m_globalModeCompartment;
    DWORD m_globalModeSinkCookie;
    BOOL m_isActive;
    bool m_isUiLessMode;
    bool m_secureActivation;
    KeyKeyTSF::CandidateListUIElement* m_candidateListUiElement;
    DWORD m_candidateUiElementId;
    KeyKeyTSF::CandidateWindow m_candidateWindow;
    KeyKeyTSF::CompositionHintWindow m_compositionHintWindow;
    ITfLangBarItemMgr* m_langBarManager;
    KeyKeyTSF::LangBarItem* m_outputStateItem;
    ITfContext* m_focusedContext;
    NativePopup m_nativePopup = NativePopup::None;
    KeyKeyTSF::TsfPopupAnchor m_popupAnchor;
    DWORD m_layoutCookie = TF_INVALID_COOKIE;
    PopupLayoutSession* m_pendingLayout = nullptr;
    HWND m_popupRecheckWindow = nullptr;
    HHOOK m_popupMouseHook = nullptr;
    bool m_popupInvalidated = false;
    KeyKeyTSF::PopupAnchor m_popupLocation;
    ULONGLONG m_popupRetryStart = 0;
    ULONGLONG m_popupRecheckDeadline = 0;
    unsigned int m_popupRechecks = 0;
    ITfComposition* m_composition;
    std::vector<Microsoft::WRL::ComPtr<DeferredCommitEnd>> m_pendingCommitEnds;
    KeyKeyTSF::CinTableEngine m_cinEngine;
    ActiveEngine m_activeEngine;
    KeyKeyTSF::EngineState m_state;
    unsigned int m_stateGeneration;
    bool m_errorRecoveryPending = false;
    bool m_errorRecoveryAttempted = false;
    unsigned int m_errorRecoveryGeneration = 0;
    KeyKeyTSF::CompositionErrorPolicy m_pendingErrorPolicy = KeyKeyTSF::CompositionErrorPolicy::Keep;
    KeyKeyTSF::CinTableRevision m_tableRevision;
    bool m_hasTableRevision;
    KeyKeyTSF::InputMethodConfiguration m_inputConfiguration;
    std::unique_ptr<KeyKeyTSF::CinTableEngine> m_preparedInputEngine;
    KeyKeyTSF::InputMethodConfiguration m_preparedInputConfiguration;
    KeyKeyTSF::InputMethodConfiguration m_expectedInputConfiguration;
    KeyKeyTSF::CinTableRevision m_preparedTableRevision;
    bool m_publishInputSelection = false;
    bool m_choosingInputTable = false;
    HRESULT m_inputSwitchResult = S_OK;
    bool m_reloadCancellationPending;
    bool m_reloadCancellationFailed;
    unsigned int m_reloadCancellationGeneration;
    DWORD m_shiftDownTick;
    bool m_shiftWasUsed;
    KeyKeyTSF::InputScopePolicy m_inputScopePolicy;
    bool m_chineseMode;
    bool m_deferFirefoxCandidateEnd = false;
    bool m_fullWidthMode;
    bool m_simplifiedOutput;
};

HRESULT RegisterKeyKeyTextService();
HRESULT UnregisterKeyKeyTextService();
