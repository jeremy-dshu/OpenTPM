// UTF-8 .cin engine used directly by the TSF adapter.
// Imported tables are copied to managed storage; the external source stays untouched.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>
#include <vector>

#include "CinTableValidation.h"
#include "TsfEngineState.h"

namespace KeyKeyTSF
{
    enum class CompositionErrorPolicy { Keep, DeleteInvalid, DeleteAll };

    class CinTableEngine final
    {
    public:
        // Validates a UTF-8 source table and atomically replaces the managed copy.
        // This never changes the external source path.
        static bool ImportTable(const wchar_t* sourcePath);
        static bool GetManagedTablePath(std::wstring* tablePath);

        CinTableEngine();
        ~CinTableEngine();

        CinTableEngine(const CinTableEngine&) = delete;
        CinTableEngine& operator=(const CinTableEngine&) = delete;

        bool Start();
        bool Activate();
        void Deactivate();
        bool ReloadTable(const std::wstring& text);
        void Swap(CinTableEngine& other);
        void UnloadTable();
        bool IsLoaded() const;
        void SetDeleteCompositionOnError(bool enabled);
        bool DeleteCompositionOnError() const;
        // Reports whether .cin handles this key without changing its state.
        // TSF uses this to leave non-table keys with the host.
        bool CanHandleKey(unsigned int keyCode) const;
        bool CancelComposition(EngineState* state);
        bool RecoverCompositionError(CompositionErrorPolicy policy, EngineState* state);
        bool HandleKey(unsigned int keyCode, unsigned int modifiers, EngineState* state);

    private:
        typedef std::vector<std::wstring> CandidateList;

        bool LoadManagedTable();
        void ClearComposition();
        void ResetCandidatesForComposition();
        void WriteState(EngineState* state) const;
        bool CommitCandidate(size_t candidateIndex, EngineState* state);
        bool IsTableInputCharacter(wchar_t character) const;
        size_t VisibleCandidateCount() const;

        CinTableData m_table;
        std::wstring m_composition;
        const CandidateList* m_activeCandidates;
        size_t m_pageStart;
        size_t m_highlightedIndex;
        bool m_loaded;
        bool m_active;
        bool m_waitingForSelection;
        bool m_deleteCompositionOnError;
    };
}
