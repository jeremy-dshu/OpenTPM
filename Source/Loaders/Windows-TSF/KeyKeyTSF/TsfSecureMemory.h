#pragma once

#include <windows.h>
#include <string>

#include "SecureString.h"
#include "TsfEngineState.h"

namespace KeyKeyTSF
{
    class ScopedSecureWipe final
    {
    public:
        ScopedSecureWipe(void* buffer, size_t byteCount)
            : m_buffer(buffer), m_byteCount(byteCount)
        {
        }

        ~ScopedSecureWipe()
        {
            if (m_buffer && m_byteCount)
                SecureZeroMemory(m_buffer, m_byteCount);
        }

        ScopedSecureWipe(const ScopedSecureWipe&) = delete;
        ScopedSecureWipe& operator=(const ScopedSecureWipe&) = delete;

    private:
        void* m_buffer;
        size_t m_byteCount;
    };

    inline void SecureClearEngineString(std::wstring* value)
    {
        if (!value)
            return;
        SecureClearString(value);
        value->shrink_to_fit();
    }

    inline void SecureClearEngineState(EngineState* state)
    {
        if (!state)
            return;
        SecureClearEngineString(&state->committedText);
        SecureClearEngineString(&state->compositionText);
        SecureClearEngineString(&state->compositionAttributes);
        SecureClearEngineString(&state->candidatePage);
        SecureClearEngineString(&state->candidateKeys);
        state->cursor = 0;
        state->highlightedCandidate = 0;
        state->candidateVisible = false;
        state->candidateChanged = false;
        state->candidateCommitted = false;
        state->compositionError = false;
    }
}
