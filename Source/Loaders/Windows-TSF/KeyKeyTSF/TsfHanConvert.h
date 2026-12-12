// Traditional/Simplified output conversion used at the TSF commit boundary.
#pragma once

#include <string>

namespace KeyKeyTSF
{
    // Converts only committed text. Candidate strings and composition text are
    // intentionally outside this API so they remain in the table's language.
    std::wstring TraditionalToSimplified(const std::wstring& text);
}
