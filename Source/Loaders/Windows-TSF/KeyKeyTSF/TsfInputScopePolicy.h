#pragma once

#include <cstddef>
#include <inputscope.h>

namespace KeyKeyTSF
{
    enum class InputScopePolicy
    {
        Normal,
        NumericDirect,
        Secure,
    };

    inline InputScopePolicy ClassifyInputScope(InputScope scope)
    {
        switch (scope) {
        case IS_PASSWORD:
        case IS_NUMERIC_PASSWORD:
        case IS_NUMERIC_PIN:
        case IS_ALPHANUMERIC_PIN:
        case IS_ALPHANUMERIC_PIN_SET:
        case IS_PRIVATE:
            return InputScopePolicy::Secure;
        case IS_DIGITS:
            return InputScopePolicy::NumericDirect;
        default:
            return InputScopePolicy::Normal;
        }
    }

    inline InputScopePolicy ClassifyInputScopes(const InputScope* scopes,
        size_t scopeCount)
    {
        InputScopePolicy result = InputScopePolicy::Normal;
        for (size_t index = 0; scopes && index < scopeCount; ++index) {
            const InputScopePolicy policy = ClassifyInputScope(scopes[index]);
            if (policy == InputScopePolicy::Secure)
                return policy;
            if (policy == InputScopePolicy::NumericDirect)
                result = policy;
        }
        return result;
    }
}
