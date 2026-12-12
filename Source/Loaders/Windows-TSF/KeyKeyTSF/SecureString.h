#pragma once

#include <windows.h>
#include <string>

namespace KeyKeyTSF
{
    inline void SecureClearString(std::wstring* value)
    {
        if (!value)
            return;
        if (!value->empty())
            SecureZeroMemory(value->data(), value->size() * sizeof(wchar_t));
        value->clear();
    }
}
