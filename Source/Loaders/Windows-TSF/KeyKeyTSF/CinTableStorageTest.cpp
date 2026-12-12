#include "CinTableStorage.h"

#ifndef KEYKEY_TSF_STORAGE_TEST
#error CinTableStorageTest must use an isolated managed directory.
#endif

#include <windows.h>
#include <winioctl.h>
#include <cstddef>
#include <cstring>
#include <cstdio>
#include <initializer_list>
#include <string>

HINSTANCE g_moduleInstance = nullptr;

namespace
{
    bool CreateJunction(const std::wstring& path, const std::wstring& target)
    {
        if (!CreateDirectoryW(path.c_str(), nullptr)) return false;
        HANDLE directory = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (directory == INVALID_HANDLE_VALUE) return false;
        struct JunctionData
        {
            DWORD tag;
            WORD length, reserved;
            WORD substituteOffset, substituteLength, printOffset, printLength;
            wchar_t names[2 * MAX_PATH + 8];
        } data = {};
        const std::wstring substitute = L"\\??\\" + target;
        const size_t nameCount = substitute.size() + 1 + target.size() + 1;
        if (nameCount > ARRAYSIZE(data.names)) { CloseHandle(directory); return false; }
        data.tag = IO_REPARSE_TAG_MOUNT_POINT;
        data.substituteLength = static_cast<WORD>(substitute.size() * sizeof(wchar_t));
        data.printOffset = static_cast<WORD>((substitute.size() + 1) * sizeof(wchar_t));
        data.printLength = static_cast<WORD>(target.size() * sizeof(wchar_t));
        memcpy(data.names, substitute.c_str(), (substitute.size() + 1) * sizeof(wchar_t));
        memcpy(reinterpret_cast<BYTE*>(data.names) + data.printOffset,
            target.c_str(), (target.size() + 1) * sizeof(wchar_t));
        data.length = static_cast<WORD>(4 * sizeof(WORD) + nameCount * sizeof(wchar_t));
        DWORD returned = 0;
        const bool result = DeviceIoControl(directory, FSCTL_SET_REPARSE_POINT, &data,
            static_cast<DWORD>(offsetof(JunctionData, names) + nameCount * sizeof(wchar_t)),
            nullptr, 0, &returned, nullptr) != FALSE;
        CloseHandle(directory);
        return result;
    }

    bool WriteFixture(const std::wstring& path, const std::string& bytes)
    {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
            CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;
        DWORD written = 0;
        const bool result = WriteFile(file, bytes.data(),
            static_cast<DWORD>(bytes.size()), &written, nullptr) != FALSE &&
            written == bytes.size();
        CloseHandle(file);
        return result;
    }

    void RemoveFixture(const std::wstring& directory)
    {
        RemoveDirectoryW((directory + L"\\linked").c_str());
        const std::wstring tables = directory + L"\\Tables";
        for (const wchar_t* name : {
                L"active.key.dpapi", L"active.cin.enc",
                L"active.key.dpapi.bak", L"active.cin.enc.bak",
                L"active.key.dpapi.tmp", L"active.cin.enc.tmp",
                L"active.cin", L"active.cin.tmp", L"active.lock" }) {
            DeleteFileW((tables + L"\\" + name).c_str());
        }
        RemoveDirectoryW(tables.c_str());
        DeleteFileW((directory + L"\\first.cin").c_str());
        DeleteFileW((directory + L"\\second.cin").c_str());
        DeleteFileW((directory + L"\\invalid.cin").c_str());
        DeleteFileW((directory + L"\\bad-utf8.cin").c_str());
        RemoveDirectoryW(directory.c_str());
    }
}

