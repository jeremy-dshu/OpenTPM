#include "CinTableStorage.h"

#include <cstdio>
#include <string>
#include <windows.h>

HINSTANCE g_moduleInstance = nullptr;

int wmain(int argumentCount, wchar_t* arguments[])
{
    if (argumentCount != 2) {
        std::fputs("usage: CinTableMigration <utf8-cin-path>\n", stderr);
        return 64;
    }

    g_moduleInstance = GetModuleHandleW(nullptr);
    if (!g_moduleInstance || !KeyKeyTSF::CinTableStorage::ImportTable(arguments[1])) {
        std::fputs("DPAPI import failed\n", stderr);
        return 2;
    }

    std::wstring verified;
    const bool succeeded = KeyKeyTSF::CinTableStorage::ReadManagedTable(&verified);
    if (!verified.empty())
        SecureZeroMemory(verified.data(), verified.size() * sizeof(wchar_t));
    verified.clear();
    if (!succeeded) {
        std::fputs("DPAPI verification failed\n", stderr);
        return 3;
    }

    std::puts("DPAPI import and verification succeeded");
    return 0;
}
