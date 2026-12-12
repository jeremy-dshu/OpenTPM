#pragma once

#include <windows.h>
#include <ctfutb.h>
#include <string>
#include "CinTableEngine.h"
#include "CinInputMethod.h"

namespace KeyKeyTSF
{
    namespace FunctionMenu
    {
        enum class Language { TraditionalChinese, English };

        Language LanguageForLocale(const wchar_t* locale);
        Language UserLanguage();
        HRESULT SetLanguage(Language language);
        CompositionErrorPolicy ErrorPolicy();
        HRESULT SetErrorPolicy(CompositionErrorPolicy policy);
        InputMethodConfiguration InputConfiguration();
        HRESULT ReadInputConfiguration(InputMethodConfiguration* configuration);
        HRESULT SetInputConfiguration(const InputMethodConfiguration& configuration,
            const InputMethodConfiguration* expected = nullptr);
        HRESULT ChooseCin(HWND owner, InputMethod method, std::wstring* version);
#if defined(KEYKEY_TSF_FUNCTION_MENU_TEST)
        void SetTestSettingsKey(const std::wstring& key);
        void SetTestCinPicker(HRESULT (*picker)(InputMethod, std::wstring*));
#endif
        // The caller owns the root menu; GetSubMenu(root, 0) is the popup.
        HMENU Load(Language language, bool simplifiedOutput = false);
        HRESULT CopyToTsf(HMENU popup, ITfMenu* menu);
        HRESULT LoadAboutText(Language language, std::wstring& text);
        HRESULT ShowAbout(Language language);
    }
}
