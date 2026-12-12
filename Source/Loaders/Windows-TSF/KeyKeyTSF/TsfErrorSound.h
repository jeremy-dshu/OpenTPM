#pragma once

#include <windows.h>
#include <string>
struct IFileOpenDialog;
#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
#include <vector>
#endif

namespace KeyKeyTSF
{
    class ErrorSound final
    {
    public:
        static bool Enabled();
        static bool SetEnabled(bool enabled);
        static std::wstring Directory();
        static std::wstring FileName();
        static bool SetFileName(const std::wstring& name);
        static bool IsDefault();
        static bool UseDefault();
        static bool HasCustomFiles();
        static HRESULT Import(HWND owner, const std::wstring& source);
        static HRESULT ChooseFile(HWND owner, bool chinese, bool existing = false);

        void Update(bool compositionError);
        void Reset();

#if defined(KEYKEY_TSF_ERROR_SOUND_TEST)
        static void SetTestStorage(const std::wstring& directory,
            const std::wstring& registrySubkey);
        static void SetTestPlayback(void (*callback)(const std::wstring&));
        static void SetTestBackground(bool enabled, void (*beforeDecode)() = nullptr);
        static bool WaitForTestPlayback(DWORD timeout);
        static void SetTestMediaUnavailable(bool unavailable);
        static bool DecodeForTest(const std::wstring& path, std::vector<BYTE>* wave);
        static void SetTestPicker(HRESULT (*callback)(IFileOpenDialog*),
            const std::wstring& selection = {});
        static void SetTestCopyFailure(HRESULT result);
#endif

    private:
        bool m_error = false;
        LONG m_generation = 0;
    };
}
