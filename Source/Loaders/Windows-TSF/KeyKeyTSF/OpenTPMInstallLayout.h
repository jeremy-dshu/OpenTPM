#pragma once

#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <string>
#include "CinInputMethod.h"

namespace KeyKeyTSF::InstallLayout
{
    namespace fs = std::filesystem;

    inline const wchar_t* MethodDirectory(InputMethod method)
    {
        switch (method) {
        case InputMethod::Easy: return L"easy";
        case InputMethod::Cangjie: return L"cnscj";
        case InputMethod::Generic: return L"generic";
        default: return nullptr;
        }
    }

    inline std::wstring NativePath(const fs::path& path)
    {
        std::wstring value = path.native();
        if (path.is_absolute() && path.root_name().native().size() == 2 && value[1] == L':') {
            for (auto& character : value) if (character == L'/') character = L'\\';
            value.insert(0, L"\\\\?\\");
        }
        return value;
    }

    inline bool SafeDirectory(const fs::path& path, bool allowMissing = false)
    {
        if (path.empty() || !path.is_absolute()) return false;
        for (fs::path current = path; !current.empty();) {
            const DWORD attributes = GetFileAttributesW(NativePath(current).c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) {
                const DWORD error = GetLastError();
                if (!allowMissing || (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND))
                    return false;
            }
            else if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
                return false;
            const fs::path parent = current.parent_path();
            if (parent == current) break;
            current = parent;
        }
        return true;
    }

    inline fs::path PersonalRoot()
    {
        PWSTR value = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY,
            nullptr, &value)) || !value) return {};
        fs::path result = fs::path(value) / L"o_tpm";
        CoTaskMemFree(value);
        return SafeDirectory(result, true) ? result : fs::path();
    }

    inline bool EnsurePersonalDirectories(const fs::path& root)
    {
        if (root.empty() || !SafeDirectory(root, true)) return false;
        for (const wchar_t* name : { L"", L"user", L"effect", L"easy", L"cnscj", L"generic" }) {
            const fs::path path = *name ? root / name : root;
            if (!SafeDirectory(path, true)) return false;
            if (!CreateDirectoryW(path.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
                return false;
            if (!SafeDirectory(path)) return false;
        }
        return true;
    }

    inline bool EnsurePersonalDirectories()
    {
        return EnsurePersonalDirectories(PersonalRoot());
    }

    inline fs::path ProgramRoot(HINSTANCE module)
    {
        wchar_t value[32768] = {};
        const DWORD length = GetModuleFileNameW(module, value, ARRAYSIZE(value));
        if (!length || length >= ARRAYSIZE(value)) return {};
        fs::path path(value);
        if (_wcsicmp(path.filename().c_str(), L"KeyKeyTSF.dll")) {
            DWORD size = sizeof(value);
            if (RegGetValueW(HKEY_LOCAL_MACHINE,
                L"SOFTWARE\\Classes\\CLSID\\{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}\\InprocServer32",
                nullptr, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, value, &size) != ERROR_SUCCESS)
                return {};
            path = value;
        }
        if (_wcsicmp(path.filename().c_str(), L"KeyKeyTSF.dll")) return {};
        const fs::path architecture = path.parent_path();
        if (_wcsicmp(architecture.filename().c_str(), L"x86") &&
            _wcsicmp(architecture.filename().c_str(), L"x64")) return {};
        const fs::path root = architecture.parent_path();
        return SafeDirectory(root) ? root : fs::path();
    }

    inline unsigned InitialMethods(HINSTANCE module)
    {
        const fs::path root = ProgramRoot(module);
        if (root.empty()) return 0;
        const unsigned value = GetPrivateProfileIntW(L"OpenTPM", L"Methods", 0,
            (root / L"installation.ini").c_str());
        return value <= 7 ? value : 0;
    }

    inline unsigned InstalledMethods(HINSTANCE module)
    {
        const fs::path root = ProgramRoot(module);
        if (root.empty()) return 0;
        const fs::path manifest = root / L"installation.ini";
        const unsigned initial = GetPrivateProfileIntW(L"OpenTPM", L"Methods", 0, manifest.c_str());
        const unsigned value = GetPrivateProfileIntW(L"OpenTPM", L"MethodManager", 0, manifest.c_str()) == 1
            ? GetPrivateProfileIntW(L"OpenTPM", L"AvailableMethods", initial, manifest.c_str()) : initial;
        return value <= 7 ? value : 0;
    }

    inline fs::path FactoryTable(HINSTANCE module, InputMethod method)
    {
        if (!ValidInputMethod(method) || method == InputMethod::Generic ||
            !(InstalledMethods(module) & (1u << static_cast<unsigned>(method)))) return {};
        const fs::path root = ProgramRoot(module);
        const fs::path folder = root / MethodDirectory(method);
        if (root.empty() || !SafeDirectory(folder)) return {};
        const fs::path file = folder / L"default.cin";
        const DWORD attributes = GetFileAttributesW(file.c_str());
        return attributes != INVALID_FILE_ATTRIBUTES &&
            !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ? file : fs::path();
    }
}
