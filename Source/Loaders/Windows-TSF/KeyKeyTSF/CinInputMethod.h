#pragma once

#include <string>
#include <sstream>
#include <guiddef.h>

namespace KeyKeyTSF
{
    enum class InputMethod : unsigned { Easy, Cangjie, Generic };

    inline const GUID kInputMethodProfiles[] = {
        { 0xf0cb6b4b, 0xf0b7, 0x4b49, { 0xa4, 0x4c, 0x6d, 0xe1, 0xc4, 0x1f, 0xe2, 0x8e } },
        { 0x142e226e, 0x7318, 0x479c, { 0x87, 0x34, 0xda, 0x43, 0xc2, 0x92, 0x95, 0x32 } },
        { 0xf5be1dd9, 0x25a9, 0x46ad, { 0x99, 0xfd, 0x2c, 0xfa, 0xba, 0xe9, 0x8d, 0xc2 } }
    };

    inline bool InputMethodFromProfile(REFGUID profile, InputMethod* method)
    {
        if (!method) return false;
        for (unsigned index = 0; index != 3; ++index) {
            if (IsEqualGUID(profile, kInputMethodProfiles[index])) {
                *method = static_cast<InputMethod>(index);
                return true;
            }
        }
        return false;
    }

    inline const wchar_t* InputMethodProfileDescription(InputMethod method)
    {
        switch (method) {
        case InputMethod::Easy:
            return L"OpenTPM\u8f15\u9b06\u8a5e\u5eab";
        case InputMethod::Cangjie:
            return L"OpenTPM\u5168\u5b57\u5eab\u5009\u9821";
        case InputMethod::Generic:
            return L"OpenTPM\u901a\u7528\u8f38\u5165";
        default:
            return nullptr;
        }
    }

    inline bool ValidInputMethod(InputMethod method)
    {
        return static_cast<unsigned>(method) <= static_cast<unsigned>(InputMethod::Generic);
    }

    // Empty means the original/default managed table. Replacements are immutable
    // encrypted versions, so a cancelled import never overwrites a selected table.
    inline bool ValidTableVersion(const std::wstring& version)
    {
        if (version.empty()) return true;
        if (version.size() != 32) return false;
        for (wchar_t character : version)
            if (!((character >= L'0' && character <= L'9') ||
                (character >= L'A' && character <= L'F'))) return false;
        return true;
    }

    struct InputMethodConfiguration
    {
        InputMethod selected = InputMethod::Easy;
        std::wstring versions[3];
    };

    inline bool ParseInputConfiguration(const std::wstring& text,
        InputMethodConfiguration* configuration)
    {
        if (!configuration) return false;
        std::wistringstream input(text);
        unsigned selected = 0;
        InputMethodConfiguration parsed;
        std::wstring extra;
        if (!(input >> selected >> parsed.versions[0] >> parsed.versions[1] >>
            parsed.versions[2]) || selected > 2 || (input >> extra)) return false;
        for (auto& version : parsed.versions) {
            if (version == L"-") version.clear();
            if (!ValidTableVersion(version)) return false;
        }
        parsed.selected = static_cast<InputMethod>(selected);
        *configuration = parsed;
        return true;
    }

    inline bool FormatInputConfiguration(const InputMethodConfiguration& configuration,
        std::wstring* text)
    {
        if (!text || !ValidInputMethod(configuration.selected)) return false;
        std::wostringstream output;
        output << static_cast<unsigned>(configuration.selected);
        for (const auto& version : configuration.versions) {
            if (!ValidTableVersion(version)) return false;
            output << L' ' << (version.empty() ? L"-" : version);
        }
        *text = output.str();
        return true;
    }
}
