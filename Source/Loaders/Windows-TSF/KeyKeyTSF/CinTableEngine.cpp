#include "CinTableEngine.h"
#include "CinTableStorage.h"
#include "SecureString.h"
#include "TsfSecureMemory.h"

#include <algorithm>
#include <cwctype>

namespace
{
    const size_t kVisibleCandidateCount = 10;

    wchar_t NormalizeCharacter(wchar_t character)
    {
        return static_cast<wchar_t>(towlower(character));
    }

    size_t SelectionIndexForKey(const std::wstring& selectionKeys,
        unsigned int keyCode, size_t visibleCount)
    {
        const wchar_t character = NormalizeCharacter(static_cast<wchar_t>(keyCode));
        for (size_t index = 0; index < visibleCount && index < selectionKeys.size(); ++index) {
            if (character == NormalizeCharacter(selectionKeys[index]))
                return index;
        }

        const wchar_t* alternateKeys = nullptr;
        if (selectionKeys == L"asdfghjkl;")
            alternateKeys = L"1234567890";
        else if (selectionKeys == L"1234567890")
            alternateKeys = L"asdfghjkl;";
        if (alternateKeys) {
            for (size_t index = 0; index < visibleCount; ++index) {
                if (character == alternateKeys[index])
                    return index;
            }
        }
        return visibleCount;
    }

}

namespace KeyKeyTSF
{
    CinTableEngine::CinTableEngine()
        : m_activeCandidates(nullptr)
        , m_pageStart(0)
        , m_highlightedIndex(0)
        , m_loaded(false)
        , m_active(false)
        , m_waitingForSelection(false)
        , m_deleteCompositionOnError(true)
    {
    }

    CinTableEngine::~CinTableEngine()
    {
        UnloadTable();
    }

    bool CinTableEngine::GetManagedTablePath(std::wstring* tablePath)
    {
        return CinTableStorage::GetManagedTablePath(tablePath);
    }

    bool CinTableEngine::ImportTable(const wchar_t* sourcePath)
    {
        return CinTableStorage::ImportTable(sourcePath);
    }

    bool CinTableEngine::LoadManagedTable()
    {
        std::wstring table;
        if (!CinTableStorage::ReadManagedTable(&table))
            return false;
        const bool parsed = ReloadTable(table);
        SecureClearString(&table);
        return parsed;
    }

    bool CinTableEngine::Start()
    {
        return m_loaded || LoadManagedTable();
    }

    bool CinTableEngine::Activate()
    {
        if (!m_loaded)
            return false;
        m_active = true;
        return true;
    }

    void CinTableEngine::Deactivate()
    {
        m_active = false;
        ClearComposition();
    }

    bool CinTableEngine::ReloadTable(const std::wstring& text)
    {
        CinTableData replacement;
        if (!ParseCinTable(text, &replacement))
            return false;
        ClearComposition();
        m_table.Swap(replacement);
        m_loaded = true;
        return true;
    }

    void CinTableEngine::UnloadTable()
    {
        ClearComposition();
        m_table.ClearSecurely();
        m_loaded = false;
        m_active = false;
    }

    void CinTableEngine::Swap(CinTableEngine& other)
    {
        m_table.Swap(other.m_table);
        m_composition.swap(other.m_composition);
        std::swap(m_activeCandidates, other.m_activeCandidates);
        std::swap(m_pageStart, other.m_pageStart);
        std::swap(m_highlightedIndex, other.m_highlightedIndex);
        std::swap(m_loaded, other.m_loaded);
        std::swap(m_active, other.m_active);
        std::swap(m_waitingForSelection, other.m_waitingForSelection);
        std::swap(m_deleteCompositionOnError, other.m_deleteCompositionOnError);
    }

    bool CinTableEngine::IsLoaded() const
    {
        return m_loaded;
    }

    void CinTableEngine::SetDeleteCompositionOnError(bool enabled)
    {
        m_deleteCompositionOnError = enabled;
    }

    bool CinTableEngine::DeleteCompositionOnError() const
    {
        return m_deleteCompositionOnError;
    }

