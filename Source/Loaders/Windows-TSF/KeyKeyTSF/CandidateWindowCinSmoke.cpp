// Isolated CandidateWindow test that reads a caller-supplied UTF-8 .cin file.
// It does not copy the table, launch the legacy engine, or open user data.
#include <windows.h>

#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "CandidateWindow.h"
#include "TsfEngineState.h"

HINSTANCE g_moduleInstance = nullptr;

namespace
{
    std::wstring Trim(const std::wstring& value)
    {
        const size_t first = value.find_first_not_of(L" \t\r\n");
        if (first == std::wstring::npos)
            return L"";
        const size_t last = value.find_last_not_of(L" \t\r\n");
        return value.substr(first, last - first + 1);
    }

    bool ReadUtf8File(const wchar_t* path, std::wstring* text)
    {
        if (!path || !text)
            return false;

        std::ifstream input(path, std::ios::binary);
        if (!input)
            return false;
        const std::string bytes((std::istreambuf_iterator<char>(input)),
            std::istreambuf_iterator<char>());
        size_t offset = 0;
        if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xef &&
            static_cast<unsigned char>(bytes[1]) == 0xbb &&
            static_cast<unsigned char>(bytes[2]) == 0xbf)
            offset = 3;

        const int length = static_cast<int>(bytes.size() - offset);
        const int required = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
            bytes.data() + offset, length, nullptr, 0);
        if (!required)
            return false;
        text->resize(required);
        return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data() + offset,
            length, text->data(), required) == required;
    }

    bool SplitEntry(const std::wstring& line, std::wstring* code, std::wstring* candidate)
    {
        const size_t split = line.find_first_of(L" \t");
        if (split == std::wstring::npos)
            return false;
        *code = Trim(line.substr(0, split));
        *candidate = Trim(line.substr(split + 1));
        return !code->empty() && !candidate->empty();
    }

    bool ParseCandidateGroup(const std::wstring& text, std::wstring* selectionKeys,
        std::wstring* selectedCode, std::vector<std::wstring>* candidates)
    {
        if (!selectionKeys || !selectedCode || !candidates)
            return false;

        std::map<std::wstring, size_t> counts;
        std::wistringstream lines(text);
        std::wstring line;
        bool inCharDef = false;
        while (std::getline(lines, line)) {
            line = Trim(line);
            if (line.rfind(L"%selkey", 0) == 0) {
                *selectionKeys = Trim(line.substr(7));
                continue;
            }
            if (line == L"%chardef begin") {
                inCharDef = true;
                continue;
            }
            if (line == L"%chardef end")
                break;
            if (!inCharDef || line.empty())
                continue;

            std::wstring code;
            std::wstring candidate;
            if (SplitEntry(line, &code, &candidate))
                ++counts[code];
        }

        size_t highestCount = 0;
        for (const auto& pair : counts) {
            if (pair.second > highestCount) {
                *selectedCode = pair.first;
                highestCount = pair.second;
            }
        }
        if (selectionKeys->empty() || selectedCode->empty() || highestCount < 10)
            return false;

        lines.clear();
        lines.str(text);
        inCharDef = false;
        while (std::getline(lines, line) && candidates->size() < 10) {
            line = Trim(line);
            if (line == L"%chardef begin") {
                inCharDef = true;
                continue;
            }
            if (line == L"%chardef end")
                break;
            if (!inCharDef || line.empty())
                continue;

            std::wstring code;
            std::wstring candidate;
            if (SplitEntry(line, &code, &candidate) && code == *selectedCode)
                candidates->push_back(candidate);
        }
        return candidates->size() == 10 && selectionKeys->size() >= candidates->size();
    }
}

int wmain(int argumentCount, wchar_t* arguments[])
{
    if (argumentCount != 2) {
        std::cerr << "usage: CandidateWindowCinSmoke <utf8-cin-path>\n";
        return 64;
    }

    std::wstring source;
    std::wstring selectionKeys;
    std::wstring selectedCode;
    std::vector<std::wstring> candidates;
    if (!ReadUtf8File(arguments[1], &source) ||
        !ParseCandidateGroup(source, &selectionKeys, &selectedCode, &candidates)) {
        std::cerr << "cin_parse_failed\n";
        return 2;
    }

    KeyKeyTSF::EngineState state;
    state.candidateVisible = true;
    state.candidateKeys = selectionKeys.substr(0, candidates.size());
    state.highlightedCandidate = 2;
    for (size_t index = 0; index < candidates.size(); ++index) {
        if (index)
            state.candidatePage.push_back(0xffff);
        state.candidatePage += candidates[index];
    }

    g_moduleInstance = GetModuleHandleW(nullptr);
    KeyKeyTSF::CandidateWindow window;
    const RECT anchor = { 32, 32, 48, 52 };
    window.Update(state, anchor);

    unsigned int keyCode = 0;
    const bool keyMappingPassed = window.CandidateKeyCodeAt(0, &keyCode) &&
        keyCode == static_cast<unsigned int>(selectionKeys[0]);
    window.Hide();
    SecureZeroMemory(source.data(), source.size() * sizeof(wchar_t));

    if (!keyMappingPassed) {
        std::cerr << "candidate_key_mapping_failed\n";
        return 3;
    }
    std::cout << "cin_candidate_window_smoke_passed; rendered_candidates=10\n";
    return 0;
}
