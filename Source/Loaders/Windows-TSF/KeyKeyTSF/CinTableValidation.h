#pragma once

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "SecureString.h"

namespace KeyKeyTSF
{
    namespace CinValidationDetail
    {
        constexpr size_t kMaxEntries = 500000;
        constexpr size_t kMaxUniqueCodes = 250000;
        constexpr size_t kMaxPrefixes = 1000000;
        constexpr size_t kMaxCandidateUnits = 4000000;

        inline std::wstring_view Trim(std::wstring_view value)
        {
            const size_t first = value.find_first_not_of(L" \t\r\n");
            if (first == std::wstring_view::npos)
                return {};
            const size_t last = value.find_last_not_of(L" \t\r\n");
            return value.substr(first, last - first + 1);
        }

        inline bool Directive(std::wstring_view line, std::wstring_view name,
            std::wstring_view* argument)
        {
            if (line.substr(0, name.size()) != name ||
                (line.size() > name.size() && line[name.size()] != L' ' &&
                    line[name.size()] != L'\t')) {
                return false;
            }
            *argument = Trim(line.substr(name.size()));
            return true;
        }

        inline bool SplitEntry(std::wstring_view line, std::wstring_view* code,
            std::wstring_view* candidate)
        {
            const size_t separator = line.find_first_of(L" \t");
            if (separator == std::wstring_view::npos)
                return false;
            *code = Trim(line.substr(0, separator));
            *candidate = Trim(line.substr(separator + 1));
            return !code->empty() && !candidate->empty();
        }

        inline bool UnsafeText(std::wstring_view value)
        {
            for (wchar_t character : value) {
                if (character < 0x20 ||
                    (character >= 0x7f && character <= 0x9f) ||
                    character == 0x2028 || character == 0x2029 ||
                    character == 0xfffe || character == 0xffff) {
                    return true;
                }
            }
            return false;
        }

        inline bool ValidSelectionKeys(std::wstring_view keys)
        {
            if (keys.empty() || keys.size() > 10 || UnsafeText(keys))
                return false;
            std::unordered_set<wchar_t> seen;
            for (wchar_t character : keys) {
                if (iswspace(character) ||
                    !seen.insert(static_cast<wchar_t>(towlower(character))).second) {
                    return false;
                }
            }
            return true;
        }
    }

    struct CinTableData final
    {
        std::unordered_map<std::wstring, std::vector<std::wstring>> entries;
        std::unordered_map<std::wstring, std::wstring> directEntries;
        std::unordered_set<std::wstring> prefixes;
        std::unordered_set<wchar_t> inputCharacters;
        std::unordered_map<wchar_t, std::wstring> keyNames;
        std::wstring selectionKeys;

        CinTableData() = default;
        CinTableData(const CinTableData&) = delete;
        CinTableData& operator=(const CinTableData&) = delete;

        ~CinTableData()
        {
            ClearSecurely();
        }

        void ClearSecurely()
        {
            while (!entries.empty()) {
                auto node = entries.extract(entries.begin());
                SecureClearString(&node.key());
                for (std::wstring& candidate : node.mapped())
                    SecureClearString(&candidate);
            }
            while (!directEntries.empty()) {
                auto node = directEntries.extract(directEntries.begin());
                SecureClearString(&node.key());
                SecureClearString(&node.mapped());
            }
            while (!prefixes.empty()) {
                auto node = prefixes.extract(prefixes.begin());
                SecureClearString(&node.value());
            }
            inputCharacters.clear();
            for (auto& name : keyNames)
                SecureClearString(&name.second);
            keyNames.clear();
            SecureClearString(&selectionKeys);
        }

        void Swap(CinTableData& other)
        {
            entries.swap(other.entries);
            directEntries.swap(other.directEntries);
            prefixes.swap(other.prefixes);
            inputCharacters.swap(other.inputCharacters);
            keyNames.swap(other.keyNames);
            selectionKeys.swap(other.selectionKeys);
        }
    };

