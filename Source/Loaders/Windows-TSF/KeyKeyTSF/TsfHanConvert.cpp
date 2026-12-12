// Traditional/Simplified output conversion used at the TSF commit boundary.

#include "TsfHanConvert.h"

#include "../../../ModulePackages/OVOFHanConvert/VXHCTC2SCTable.h"

namespace
{
    wchar_t ConvertCharacter(wchar_t character)
    {
        const unsigned int key = static_cast<unsigned int>(character);
        size_t first = 0;
        size_t last = vxTC2SCTableSize;
        while (first < last) {
            const size_t middle = first + (last - first) / 2;
            const unsigned short tableKey = vxTC2SCTable[middle * 2];
            if (tableKey < key) {
                first = middle + 1;
            }
            else if (tableKey > key) {
                last = middle;
            }
            else {
                return static_cast<wchar_t>(vxTC2SCTable[middle * 2 + 1]);
            }
        }
        return character;
    }
}

namespace KeyKeyTSF
{
    std::wstring TraditionalToSimplified(const std::wstring& text)
    {
        std::wstring converted(text);
        for (wchar_t& character : converted)
            character = ConvertCharacter(character);
        return converted;
    }
}
