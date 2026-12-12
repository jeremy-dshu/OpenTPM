#pragma once

#include <windows.h>
#include <objbase.h>

#pragma managed(push, off)
using CininputMain = int(__cdecl*)();

inline DWORD WINAPI CininputStaThread(void* parameter)
{
    const auto run = *static_cast<CininputMain*>(parameter);
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized)) return 2;
    const int result = run();
    CoUninitialize();
    return static_cast<DWORD>(result);
}

inline int StartCininputOnSta(CininputMain run)
{
    // CRT startup can enter on an existing MTA. File dialogs require our own
    // STA, and the calling thread keeps the function pointer alive until exit.
    HANDLE thread = CreateThread(nullptr, 0, CininputStaThread, &run, 0, nullptr);
    if (!thread) return 2;
    WaitForSingleObject(thread, INFINITE);
    DWORD result = 2;
    GetExitCodeThread(thread, &result);
    CloseHandle(thread);
    return static_cast<int>(result);
}
#pragma managed(pop)
