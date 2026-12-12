#pragma once
#include <wincrypt.h>

namespace
{
    std::wstring UserInputRemovalScript()
    {
        return LR"PS(
$ErrorActionPreference = 'Stop'
$targets = @(
 '0404:{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}{F0CB6B4B-F0B7-4B49-A44C-6DE1C41FE28E}',
 '0404:{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}{142E226E-7318-479C-8734-DA43C2929532}',
 '0404:{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}{F5BE1DD9-25A9-46AD-99FD-2CFABAE98DC2}'
)
$languages = Get-WinUserLanguageList
$expected = @(foreach ($language in $languages) {
 [pscustomobject]@{ LanguageTag=$language.LanguageTag; Tips=@($language.InputMethodTips | Where-Object { $targets -notcontains $_ }) }
})
$changed = $false
foreach ($language in $languages) {
 for ($i = $language.InputMethodTips.Count - 1; $i -ge 0; --$i) {
  if ($targets -contains $language.InputMethodTips[$i]) {
   $language.InputMethodTips.RemoveAt($i)
   $changed = $true
  }
 }
}
if ($changed) { Set-WinUserLanguageList -LanguageList $languages -Force }
$readback = Get-WinUserLanguageList
$actual = @(foreach ($language in $readback) { $language })
if ($actual.Count -ne $expected.Count) { throw 'User language list changed unexpectedly.' }
for ($i = 0; $i -lt $expected.Count; ++$i) {
 if ($actual[$i].LanguageTag -cne $expected[$i].LanguageTag) { throw 'User language order changed unexpectedly.' }
 $tips = @($actual[$i].InputMethodTips)
 foreach ($tip in $tips) { if ($targets -contains $tip) { throw 'OpenTPM remains in the user input list.' } }
 # Windows may supply a fallback when removing the language's only input method.
 if ($expected[$i].Tips.Count -eq 0) { continue }
 if ($tips.Count -ne $expected[$i].Tips.Count) { throw 'Other user input methods changed unexpectedly.' }
 for ($j = 0; $j -lt $tips.Count; ++$j) {
  if ($tips[$j] -cne $expected[$i].Tips[$j]) { throw 'Other user input method order changed unexpectedly.' }
 }
}
Write-Output 'OpenTPM user input list removal verified.'
)PS";
    }

    DWORD RunRemovalPowerShell(const std::wstring& script)
    {
        // A native intermediary can inherit PowerShell 7's module path. The
        // Windows PowerShell child must load only its own system modules.
        const std::wstring commandScript = L"$env:PSModulePath = $PSHOME + '\\Modules'\n" + script;
        wchar_t system[MAX_PATH] = {};
        const UINT length = GetSystemDirectoryW(system, ARRAYSIZE(system));
        Require(length && length < ARRAYSIZE(system), "Cannot locate system PowerShell");
        const std::wstring program = std::wstring(system) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
        DWORD encodedSize = 0;
        const DWORD bytes = static_cast<DWORD>(commandScript.size() * sizeof(wchar_t));
        Require(CryptBinaryToStringW(reinterpret_cast<const BYTE*>(commandScript.data()), bytes,
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &encodedSize) != FALSE,
            "Cannot encode user input removal command");
        std::wstring encoded(encodedSize, L'\0');
        Require(CryptBinaryToStringW(reinterpret_cast<const BYTE*>(commandScript.data()), bytes,
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, encoded.data(), &encodedSize) != FALSE,
            "Cannot encode user input removal command");
        encoded.resize(wcslen(encoded.c_str()));
        std::wstring command = L"\"" + program + L"\" -NoProfile -NonInteractive -EncodedCommand " + encoded;
        Require(command.size() < 32767, "User input removal command is too long");
        STARTUPINFOW startup = { sizeof(startup) };
        PROCESS_INFORMATION process = {};
        Require(CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW, nullptr, system, &startup, &process) != FALSE,
            "Cannot start original-user input removal");
        CloseHandle(process.hThread);
        DWORD result = 1603;
        const bool completed = WaitForSingleObject(process.hProcess, INFINITE) == WAIT_OBJECT_0 &&
            GetExitCodeProcess(process.hProcess, &result);
        CloseHandle(process.hProcess);
        Require(completed, "Cannot read user input removal result");
        return result;
    }

    void PreflightUserRemoval()
    {
        RequireUnelevated();
        for (const wchar_t* path : { kUserTip, L"Control Panel\\International\\User Profile",
            L"Software\\Microsoft\\CTF\\SortOrder\\AssemblyItem" })
            RequirePlainRegistryTree(UserHive(), path);
    }

#if defined(OPENTPM_USER_SETUP_TEST)
    DWORD (*g_testUserInputRemoval)(const std::wstring&) = nullptr;
#endif

    void RemoveUserInput()
    {
        PreflightUserRemoval();
        const std::wstring script = UserInputRemovalScript();
#if defined(OPENTPM_USER_SETUP_TEST)
        Require(g_testUserInputRemoval != nullptr, "User input test runner was not isolated");
        const DWORD result = g_testUserInputRemoval(script);
#else
        const DWORD result = RunRemovalPowerShell(
            L"Import-Module (Join-Path $PSHOME 'Modules\\International\\International.psd1') -ErrorAction Stop;\n" + script);
#endif
        Require(result == 0, "Original-user input list cleanup did not complete");
        std::puts("USER_INPUT_REMOVAL verified=1");
    }
}