int wmain()
{
    wchar_t temporaryRoot[MAX_PATH] = {};
    wchar_t uniqueFile[MAX_PATH] = {};
    if (!GetTempPathW(MAX_PATH, temporaryRoot) ||
        !GetTempFileNameW(temporaryRoot, L"KKT", 0, uniqueFile) ||
        !DeleteFileW(uniqueFile) || !CreateDirectoryW(uniqueFile, nullptr)) {
        std::fwprintf(stderr, L"Cannot create isolated test directory.\n");
        return 1;
    }

    const std::wstring directory(uniqueFile);
    const std::wstring tables = directory + L"\\Tables";
    const std::wstring first = directory + L"\\first.cin";
    const std::wstring second = directory + L"\\second.cin";
    const std::wstring invalid = directory + L"\\invalid.cin";
    const std::wstring badUtf8 = directory + L"\\bad-utf8.cin";
    const std::string firstBytes =
        "%selkey asdfghjkl;\n%chardef begin\na First\n";
    const std::string secondBytes =
        "%selkey 1234567890\n%chardef begin\na Second\n%chardef end\n";
    int failures = 0;
    const auto check = [&failures](bool condition, const wchar_t* description) {
        if (!condition) {
            std::fwprintf(stderr, L"FAIL: %ls\n", description);
            ++failures;
        }
    };

    KeyKeyTSF::CinTableStorage::SetTestManagedDirectory(tables);
    check(WriteFixture(first, firstBytes) && WriteFixture(second, secondBytes) &&
        WriteFixture(invalid, "%selkey asdfghjkl;\n") &&
        WriteFixture(badUtf8, std::string("\xff", 1)), L"create synthetic CIN files");

    KeyKeyTSF::CinTableRevision empty;
    check(KeyKeyTSF::CinTableStorage::GetManagedTableRevision(&empty) &&
        !empty.present, L"empty managed table has a valid absent revision");
    std::wstring text;
    check(!KeyKeyTSF::CinTableStorage::ReadManagedTable(&text) && text.empty(),
        L"empty managed table cannot be read");

    KeyKeyTSF::CinTableImportError error = KeyKeyTSF::CinTableImportError::None;
    check(KeyKeyTSF::CinTableStorage::ImportTable(first.c_str(), &error) &&
        error == KeyKeyTSF::CinTableImportError::None, L"import first table");
    KeyKeyTSF::CinTableRevision firstRevision;
    check(KeyKeyTSF::CinTableStorage::ReadManagedTable(&text, &firstRevision) &&
        firstRevision.present && text.find(L"First") != std::wstring::npos,
        L"read first table and its revision");
    KeyKeyTSF::CinTableRevision observed;
    check(KeyKeyTSF::CinTableStorage::GetManagedTableRevision(&observed) &&
        observed == firstRevision, L"revision getter matches the read snapshot");

    const std::wstring linked = directory + L"\\linked";
    const bool junction = CreateJunction(linked, directory);
    check(junction, L"create isolated directory junction");
    if (junction) {
        const std::wstring throughJunction = linked + L"\\first.cin";
        const DWORD attributes = GetFileAttributesW(throughJunction.c_str());
        check(attributes != INVALID_FILE_ATTRIBUTES &&
            !(attributes & FILE_ATTRIBUTE_REPARSE_POINT), L"junction source has a regular file leaf");
        check(!KeyKeyTSF::CinTableStorage::ReadStrictUtf8File(throughJunction.c_str(), &text),
            L"strict CIN reader rejects a reparse-point parent");
        check(!KeyKeyTSF::CinTableStorage::ImportTable(throughJunction.c_str(), &error) &&
            error == KeyKeyTSF::CinTableImportError::InvalidSource,
            L"import rejects a regular CIN through a directory junction");
        check(KeyKeyTSF::CinTableStorage::GetManagedTableRevision(&observed) &&
            observed == firstRevision, L"rejected junction import preserves the active pair");
        check(RemoveDirectoryW(linked.c_str()) != FALSE, L"remove only the isolated junction");
    }

    check(!KeyKeyTSF::CinTableStorage::ImportTable(invalid.c_str(), &error) &&
        error == KeyKeyTSF::CinTableImportError::InvalidSource,
        L"reject structurally invalid CIN before publication");
    check(!KeyKeyTSF::CinTableStorage::ImportTable(badUtf8.c_str(), &error) &&
        error == KeyKeyTSF::CinTableImportError::InvalidSource,
        L"reject non-UTF-8 CIN before publication");
    check(KeyKeyTSF::CinTableStorage::GetManagedTableRevision(&observed) &&
        observed == firstRevision, L"rejected imports keep the active pair");

    const std::wstring lockPath = tables + L"\\active.lock";
    HANDLE lockFile = CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    OVERLAPPED overlap = {};
    const bool heldLock = lockFile != INVALID_HANDLE_VALUE &&
        LockFileEx(lockFile, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
            0, 1, 0, &overlap) != FALSE;
    check(heldLock, L"hold writer lock");
    if (heldLock) {
        check(!KeyKeyTSF::CinTableStorage::GetManagedTableRevision(&observed),
            L"TSF revision query returns immediately while writer holds lock");
        text = L"stale";
        check(!KeyKeyTSF::CinTableStorage::ReadManagedTable(&text) && text.empty(),
            L"busy read does not expose stale text");
        UnlockFileEx(lockFile, 0, 1, 0, &overlap);
    }
    if (lockFile != INVALID_HANDLE_VALUE)
        CloseHandle(lockFile);

    check(DeleteFileW(lockPath.c_str()) != FALSE,
        L"simulate a legacy installation without a lock file");
    check(KeyKeyTSF::CinTableStorage::ReadManagedTable(&text, &observed) &&
        observed == firstRevision && text.find(L"First") != std::wstring::npos,
        L"stable legacy pair remains readable without a lock file");

    check(KeyKeyTSF::CinTableStorage::ImportTable(second.c_str(), &error),
        L"replace first table with second");
    KeyKeyTSF::CinTableRevision secondRevision;
    check(KeyKeyTSF::CinTableStorage::ReadManagedTable(&text, &secondRevision) &&
        secondRevision.present && secondRevision != firstRevision &&
        text.find(L"Second") != std::wstring::npos,
        L"replacement yields new table and revision");

    const std::wstring keyPath = tables + L"\\active.key.dpapi";
    check(MoveFileExW(keyPath.c_str(), (keyPath + L".bak").c_str(),
        MOVEFILE_WRITE_THROUGH) != FALSE,
        L"simulate interruption between pair moves");
    check(!KeyKeyTSF::CinTableStorage::GetManagedTableRevision(&observed),
        L"partial active pair has no publishable revision");
    check(KeyKeyTSF::CinTableStorage::RemoveManagedTable(),
        L"exclusive remove recovers interrupted pair and removes it");
    check(KeyKeyTSF::CinTableStorage::GetManagedTableRevision(&observed) &&
        !observed.present, L"removed table has an absent revision");
    check(GetFileAttributesW(lockPath.c_str()) != INVALID_FILE_ATTRIBUTES,
        L"persistent lock survives table removal");
    check(GetFileAttributesW(first.c_str()) != INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesW(second.c_str()) != INVALID_FILE_ATTRIBUTES,
        L"removing managed data preserves the external CIN sources");

    KeyKeyTSF::CinTableStorage::SetTestManagedDirectory(L"");
    RemoveFixture(directory);
    if (!failures)
        std::wprintf(L"CinTableStorage isolated tests passed.\n");
    return failures ? 1 : 0;
}