    void CinTableEngine::ClearComposition()
    {
        SecureClearString(&m_composition);
        m_activeCandidates = nullptr;
        m_pageStart = 0;
        m_highlightedIndex = 0;
        m_waitingForSelection = false;
    }

    void CinTableEngine::ResetCandidatesForComposition()
    {
        m_pageStart = 0;
        m_highlightedIndex = 0;
        m_waitingForSelection = false;
        const auto entry = m_table.entries.find(m_composition);
        m_activeCandidates = entry == m_table.entries.end() ? nullptr : &entry->second;
    }

    size_t CinTableEngine::VisibleCandidateCount() const
    {
        if (!m_activeCandidates || m_pageStart >= m_activeCandidates->size())
            return 0;
        return std::min(kVisibleCandidateCount, m_activeCandidates->size() - m_pageStart);
    }

    void CinTableEngine::WriteState(EngineState* state) const
    {
        if (!state)
            return;
        SecureClearEngineState(state);
        for (wchar_t character : m_composition) {
            const auto name = m_table.keyNames.find(character);
            if (name != m_table.keyNames.end())
                state->compositionText += name->second;
            else
                state->compositionText.push_back(character);
        }
        state->cursor = static_cast<unsigned int>(state->compositionText.size());
        state->compositionError = !m_composition.empty() &&
            m_table.prefixes.find(m_composition) == m_table.prefixes.end();

        const size_t visibleCount = VisibleCandidateCount();
        if (!visibleCount || !m_waitingForSelection)
            return;
        state->candidateVisible = true;
        state->candidateChanged = true;
        state->highlightedCandidate = static_cast<unsigned int>(m_highlightedIndex);
        state->candidateKeys = m_table.selectionKeys.substr(0, visibleCount);
        for (size_t index = 0; index < visibleCount; ++index) {
            if (index)
                state->candidatePage.push_back(0xffff);
            state->candidatePage += (*m_activeCandidates)[m_pageStart + index];
        }
    }

    bool CinTableEngine::CommitCandidate(size_t candidateIndex, EngineState* state)
    {
        if (!m_activeCandidates || candidateIndex >= VisibleCandidateCount() || !state)
            return false;
        const std::wstring committed = (*m_activeCandidates)[m_pageStart + candidateIndex];
        ClearComposition();
        SecureClearEngineState(state);
        state->committedText = committed;
        state->candidateCommitted = true;
        return true;
    }

    bool CinTableEngine::IsTableInputCharacter(wchar_t character) const
    {
        const wchar_t normalized = NormalizeCharacter(character);
        return m_table.inputCharacters.find(normalized) != m_table.inputCharacters.end() ||
            m_table.keyNames.find(normalized) != m_table.keyNames.end();
    }

    bool CinTableEngine::CanHandleKey(unsigned int keyCode) const
    {
        if (!m_active || !m_loaded)
            return false;

        const bool isTableInput = keyCode <= 0xffff &&
            IsTableInputCharacter(static_cast<wchar_t>(keyCode));
        if (m_waitingForSelection && m_activeCandidates) {
            if (SelectionIndexForKey(m_table.selectionKeys, keyCode,
                VisibleCandidateCount()) < VisibleCandidateCount())
                return true;
            if (keyCode == VK_RETURN || keyCode == VK_SPACE)
                return true;
            // Direction and page keys remain native host navigation. Once
            // Space opens selection mode and then cycles candidate pages.
            // Candidates use Enter, their displayed selection keys, or the mouse.
        }

        if (keyCode == VK_SPACE)
            return !m_composition.empty();
        if (keyCode == VK_ESCAPE || keyCode == VK_BACK)
            return !m_composition.empty();
        if (!isTableInput)
            return false;
        const wchar_t character = NormalizeCharacter(static_cast<wchar_t>(keyCode));
        return !m_composition.empty() || m_table.keyNames.find(character) != m_table.keyNames.end() ||
            m_table.prefixes.find(std::wstring(1, character)) != m_table.prefixes.end();
    }

    bool CinTableEngine::CancelComposition(EngineState* state)
    {
        if (!m_active || !state || m_composition.empty())
            return false;
        ClearComposition();
        WriteState(state);
        return true;
    }

