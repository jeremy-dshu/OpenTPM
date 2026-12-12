#pragma once

#include <windows.h>

namespace KeyKeyTSF
{
    inline bool IsNativeApplicationKey(WPARAM virtualKey)
    {
        switch (virtualKey) {
        case VK_TAB:
        case VK_PRIOR:
        case VK_NEXT:
        case VK_END:
        case VK_HOME:
        case VK_LEFT:
        case VK_UP:
        case VK_RIGHT:
        case VK_DOWN:
        case VK_INSERT:
        case VK_DELETE:
            return true;
        default:
            return false;
        }
    }
}
