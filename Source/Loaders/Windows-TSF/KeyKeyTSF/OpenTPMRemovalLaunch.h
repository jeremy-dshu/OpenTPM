#pragma once

#if !defined(OPENTPM_USER_SETUP_TEST)
#include <exdisp.h>
#include <shldisp.h>
#include <shlguid.h>
#include <wrl/client.h>

namespace
{
    void LaunchUserRemoval(const wchar_t* requestedRoot)
    {
        ValidateRemovalRoot(requestedRoot);
        const fs::path root = ProgramPath(requestedRoot, false);
        const fs::path wizard = root / L"OpenTPM-Uninstall.exe";
        RequireProtectedFile(wizard);

        // Settings may start us elevated. Use the interactive desktop's Shell,
        // not our linked token (which could belong to a different administrator).
        const HWND desktop = GetShellWindow();
        DWORD shellProcess = 0, shellSession = 0, currentSession = 0;
        Require(desktop && GetWindowThreadProcessId(desktop, &shellProcess) &&
            ProcessIdToSessionId(shellProcess, &shellSession) &&
            ProcessIdToSessionId(GetCurrentProcessId(), &currentSession) && shellSession == currentSession,
            "Cannot locate the current interactive desktop");
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, shellProcess);
        Require(process != nullptr, "Cannot inspect desktop identity");
        HANDLE token = nullptr;
        const BOOL opened = OpenProcessToken(process, TOKEN_QUERY, &token);
        CloseHandle(process);
        Require(opened != FALSE, "Cannot inspect desktop token");
        TOKEN_ELEVATION elevation = {};
        DWORD size = 0;
        const BOOL read = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
        CloseHandle(token);
        Require(read && !elevation.TokenIsElevated, "The interactive desktop must not be elevated");

        using Microsoft::WRL::ComPtr;
        ComPtr<IShellWindows> windows;
        Require(SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER,
            IID_PPV_ARGS(windows.GetAddressOf()))), "Cannot contact the desktop Shell");
        VARIANT location = {}, empty = {};
        location.vt = VT_I4;
        location.lVal = CSIDL_DESKTOP;
        long desktopWindow = 0;
        ComPtr<IDispatch> desktopDispatch;
        Require(SUCCEEDED(windows->FindWindowSW(&location, &empty, SWC_DESKTOP, &desktopWindow,
            SWFO_NEEDDISPATCH, desktopDispatch.GetAddressOf())) && desktopDispatch,
            "Cannot locate desktop automation");
        ComPtr<IServiceProvider> services;
        ComPtr<IShellBrowser> browser;
        Require(SUCCEEDED(desktopDispatch.As(&services)) &&
            SUCCEEDED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(browser.GetAddressOf()))),
            "Cannot access the desktop browser");
        HWND browserWindow = nullptr;
        Require(SUCCEEDED(browser->GetWindow(&browserWindow)) && browserWindow == desktop,
            "Desktop automation does not match the interactive Shell");
        ComPtr<IShellView> view;
        ComPtr<IDispatch> background;
        ComPtr<IShellFolderViewDual> folder;
        ComPtr<IDispatch> application;
        ComPtr<IShellDispatch2> shell;
        Require(SUCCEEDED(browser->QueryActiveShellView(view.GetAddressOf())), "Cannot access the desktop view");
        Require(SUCCEEDED(view->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(background.GetAddressOf()))) &&
            SUCCEEDED(background.As(&folder)), "Cannot access desktop view automation");
        Require(SUCCEEDED(folder->get_Application(application.GetAddressOf())) && SUCCEEDED(application.As(&shell)),
            "Cannot access the desktop launch service");

        std::unique_ptr<OLECHAR, decltype(&SysFreeString)> file(SysAllocString(wizard.c_str()), SysFreeString);
        std::unique_ptr<OLECHAR, decltype(&SysFreeString)> directory(SysAllocString(root.c_str()), SysFreeString);
        Require(file && directory, "Cannot prepare the removal launch");
        VARIANT workingDirectory = {}, show = {};
        workingDirectory.vt = VT_BSTR;
        workingDirectory.bstrVal = directory.get();
        show.vt = VT_I4;
        show.lVal = SW_SHOWNORMAL;
        // Let Explorer activate the wizard if permitted. A denial must not block removal.
        const HRESULT foreground = CoAllowSetForegroundWindow(shell.Get(), nullptr);
        // Only this protected installation's wizard is allowed; no removal flags
        // are forwarded. The user still confirms removal in its normal UI.
        Require(SUCCEEDED(shell->ShellExecute(file.get(), empty, workingDirectory, empty, show)),
            "Cannot launch the removal wizard from the desktop");
        std::printf("UNINSTALL_DESKTOP_LAUNCH session=%lu shell=%lu foreground_hr=0x%08lX\n",
            shellSession, shellProcess, static_cast<unsigned long>(foreground));
    }
}
#endif