    bool CinTableEngine::RecoverCompositionError(CompositionErrorPolicy policy, EngineState* state)
    {
        if (!m_active || !m_loaded || !state || m_composition.empty() ||
            m_table.prefixes.find(m_composition) != m_table.prefixes.end())
            return false;
        if (policy == CompositionErrorPolicy::DeleteAll)
            return CancelComposition(state);
        if (policy != CompositionErrorPolicy::DeleteInvalid)
            return false;

        // Check raw CIN roots, not their possibly multi-character display names.
        // A failed check must leave the entire original code untouched.
        for (size_t count = 1; count <= 2 && count < m_composition.size(); ++count) {
            std::wstring prefix = m_composition.substr(0, m_composition.size() - count);
            ScopedSecureWipe wipe(prefix.data(), prefix.size() * sizeof(wchar_t));
            if (m_table.prefixes.find(prefix) == m_table.prefixes.end())
                continue;
            SecureZeroMemory(m_composition.data() + prefix.size(), count * sizeof(wchar_t));
            m_composition.resize(prefix.size());
            ResetCandidatesForComposition();
            WriteState(state);
            return true;
        }
        WriteState(state);
        return false;
    }

    bool CinTableEngine::HandleKey(unsigned int keyCode, unsigned int, EngineState* state)
    {
        if (!m_active || !m_loaded || !state)
            return false;

        const bool isTableInput = keyCode <= 0xffff &&
            IsTableInputCharacter(static_cast<wchar_t>(keyCode));
        const std::wstring nextCode = isTableInput
            ? m_composition + NormalizeCharacter(static_cast<wchar_t>(keyCode))
            : std::wstring();

        if (m_waitingForSelection && m_activeCandidates) {
            const size_t selectionIndex = SelectionIndexForKey(m_table.selectionKeys,
                keyCode, VisibleCandidateCount());
            if (selectionIndex < VisibleCandidateCount())
                return CommitCandidate(selectionIndex, state);
            if (keyCode == VK_RETURN)
                return CommitCandidate(m_highlightedIndex, state);
            if (keyCode == VK_SPACE) {
                const size_t nextPageStart = m_pageStart + kVisibleCandidateCount;
                m_pageStart = nextPageStart < m_activeCandidates->size()
                    ? nextPageStart
                    : 0;
                m_highlightedIndex = 0;
                WriteState(state);
                return true;
            }
        }

        if (keyCode == VK_SPACE) {
            const auto direct = m_table.directEntries.find(m_composition);
            if (direct != m_table.directEntries.end()) {
                ClearComposition();
                SecureClearEngineState(state);
                state->committedText = direct->second;
                return true;
            }
        }
        if (keyCode == VK_SPACE && m_activeCandidates) {
            m_waitingForSelection = true;
            WriteState(state);
            return true;
        }
        if (keyCode == VK_SPACE) {
            if (m_composition.empty())
                return false;
            WriteState(state);
            return true;
        }

        if (keyCode == VK_ESCAPE) {
            if (m_composition.empty())
                return false;
            ClearComposition();
            WriteState(state);
            return true;
        }
        if (keyCode == VK_BACK) {
            if (m_composition.empty())
                return false;
            m_composition.back() = L'\0';
            m_composition.pop_back();
            ResetCandidatesForComposition();
            WriteState(state);
            return true;
        }
        if (isTableInput) {
            // Preserve native idle keys which occur only inside a code and have
            // no explicit root definition (including numeric selection keys).
            if (m_composition.empty() && m_table.prefixes.find(nextCode) == m_table.prefixes.end() &&
                m_table.keyNames.find(NormalizeCharacter(static_cast<wchar_t>(keyCode))) ==
                    m_table.keyNames.end())
                return false;
            // Retain invalid roots for correction, bounded by the CIN six-code limit.
            if (m_composition.size() >= 6) {
                WriteState(state);
                return true;
            }
            m_composition = nextCode;
            ResetCandidatesForComposition();
            WriteState(state);
            return true;
        }

        if (m_deleteCompositionOnError && !m_composition.empty()) {
            ClearComposition();
            WriteState(state);
            return true;
        }
        return false;
    }
}
