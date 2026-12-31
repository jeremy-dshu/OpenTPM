#include "TsfInputScopePolicy.h"
#include <cstdio>
#include <initializer_list>

int wmain()
{
    using KeyKeyTSF::ClassifyInputScope;
    using KeyKeyTSF::ClassifyInputScopes;
    using KeyKeyTSF::InputScopePolicy;

    if (ClassifyInputScope(IS_PASSWORD) != InputScopePolicy::Secure ||
        ClassifyInputScope(IS_NUMERIC_PASSWORD) != InputScopePolicy::Secure ||
        ClassifyInputScope(IS_PRIVATE) != InputScopePolicy::Secure)
        return 1;

    if (ClassifyInputScope(IS_DIGITS) != InputScopePolicy::NumericDirect)
        return 2;

    if (ClassifyInputScope(IS_NUMBER) != InputScopePolicy::Normal ||
        ClassifyInputScope(IS_DEFAULT) != InputScopePolicy::Normal)
        return 3;

    const InputScope numericScopes[] = { IS_DEFAULT, IS_DIGITS };
    if (ClassifyInputScopes(numericScopes, 2) != InputScopePolicy::NumericDirect)
        return 4;

    const InputScope secureScopes[] = { IS_DIGITS, IS_PRIVATE };
    if (ClassifyInputScopes(secureScopes, 2) != InputScopePolicy::Secure)
        return 5;

    if (ClassifyInputScopes(nullptr, 0) != InputScopePolicy::Normal)
        return 6;

    for (InputScope pin : { IS_NUMERIC_PIN, IS_ALPHANUMERIC_PIN, IS_ALPHANUMERIC_PIN_SET }) {
        const InputScope mixed[] = { IS_DIGITS, pin };
        const InputScope reversed[] = { pin, IS_DIGITS };
        if (ClassifyInputScope(pin) != InputScopePolicy::Secure ||
            ClassifyInputScopes(mixed, 2) != InputScopePolicy::Secure ||
            ClassifyInputScopes(reversed, 2) != InputScopePolicy::Secure)
            return 7;
    }

    std::puts("case=scope_policy_and_mixed_pin passed=1\ncases=1 failures=0");
    return 0;
}