    inline bool ParseCinTable(const std::wstring& text, CinTableData* result)
    {
        if (!result || text.empty() || text.size() > 16 * 1024 * 1024)
            return false;
        for (wchar_t character : text) {
            if (character == L'\0' ||
                (character < 0x20 && character != L'\n' &&
                    character != L'\r' && character != L'\t')) {
                return false;
            }
        }

        CinTableData parsed;
        bool inDirect = false;
        bool sawDirectBegin = false;
        bool inKeyNames = false;
        bool inCharacters = false;
        bool sawCharacterBegin = false;
        size_t entryCount = 0;
        size_t candidateUnits = 0;
        size_t offset = 0;
        while (offset < text.size()) {
            size_t next = text.find(L'\n', offset);
            if (next == std::wstring::npos)
                next = text.size();
            if (next - offset > 64 * 1024)
                return false;
            const std::wstring_view line = CinValidationDetail::Trim(
                std::wstring_view(text.data() + offset, next - offset));
            offset = next < text.size() ? next + 1 : text.size();
            if (line.empty())
                continue;

            std::wstring_view argument;
            if (CinValidationDetail::Directive(line, L"%direct", &argument)) {
                if (argument == L"begin") {
                    if (sawDirectBegin || inKeyNames || inCharacters || sawCharacterBegin)
                        return false;
                    sawDirectBegin = true;
                    inDirect = true;
                    continue;
                }
                if (argument == L"end") {
                    if (!inDirect || parsed.directEntries.empty())
                        return false;
                    inDirect = false;
                    continue;
                }
                return false;
            }
            if (inDirect) {
                std::wstring_view code;
                std::wstring_view output;
                if (!CinValidationDetail::SplitEntry(line, &code, &output) ||
                    code.size() > 6 || output.size() > 1024 ||
                    CinValidationDetail::UnsafeText(code) ||
                    CinValidationDetail::UnsafeText(output) ||
                    entryCount >= CinValidationDetail::kMaxEntries ||
                    candidateUnits > CinValidationDetail::kMaxCandidateUnits - output.size() ||
                    parsed.directEntries.size() + parsed.entries.size() >=
                        CinValidationDetail::kMaxUniqueCodes) {
                    return false;
                }
                std::wstring normalized(code);
                std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                    [](wchar_t character) {
                        return static_cast<wchar_t>(towlower(character));
                    });
                if (!parsed.directEntries.emplace(normalized, std::wstring(output)).second) {
                    SecureClearString(&normalized);
                    return false;
                }
                ++entryCount;
                candidateUnits += output.size();
                for (size_t length = 1; length <= normalized.size(); ++length) {
                    parsed.prefixes.insert(normalized.substr(0, length));
                    if (parsed.prefixes.size() > CinValidationDetail::kMaxPrefixes) {
                        SecureClearString(&normalized);
                        return false;
                    }
                }
                for (wchar_t character : normalized)
                    parsed.inputCharacters.insert(character);
                SecureClearString(&normalized);
                continue;
            }
            if (CinValidationDetail::Directive(line, L"%keyname", &argument)) {
                if (argument == L"begin") {
                    inKeyNames = true;
                    continue;
                }
                if (argument == L"end") {
                    inKeyNames = false;
                    continue;
                }
            }
            if (inKeyNames) {
                std::wstring_view key;
                std::wstring_view name;
                if (!CinValidationDetail::SplitEntry(line, &key, &name) ||
                    key.size() != 1) {
                    continue;
                }
                if (name.size() > 128 || CinValidationDetail::UnsafeText(name))
                    return false;
                std::wstring& stored = parsed.keyNames[
                    static_cast<wchar_t>(towlower(key[0]))];
                SecureClearString(&stored);
                stored.assign(name.data(), name.size());
                continue;
            }
            if (CinValidationDetail::Directive(line, L"%selkey", &argument)) {
                if (!CinValidationDetail::ValidSelectionKeys(argument))
                    return false;
                SecureClearString(&parsed.selectionKeys);
                parsed.selectionKeys.assign(argument.data(), argument.size());
                continue;
            }
            if (CinValidationDetail::Directive(line, L"%chardef", &argument)) {
                if (argument == L"begin") {
                    if (sawCharacterBegin)
                        return false;
                    sawCharacterBegin = true;
                    inCharacters = true;
                    continue;
                }
                if (argument == L"end") {
                    if (!inCharacters)
                        return false;
                    break;
                }
            }
            if (!inCharacters)
                continue;

            std::wstring_view code;
            std::wstring_view candidate;
            if (!CinValidationDetail::SplitEntry(line, &code, &candidate))
                return false;
            if (code.size() > 6 || candidate.size() > 1024 ||
                CinValidationDetail::UnsafeText(code) ||
                CinValidationDetail::UnsafeText(candidate)) {
                return false;
            }
            if (entryCount >= CinValidationDetail::kMaxEntries ||
                candidateUnits > CinValidationDetail::kMaxCandidateUnits - candidate.size())
                return false;
            std::wstring normalized(code);
            std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                [](wchar_t character) {
                    return static_cast<wchar_t>(towlower(character));
                });
            if (parsed.directEntries.find(normalized) != parsed.directEntries.end()) {
                SecureClearString(&normalized);
                return false;
            }
            if (parsed.entries.find(normalized) == parsed.entries.end() &&
                parsed.entries.size() + parsed.directEntries.size() >=
                    CinValidationDetail::kMaxUniqueCodes) {
                SecureClearString(&normalized);
                return false;
            }
            parsed.entries[normalized].emplace_back(candidate);
            ++entryCount;
            candidateUnits += candidate.size();
            for (size_t length = 1; length <= normalized.size(); ++length) {
                parsed.prefixes.insert(normalized.substr(0, length));
                if (parsed.prefixes.size() > CinValidationDetail::kMaxPrefixes) {
                    SecureClearString(&normalized);
                    return false;
                }
            }
            for (wchar_t character : normalized)
                parsed.inputCharacters.insert(character);
            SecureClearString(&normalized);
        }
        // Legacy tables may end the character section at EOF. All rows and
        // resource limits are still validated before the table is accepted.
        if (!sawCharacterBegin || inKeyNames || inDirect || parsed.entries.empty() ||
            parsed.selectionKeys.empty()) {
            return false;
        }
        result->Swap(parsed);
        return true;
    }

    inline bool ValidateCinTable(const std::wstring& text)
    {
        CinTableData parsed;
        return ParseCinTable(text, &parsed);
    }
}
