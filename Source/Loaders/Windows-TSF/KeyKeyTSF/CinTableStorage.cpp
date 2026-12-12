#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "CinTableStorage.h"
#include "CinTableCrypto.h"
#include "CinTableValidation.h"
#include "SecureString.h"
#if defined(OPENTPM_STANDARD_INSTALL)
#include "OpenTPMInstallLayout.h"
#endif

#include <algorithm>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>
#include <windows.h>
#include <sddl.h>

extern HINSTANCE g_moduleInstance;

namespace
{
    const size_t kMaximumCinBytes = 16 * 1024 * 1024;
    const size_t kMaximumCinLineBytes = 64 * 1024;
    const size_t kMaximumProtectedKeyBytes = 64 * 1024;
    const size_t kMaximumContainerBytes = kMaximumCinBytes + 4096;
    const DWORD kWriterLockTimeoutMs = 5000;
    const DWORD kWriterLockRetryMs = 10;
    const wchar_t kRegisteredTsfModuleKey[] =
        L"SOFTWARE\\Classes\\CLSID\\{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}\\InprocServer32";
#if defined(KEYKEY_TSF_STORAGE_TEST)
    std::wstring g_testManagedDirectory;
#endif

    bool IsMissingFileError(DWORD error)
    {
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    }

    bool IsSafeDirectoryChain(const std::filesystem::path& directory,
        bool allowMissingLeaf)
    {
        if (directory.empty() || !directory.is_absolute())
            return false;
        std::filesystem::path current = directory;
        bool first = true;
        while (!current.empty()) {
            const DWORD attributes = GetFileAttributesW(current.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) {
                if (!first || !allowMissingLeaf || !IsMissingFileError(GetLastError()))
                    return false;
            }
            else if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
                (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
                return false;
            }
            const std::filesystem::path parent = current.parent_path();
            if (parent == current)
                break;
            current = parent;
            first = false;
        }
        return true;
    }

    bool IsSafeRegularFile(const wchar_t* path, std::filesystem::path* filePath)
    {
        if (!path || !filePath)
            return false;

        std::error_code error;
        const std::filesystem::path candidate = std::filesystem::absolute(path, error);
        if (error || !IsSafeDirectoryChain(candidate.parent_path(), false))
            return false;

        const DWORD attributes = GetFileAttributesW(candidate.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
            return false;

        const std::filesystem::file_status status =
            std::filesystem::symlink_status(candidate, error);
        if (error || status.type() != std::filesystem::file_type::regular)
            return false;

        *filePath = candidate;
        return true;
    }

    bool ReadSafeBytes(const wchar_t* path, size_t maximumBytes,
        std::vector<unsigned char>* bytes)
    {
        if (!path || !bytes)
            return false;
        KeyKeyTSF::CinTableCrypto::SecureClear(bytes);

        std::filesystem::path filePath;
        if (!IsSafeRegularFile(path, &filePath))
            return false;

        HANDLE file = CreateFileW(filePath.c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT |
            FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;

        BY_HANDLE_FILE_INFORMATION information = {};
        LARGE_INTEGER size = {};
        const bool safeHandle = GetFileInformationByHandle(file, &information) != FALSE &&
            IsSafeDirectoryChain(filePath.parent_path(), false) &&
            (information.dwFileAttributes &
                (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0 &&
            GetFileSizeEx(file, &size) != FALSE && size.QuadPart > 0 &&
            static_cast<unsigned long long>(size.QuadPart) <= maximumBytes;
        if (!safeHandle || static_cast<unsigned long long>(size.QuadPart) >
            static_cast<unsigned long long>(std::numeric_limits<size_t>::max())) {
            CloseHandle(file);
            return false;
        }

        try { bytes->assign(static_cast<size_t>(size.QuadPart), 0); }
        catch (...) { CloseHandle(file); throw; }
        size_t offset = 0;
        while (offset < bytes->size()) {
            const DWORD requested = static_cast<DWORD>(std::min<size_t>(
                bytes->size() - offset, std::numeric_limits<DWORD>::max()));
            DWORD read = 0;
            if (!ReadFile(file, bytes->data() + offset, requested, &read, nullptr) || !read) {
                CloseHandle(file);
                KeyKeyTSF::CinTableCrypto::SecureClear(bytes);
                return false;
            }
            offset += read;
        }
        CloseHandle(file);
        return true;
    }

    bool ReadPlaintextBytes(const wchar_t* path, std::string* bytes)
    {
        if (!bytes)
            return false;
        std::vector<unsigned char> input;
        if (!ReadSafeBytes(path, kMaximumCinBytes, &input))
            return false;
        try { bytes->assign(reinterpret_cast<const char*>(input.data()), input.size()); }
        catch (...) { KeyKeyTSF::CinTableCrypto::SecureClear(&input); throw; }
        KeyKeyTSF::CinTableCrypto::SecureClear(&input);
        return true;
    }

    bool DecodeStrictUtf8(const std::string& bytes, std::wstring* text)
    {
        if (!text || bytes.empty() || bytes.size() > kMaximumCinBytes)
            return false;

        size_t lineStart = 0;
        for (size_t index = 0; index < bytes.size(); ++index) {
            if (bytes[index] != '\n')
                continue;
            if (index - lineStart > kMaximumCinLineBytes)
                return false;
            lineStart = index + 1;
        }
        if (bytes.size() - lineStart > kMaximumCinLineBytes)
            return false;

        size_t offset = 0;
        if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xef &&
            static_cast<unsigned char>(bytes[1]) == 0xbb &&
            static_cast<unsigned char>(bytes[2]) == 0xbf) {
            offset = 3;
        }

        const int length = static_cast<int>(bytes.size() - offset);
        const int required = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
            bytes.data() + offset, length, nullptr, 0);
        if (!required)
            return false;
        text->resize(required);
        return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data() + offset,
            length, text->data(), required) == required;
    }

    bool WriteSafeBytes(const wchar_t* path, const std::vector<unsigned char>& bytes)
    {
        if (!path || bytes.empty())
            return false;
        HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH |
                FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;

        size_t offset = 0;
        bool writtenAll = true;
        while (offset < bytes.size()) {
            const DWORD requested = static_cast<DWORD>(std::min<size_t>(
                bytes.size() - offset, std::numeric_limits<DWORD>::max()));
            DWORD written = 0;
            if (!WriteFile(file, bytes.data() + offset, requested, &written, nullptr) ||
                !written) {
                writtenAll = false;
                break;
            }
            offset += written;
        }
        if (writtenAll)
            writtenAll = FlushFileBuffers(file) != FALSE;
        CloseHandle(file);
        return writtenAll && offset == bytes.size();
    }

    void ClearBytes(std::string* value)
    {
        if (!value)
            return;
        if (!value->empty())
            SecureZeroMemory(value->data(), value->size());
        value->clear();
    }

    bool GetTokenUserSid(HANDLE token, std::vector<unsigned char>* buffer,
        PSID* sid)
    {
        if (!token || !buffer || !sid)
            return false;
        DWORD required = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &required);
        if (required < sizeof(TOKEN_USER) || required > 4096)
            return false;
        buffer->assign(required, 0);
        if (!GetTokenInformation(token, TokenUser, buffer->data(), required,
            &required)) {
            return false;
        }
        *sid = reinterpret_cast<TOKEN_USER*>(buffer->data())->User.Sid;
        return IsValidSid(*sid) != FALSE;
    }

    bool IsCurrentInteractiveUser()
    {
#if defined(KEYKEY_TSF_STORAGE_TEST)
        if (!g_testManagedDirectory.empty())
            return true;
#endif
        const HWND shell = GetShellWindow();
        DWORD shellProcessId = 0;
        if (!shell || !GetWindowThreadProcessId(shell, &shellProcessId) ||
            !shellProcessId) {
            return false;
        }
        DWORD currentSession = 0;
        DWORD shellSession = 0;
        if (!ProcessIdToSessionId(GetCurrentProcessId(), &currentSession) ||
            !ProcessIdToSessionId(shellProcessId, &shellSession) ||
            currentSession != shellSession) {
            return false;
        }
        HANDLE shellProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,
            FALSE, shellProcessId);
        HANDLE currentToken = nullptr;
        HANDLE shellToken = nullptr;
        const bool opened = shellProcess &&
            OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &currentToken) &&
            OpenProcessToken(shellProcess, TOKEN_QUERY, &shellToken);
        std::vector<unsigned char> currentUser;
        std::vector<unsigned char> shellUser;
        PSID currentSid = nullptr;
        PSID shellSid = nullptr;
        const bool matches = opened &&
            GetTokenUserSid(currentToken, &currentUser, &currentSid) &&
            GetTokenUserSid(shellToken, &shellUser, &shellSid) &&
            EqualSid(currentSid, shellSid) != FALSE;
        if (shellToken)
            CloseHandle(shellToken);
        if (currentToken)
            CloseHandle(currentToken);
        if (shellProcess)
            CloseHandle(shellProcess);
        return matches;
    }

    bool IsEqualPathComponent(const std::filesystem::path& component,
        const wchar_t* expected)
    {
        const std::wstring value = component.wstring();
        return CompareStringOrdinal(value.c_str(), -1, expected, -1, TRUE) == CSTR_EQUAL;
    }

    bool GetInstallRootFromTsfModulePath(const std::filesystem::path& modulePath,
        std::filesystem::path* installRoot)
    {
        if (!installRoot ||
            !IsEqualPathComponent(modulePath.filename(), L"KeyKeyTSF.dll"))
            return false;

        const std::filesystem::path architectureDirectory = modulePath.parent_path();
        if (!IsEqualPathComponent(architectureDirectory.filename(), L"x86") &&
            !IsEqualPathComponent(architectureDirectory.filename(), L"x64")) {
            return false;
        }

        const std::filesystem::path root = architectureDirectory.parent_path();
        if (root.empty())
            return false;
        *installRoot = root;
        return true;
    }

    bool GetRegisteredTsfModulePath(std::filesystem::path* modulePath)
    {
        if (!modulePath)
            return false;

        wchar_t path[32768] = {};
        DWORD pathBytes = sizeof(path);
        const LSTATUS result = RegGetValueW(HKEY_LOCAL_MACHINE,
            kRegisteredTsfModuleKey, nullptr, RRF_RT_REG_SZ, nullptr, path,
            &pathBytes);
        if (result != ERROR_SUCCESS || !path[0])
            return false;
        *modulePath = path;
        return true;
    }

    bool GetInstalledTableDirectory(std::wstring* directory)
    {
        if (!directory)
            return false;

        wchar_t modulePath[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameW(g_moduleInstance, modulePath,
            ARRAYSIZE(modulePath));
        if (!length || length >= ARRAYSIZE(modulePath))
            return false;

        std::filesystem::path installRoot;
        std::filesystem::path registeredModule;
        if (GetRegisteredTsfModulePath(&registeredModule) &&
            GetInstallRootFromTsfModulePath(registeredModule, &installRoot)) {
            // The management tool may be copied elsewhere; its own directory
            // must never determine where the active table is written.
        }
        else if (IsEqualPathComponent(std::filesystem::path(modulePath).filename(),
            L"Cininput.exe") ||
            !GetInstallRootFromTsfModulePath(modulePath, &installRoot)) {
            return false;
        }

        const std::filesystem::path tables = installRoot / L"Tables";
        if (!IsSafeDirectoryChain(installRoot, false) ||
            !IsSafeDirectoryChain(tables, true)) {
            return false;
        }
        *directory = tables.wstring();
        return true;
    }

    bool GetManagedDirectory(std::wstring* directory)
    {
#if defined(KEYKEY_TSF_STORAGE_TEST)
        if (directory && !g_testManagedDirectory.empty()) {
            if (!IsSafeDirectoryChain(g_testManagedDirectory, true))
                return false;
            *directory = g_testManagedDirectory;
            return true;
        }
#endif
#if defined(OPENTPM_STANDARD_INSTALL)
        if (!directory) return false;
        const auto root = KeyKeyTSF::InstallLayout::PersonalRoot();
        if (root.empty()) return false;
        *directory = root.wstring();
        return true;
#else
        return directory && GetInstalledTableDirectory(directory);
#endif
    }

#if defined(OPENTPM_STANDARD_INSTALL)
    bool EnsureManagedDirectories()
    {
        std::wstring directory;
        if (!GetManagedDirectory(&directory)) return false;
        return KeyKeyTSF::InstallLayout::EnsurePersonalDirectories(directory);
    }
#endif

    HRESULT GetInputBindingPath(std::wstring* path)
    {
#if defined(KEYKEY_TSF_STORAGE_TEST)
        if (g_testManagedDirectory.empty()) return E_ACCESSDENIED;
#endif
        std::wstring directory;
        if (!GetManagedDirectory(&directory)) return E_ACCESSDENIED;
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            return HRESULT_FROM_WIN32(GetLastError());
        std::vector<unsigned char> user;
        PSID sid = nullptr;
        const bool read = GetTokenUserSid(token, &user, &sid);
        CloseHandle(token);
        if (!read) return HRESULT_FROM_WIN32(ERROR_INVALID_SID);
        wchar_t* text = nullptr;
        if (!ConvertSidToStringSidW(sid, &text))
            return HRESULT_FROM_WIN32(GetLastError());
#if defined(OPENTPM_STANDARD_INSTALL)
        *path = directory + L"\\user\\InputMethods-" + text + L".dat";
#else
        *path = directory + L"\\InputMethods-" + text + L".dat";
#endif
        LocalFree(text);
        return S_OK;
    }

    HRESULT ReadInputBinding(const std::wstring& path,
        KeyKeyTSF::InputMethodConfiguration* configuration)
    {
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const DWORD error = GetLastError();
            return IsMissingFileError(error) ? S_FALSE : HRESULT_FROM_WIN32(error);
        }
        std::vector<unsigned char> bytes;
        if (!ReadSafeBytes(path.c_str(), 256, &bytes) ||
            bytes.size() < sizeof(wchar_t) || bytes.size() % sizeof(wchar_t))
            return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
        std::wstring text(bytes.size() / sizeof(wchar_t), L'\0');
        memcpy(text.data(), bytes.data(), bytes.size());
        if (text.back() != L'\0') return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
        text.pop_back();
        if (text.find(L'\0') != std::wstring::npos ||
            !KeyKeyTSF::ParseInputConfiguration(text, configuration))
            return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
        return S_OK;
    }

    enum class FileRevisionResult { Missing, Present, Error };

    bool GetMethodDirectory(KeyKeyTSF::InputMethod method, const std::wstring& version,
        std::wstring* directory)
    {
        if (!directory || !KeyKeyTSF::ValidInputMethod(method) ||
            !KeyKeyTSF::ValidTableVersion(version) || !GetManagedDirectory(directory))
            return false;
#if defined(OPENTPM_STANDARD_INSTALL)
        *directory = (std::filesystem::path(*directory) /
            KeyKeyTSF::InstallLayout::MethodDirectory(method)).wstring();
        if (!version.empty()) *directory += L"\\" + version;
        return KeyKeyTSF::InstallLayout::SafeDirectory(*directory, true);
#else
        if (method == KeyKeyTSF::InputMethod::Easy && version.empty()) return true;
        if (!IsSafeDirectoryChain(*directory, false)) return false;
        const wchar_t* name = method == KeyKeyTSF::InputMethod::Easy ? L"EasyInput" :
            method == KeyKeyTSF::InputMethod::Cangjie ? L"CnsCangjie" : L"Generic";
        *directory += L"\\" + std::wstring(name) +
            (version.empty() ? L"" : L"-" + version);
        return IsSafeDirectoryChain(*directory, true);
#endif
    }

    FileRevisionResult GetFileRevision(const std::wstring& path,
        KeyKeyTSF::CinTableFileRevision* revision)
    {
        if (!revision)
            return FileRevisionResult::Error;
        *revision = {};
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES)
            return IsMissingFileError(GetLastError())
                ? FileRevisionResult::Missing : FileRevisionResult::Error;
        if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
            return FileRevisionResult::Error;

        HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return FileRevisionResult::Error;
        BY_HANDLE_FILE_INFORMATION information = {};
        const bool safe = GetFileInformationByHandle(file, &information) != FALSE &&
            (information.dwFileAttributes &
                (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0;
        CloseHandle(file);
        if (!safe)
            return FileRevisionResult::Error;
        revision->present = true;
        revision->volumeSerial = information.dwVolumeSerialNumber;
        revision->fileIndex =
            (static_cast<uint64_t>(information.nFileIndexHigh) << 32) |
            information.nFileIndexLow;
        revision->lastWriteTime =
            (static_cast<uint64_t>(information.ftLastWriteTime.dwHighDateTime) << 32) |
            information.ftLastWriteTime.dwLowDateTime;
        revision->size =
            (static_cast<uint64_t>(information.nFileSizeHigh) << 32) |
            information.nFileSizeLow;
        return revision->size ? FileRevisionResult::Present : FileRevisionResult::Error;
    }

    bool CaptureRevision(const std::wstring& keyPath,
        const std::wstring& containerPath, KeyKeyTSF::CinTableRevision* revision)
    {
        if (!revision)
            return false;
        KeyKeyTSF::CinTableRevision captured;
        const FileRevisionResult key = GetFileRevision(keyPath, &captured.key);
        const FileRevisionResult container =
            GetFileRevision(containerPath, &captured.container);
        if (key == FileRevisionResult::Error ||
            container == FileRevisionResult::Error ||
            (key == FileRevisionResult::Missing) !=
                (container == FileRevisionResult::Missing)) {
            return false;
        }
        captured.present = key == FileRevisionResult::Present;
        *revision = captured;
        return true;
    }

    bool LockFileExists(const std::wstring& path, bool* exists)
    {
        if (!exists)
            return false;
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            if (!IsMissingFileError(GetLastError()))
                return false;
            *exists = false;
            return true;
        }
        if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
            return false;
        *exists = true;
        return true;
    }

    enum class LockResult { Locked, Missing, Error };

    class ManagedTableLock final
    {
    public:
        ManagedTableLock() : m_file(INVALID_HANDLE_VALUE), m_locked(false), m_overlap{} {}
        ~ManagedTableLock()
        {
            if (m_locked)
                UnlockFileEx(m_file, 0, 1, 0, &m_overlap);
            if (m_file != INVALID_HANDLE_VALUE)
                CloseHandle(m_file);
        }

        ManagedTableLock(const ManagedTableLock&) = delete;
        ManagedTableLock& operator=(const ManagedTableLock&) = delete;

        LockResult Acquire(const std::wstring& path, bool exclusive)
        {
            m_file = CreateFileW(path.c_str(),
                exclusive ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                exclusive ? OPEN_ALWAYS : OPEN_EXISTING,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (m_file == INVALID_HANDLE_VALUE) {
                return !exclusive && IsMissingFileError(GetLastError())
                    ? LockResult::Missing : LockResult::Error;
            }
            BY_HANDLE_FILE_INFORMATION information = {};
            if (!GetFileInformationByHandle(m_file, &information) ||
                (information.dwFileAttributes &
                    (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
                return LockResult::Error;
            }

            const ULONGLONG start = GetTickCount64();
            const DWORD flags = LOCKFILE_FAIL_IMMEDIATELY |
                (exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0);
            do {
                if (LockFileEx(m_file, flags, 0, 1, 0, &m_overlap)) {
                    m_locked = true;
                    return LockResult::Locked;
                }
                if (GetLastError() != ERROR_LOCK_VIOLATION || !exclusive ||
                    GetTickCount64() - start >= kWriterLockTimeoutMs) {
                    return LockResult::Error;
                }
                Sleep(kWriterLockRetryMs);
            } while (true);
        }

    private:
        HANDLE m_file;
        bool m_locked;
        OVERLAPPED m_overlap;
    };

    bool DeleteRegularFileIfPresent(const std::wstring& path)
    {
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const DWORD error = GetLastError();
            return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        }
        if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
            return false;
        return DeleteFileW(path.c_str()) != FALSE;
    }

    bool MoveExistingToBackup(const std::wstring& path, const std::wstring& backup,
        bool* moved)
    {
        if (!moved)
            return false;
        *moved = false;
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const DWORD error = GetLastError();
            return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        }
        if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
            return false;
        if (!MoveFileExW(path.c_str(), backup.c_str(), MOVEFILE_WRITE_THROUGH))
            return false;
        *moved = true;
        return true;
    }

    bool ProbeRegularFile(const std::wstring& path, bool* exists)
    {
        if (!exists)
            return false;
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            if (!IsMissingFileError(GetLastError()))
                return false;
            *exists = false;
            return true;
        }
        if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
            return false;
        *exists = true;
        return true;
    }

    bool ReadVerifiedPair(const std::wstring& keyPath,
        const std::wstring& containerPath, std::wstring* text)
    {
        if (!text)
            return false;
        KeyKeyTSF::SecureClearString(text);
        std::vector<unsigned char> protectedKey;
        std::vector<unsigned char> container;
        std::string plaintext;
        bool valid = false;
        try {
            const bool read = ReadSafeBytes(keyPath.c_str(), kMaximumProtectedKeyBytes,
                    &protectedKey) &&
                ReadSafeBytes(containerPath.c_str(), kMaximumContainerBytes, &container);
            const bool decrypted = read &&
                KeyKeyTSF::CinTableCrypto::Decrypt(protectedKey, container, &plaintext);
            valid = decrypted && DecodeStrictUtf8(plaintext, text) &&
                KeyKeyTSF::ValidateCinTable(*text);
        }
        catch (...) {
            ClearBytes(&plaintext);
            KeyKeyTSF::SecureClearString(text);
            KeyKeyTSF::CinTableCrypto::SecureClear(&protectedKey);
            KeyKeyTSF::CinTableCrypto::SecureClear(&container);
            throw;
        }
        ClearBytes(&plaintext);
        KeyKeyTSF::CinTableCrypto::SecureClear(&protectedKey);
        KeyKeyTSF::CinTableCrypto::SecureClear(&container);
        if (!valid)
            KeyKeyTSF::SecureClearString(text);
        return valid;
    }

    bool VerifyPair(const std::wstring& keyPath,
        const std::wstring& containerPath)
    {
        std::wstring text;
        const bool valid = ReadVerifiedPair(keyPath, containerPath, &text);
        KeyKeyTSF::SecureClearString(&text);
        return valid;
    }

    bool DeleteTransactionFiles(const std::wstring& keyPath,
        const std::wstring& containerPath)
    {
        return DeleteRegularFileIfPresent(keyPath + L".tmp") &&
            DeleteRegularFileIfPresent(containerPath + L".tmp") &&
            DeleteRegularFileIfPresent(keyPath + L".bak") &&
            DeleteRegularFileIfPresent(containerPath + L".bak");
    }

    bool RestoreVerifiedPair(const std::wstring& keySource,
        const std::wstring& containerSource, const std::wstring& keyPath,
        const std::wstring& containerPath)
    {
        if (keySource != keyPath &&
            (!DeleteRegularFileIfPresent(keyPath) ||
                !CopyFileW(keySource.c_str(), keyPath.c_str(), TRUE))) {
            return false;
        }
        if (containerSource != containerPath &&
            (!DeleteRegularFileIfPresent(containerPath) ||
                !CopyFileW(containerSource.c_str(), containerPath.c_str(), TRUE))) {
            return false;
        }
        return VerifyPair(keyPath, containerPath) &&
            DeleteTransactionFiles(keyPath, containerPath);
    }

    bool RecoverInterruptedPublish(const std::wstring& keyPath,
        const std::wstring& containerPath)
    {
        const std::wstring backupKey = keyPath + L".bak";
        const std::wstring backupContainer = containerPath + L".bak";
        bool activeKey = false;
        bool activeContainer = false;
        bool oldKey = false;
        bool oldContainer = false;
        bool temporaryKey = false;
        bool temporaryContainer = false;
        if (!ProbeRegularFile(keyPath, &activeKey) ||
            !ProbeRegularFile(containerPath, &activeContainer) ||
            !ProbeRegularFile(backupKey, &oldKey) ||
            !ProbeRegularFile(backupContainer, &oldContainer) ||
            !ProbeRegularFile(keyPath + L".tmp", &temporaryKey) ||
            !ProbeRegularFile(containerPath + L".tmp", &temporaryContainer)) {
            return false;
        }

        if (activeKey && activeContainer && VerifyPair(keyPath, containerPath))
            return DeleteTransactionFiles(keyPath, containerPath);
        if (oldKey && oldContainer && VerifyPair(backupKey, backupContainer))
            return RestoreVerifiedPair(backupKey, backupContainer,
                keyPath, containerPath);
        if (oldKey && activeContainer && VerifyPair(backupKey, containerPath))
            return RestoreVerifiedPair(backupKey, containerPath,
                keyPath, containerPath);
        if (activeKey && oldContainer && VerifyPair(keyPath, backupContainer))
            return RestoreVerifiedPair(keyPath, backupContainer,
                keyPath, containerPath);

        // A removal interrupted after destroying the old key cannot restore
        // the table; finish removing its now-unreadable container.
        if (!activeKey && !activeContainer && !oldKey && oldContainer)
            return DeleteRegularFileIfPresent(backupContainer) &&
                DeleteTransactionFiles(keyPath, containerPath);

        // A first import interrupted before publication had no older table.
        if (!oldKey && !oldContainer &&
            (temporaryKey || temporaryContainer)) {
            return DeleteRegularFileIfPresent(keyPath) &&
                DeleteRegularFileIfPresent(containerPath) &&
                DeleteTransactionFiles(keyPath, containerPath);
        }
        return !activeKey && !activeContainer && !oldKey && !oldContainer;
    }

#if defined(OPENTPM_STANDARD_INSTALL)
    bool FactorySourceIfMissing(KeyKeyTSF::InputMethod method, const std::wstring& version,
        const std::wstring& key, const std::wstring& container, std::filesystem::path* source,
        KeyKeyTSF::CinTableRevision* revision)
    {
        if (!version.empty()) return false;
        bool keyExists = false, containerExists = false;
        if (!ProbeRegularFile(key, &keyExists) || !ProbeRegularFile(container, &containerExists) ||
            keyExists || containerExists) return false;
        *source = KeyKeyTSF::InstallLayout::FactoryTable(g_moduleInstance, method);
        if (source->empty()) return false;
        *revision = {};
        if (GetFileRevision(source->wstring(), &revision->container) != FileRevisionResult::Present)
            return false;
        revision->present = true;
        return true;
    }
#endif
}

namespace KeyKeyTSF
{
    HRESULT CinTableStorage::GetManagedInputConfigurationPath(std::wstring* path)
    {
        return path ? GetInputBindingPath(path) : E_INVALIDARG;
    }

    HRESULT CinTableStorage::ReadManagedInputConfiguration(
        InputMethodConfiguration* configuration)
    {
        if (!configuration) return E_INVALIDARG;
        *configuration = {};
        std::wstring path;
        const HRESULT result = GetInputBindingPath(&path);
        return FAILED(result) ? result : ReadInputBinding(path, configuration);
    }

    HRESULT CinTableStorage::WriteManagedInputConfiguration(
        const InputMethodConfiguration& configuration,
        const InputMethodConfiguration* expected)
    {
        std::wstring text;
        if (!FormatInputConfiguration(configuration, &text)) return E_INVALIDARG;
        if (!IsCurrentInteractiveUser()) return E_ACCESSDENIED;
#if defined(OPENTPM_STANDARD_INSTALL)
        if (!EnsureManagedDirectories()) return E_ACCESSDENIED;
#endif
        std::wstring path;
        HRESULT result = GetInputBindingPath(&path);
        if (FAILED(result)) return result;
        if (!IsSafeDirectoryChain(std::filesystem::path(path).parent_path(), false))
            return E_ACCESSDENIED;
        ManagedTableLock lock;
        if (lock.Acquire(path + L".lock", true) != LockResult::Locked)
            return HRESULT_FROM_WIN32(ERROR_BUSY);
        InputMethodConfiguration current;
        result = ReadInputBinding(path, &current);
        if (FAILED(result)) return result;
        if ((expected && (result != S_OK || current.selected != expected->selected ||
            current.versions[0] != expected->versions[0] ||
            current.versions[1] != expected->versions[1] ||
            current.versions[2] != expected->versions[2])) ||
            (!expected && result != S_FALSE))
            return HRESULT_FROM_WIN32(ERROR_RETRY);
        const std::wstring temporary = path + L".tmp";
        if (!DeleteRegularFileIfPresent(temporary)) return E_ACCESSDENIED;
        const auto first = reinterpret_cast<const unsigned char*>(text.c_str());
        const std::vector<unsigned char> bytes(first,
            first + (text.size() + 1) * sizeof(wchar_t));
        if (!WriteSafeBytes(temporary.c_str(), bytes)) {
            const DWORD error = GetLastError();
            DeleteRegularFileIfPresent(temporary);
            return HRESULT_FROM_WIN32(error ? error : ERROR_WRITE_FAULT);
        }
        if (!MoveFileExW(temporary.c_str(), path.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            const DWORD error = GetLastError();
            DeleteRegularFileIfPresent(temporary);
            return HRESULT_FROM_WIN32(error);
        }
        return S_OK;
    }

    bool CinTableStorage::ReadStrictUtf8File(const wchar_t* path, std::wstring* text)
    {
        if (!path || !text)
            return false;

        std::string bytes;
        if (!ReadPlaintextBytes(path, &bytes))
            return false;
        const bool decoded = DecodeStrictUtf8(bytes, text);
        ClearBytes(&bytes);
        return decoded;
    }

    bool CinTableStorage::GetManagedTablePath(std::wstring* tablePath)
    {
        return GetManagedTablePath(InputMethod::Easy, L"", tablePath);
    }

    bool CinTableStorage::GetManagedTablePath(InputMethod method,
        const std::wstring& version, std::wstring* tablePath)
    {
        if (!tablePath)
            return false;
        std::wstring directory;
        if (!GetMethodDirectory(method, version, &directory))
            return false;
        *tablePath = directory + L"\\active.cin.enc";
        return true;
    }

    bool CinTableStorage::GetManagedKeyPath(std::wstring* keyPath)
    {
        return GetManagedKeyPath(InputMethod::Easy, L"", keyPath);
    }

    bool CinTableStorage::GetManagedKeyPath(InputMethod method,
        const std::wstring& version, std::wstring* keyPath)
    {
        if (!keyPath)
            return false;
        std::wstring directory;
        if (!GetMethodDirectory(method, version, &directory))
            return false;
        *keyPath = directory + L"\\active.key.dpapi";
        return true;
    }

    bool CinTableStorage::GetManagedTableRevision(CinTableRevision* revision)
    {
        return GetManagedTableRevision(InputMethod::Easy, L"", revision);
    }

    bool CinTableStorage::GetManagedTableRevision(InputMethod method,
        const std::wstring& version, CinTableRevision* revision)
    {
        if (!revision)
            return false;
        *revision = {};
        std::wstring containerPath;
        std::wstring keyPath;
        if (!GetManagedTablePath(method, version, &containerPath) ||
            !GetManagedKeyPath(method, version, &keyPath))
            return false;
#if defined(OPENTPM_STANDARD_INSTALL)
        std::filesystem::path factory;
        if (FactorySourceIfMissing(method, version, keyPath, containerPath, &factory, revision))
            return true;
#endif

        const std::wstring lockPath =
            (std::filesystem::path(containerPath).parent_path() / L"active.lock").wstring();
        ManagedTableLock lock;
        const LockResult locked = lock.Acquire(lockPath, false);
        if (locked == LockResult::Error)
            return false;
        CinTableRevision before;
        if (!CaptureRevision(keyPath, containerPath, &before))
            return false;
        if (locked == LockResult::Missing) {
            CinTableRevision after;
            bool lockAppeared = false;
            if (!CaptureRevision(keyPath, containerPath, &after) ||
                before != after || !LockFileExists(lockPath, &lockAppeared) ||
                lockAppeared) {
                return false;
            }
        }
        *revision = before;
        return true;
    }

    bool CinTableStorage::ReadManagedTable(std::wstring* text,
        CinTableRevision* revision)
    {
        return ReadManagedTable(InputMethod::Easy, L"", text, revision);
    }

    bool CinTableStorage::ReadManagedTable(InputMethod method, const std::wstring& version,
        std::wstring* text, CinTableRevision* revision)
    {
        if (!text)
            return false;
        SecureClearString(text);
        if (revision)
            *revision = {};
        std::wstring containerPath;
        std::wstring keyPath;
        if (!GetManagedTablePath(method, version, &containerPath) ||
            !GetManagedKeyPath(method, version, &keyPath))
            return false;
#if defined(OPENTPM_STANDARD_INSTALL)
        std::filesystem::path factory;
        CinTableRevision factoryRevision;
        if (FactorySourceIfMissing(method, version, keyPath, containerPath, &factory, &factoryRevision)) {
            CinTableFileRevision after;
            if (!ReadStrictUtf8File(factory.c_str(), text) || !ValidateCinTable(*text) ||
                GetFileRevision(factory.wstring(), &after) != FileRevisionResult::Present ||
                !(after == factoryRevision.container)) {
                SecureClearString(text);
                return false;
            }
            if (revision) *revision = factoryRevision;
            return true;
        }
#endif

        const std::wstring lockPath =
            (std::filesystem::path(containerPath).parent_path() / L"active.lock").wstring();
        ManagedTableLock lock;
        const LockResult locked = lock.Acquire(lockPath, false);
        if (locked == LockResult::Error)
            return false;
        CinTableRevision before;
        CinTableRevision after;
        const bool read = CaptureRevision(keyPath, containerPath, &before) &&
            before.present && ReadVerifiedPair(keyPath, containerPath, text) &&
            CaptureRevision(keyPath, containerPath, &after) && before == after;
        bool lockAppeared = false;
        const bool stable = locked != LockResult::Missing ||
            (LockFileExists(lockPath, &lockAppeared) && !lockAppeared);
        if (!read || !stable) {
            SecureClearString(text);
            return false;
        }
        if (revision)
            *revision = after;
        return true;
    }

    bool CinTableStorage::ImportTable(const wchar_t* sourcePath)
    {
        return ImportTable(sourcePath, nullptr);
    }

    bool CinTableStorage::ImportTable(const wchar_t* sourcePath,
        CinTableImportError* importError)
    {
        return ImportTable(InputMethod::Easy, L"", sourcePath, importError);
    }

    bool CinTableStorage::ImportTable(InputMethod method, const std::wstring& version,
        const wchar_t* sourcePath, CinTableImportError* importError)
    {
        if (importError)
            *importError = CinTableImportError::None;
        const auto fail = [importError](CinTableImportError reason) {
            if (importError)
                *importError = reason;
            return false;
        };
        if (!IsCurrentInteractiveUser())
            return fail(CinTableImportError::WrongAccount);
        std::string plaintext;
        std::wstring decodedSource;
        if (!ReadPlaintextBytes(sourcePath, &plaintext))
            return fail(CinTableImportError::InvalidSource);
        bool decoded = false;
        try {
            decoded = DecodeStrictUtf8(plaintext, &decodedSource) &&
                ValidateCinTable(decodedSource);
        }
        catch (...) {
            SecureClearString(&decodedSource);
            ClearBytes(&plaintext);
            throw;
        }
        SecureClearString(&decodedSource);
        if (!decoded) {
            ClearBytes(&plaintext);
            return fail(CinTableImportError::InvalidSource);
        }
#if defined(OPENTPM_STANDARD_INSTALL)
        if (!EnsureManagedDirectories()) {
            ClearBytes(&plaintext);
            return fail(CinTableImportError::StorageUnavailable);
        }
#endif

        std::vector<unsigned char> protectedKey;
        std::vector<unsigned char> container;
        if (!CinTableCrypto::Encrypt(plaintext, &protectedKey, &container)) {
            ClearBytes(&plaintext);
            return fail(CinTableImportError::StorageUnavailable);
        }
        ClearBytes(&plaintext);

        std::wstring containerPath;
        std::wstring keyPath;
        if (!GetManagedTablePath(method, version, &containerPath) ||
            !GetManagedKeyPath(method, version, &keyPath)) {
            CinTableCrypto::SecureClear(&protectedKey);
            CinTableCrypto::SecureClear(&container);
            return fail(CinTableImportError::StorageUnavailable);
        }
        const auto directory = std::filesystem::path(containerPath).parent_path();
        std::error_code error;
        if (version.empty()) {
            std::filesystem::create_directories(directory, error);
        }
        else if (!CreateDirectoryW(directory.c_str(), nullptr)) {
            CinTableCrypto::SecureClear(&protectedKey);
            CinTableCrypto::SecureClear(&container);
            return fail(CinTableImportError::StorageUnavailable);
        }
        if (error || !IsSafeDirectoryChain(directory, false)) {
            CinTableCrypto::SecureClear(&protectedKey);
            CinTableCrypto::SecureClear(&container);
            return fail(CinTableImportError::StorageUnavailable);
        }

        const std::wstring lockPath = (directory / L"active.lock").wstring();
        ManagedTableLock lock;
        if (lock.Acquire(lockPath, true) != LockResult::Locked ||
            !RecoverInterruptedPublish(keyPath, containerPath)) {
            CinTableCrypto::SecureClear(&protectedKey);
            CinTableCrypto::SecureClear(&container);
            return fail(CinTableImportError::StorageUnavailable);
        }

        const std::wstring temporaryKey = keyPath + L".tmp";
        const std::wstring temporaryContainer = containerPath + L".tmp";
        const std::wstring backupKey = keyPath + L".bak";
        const std::wstring backupContainer = containerPath + L".bak";

        bool succeeded = WriteSafeBytes(temporaryKey.c_str(), protectedKey) &&
            WriteSafeBytes(temporaryContainer.c_str(), container);
        CinTableCrypto::SecureClear(&protectedKey);
        CinTableCrypto::SecureClear(&container);
        if (!succeeded) {
            DeleteTransactionFiles(keyPath, containerPath);
            return fail(CinTableImportError::StorageUnavailable);
        }

        bool movedKey = false;
        bool movedContainer = false;
        succeeded = MoveExistingToBackup(keyPath, backupKey, &movedKey) &&
            MoveExistingToBackup(containerPath, backupContainer, &movedContainer);
        if (!succeeded) {
            RecoverInterruptedPublish(keyPath, containerPath);
            return fail(CinTableImportError::StorageUnavailable);
        }

        succeeded = MoveFileExW(temporaryContainer.c_str(), containerPath.c_str(),
                MOVEFILE_WRITE_THROUGH) != FALSE &&
            MoveFileExW(temporaryKey.c_str(), keyPath.c_str(),
                MOVEFILE_WRITE_THROUGH) != FALSE;
        if (succeeded)
            succeeded = VerifyPair(keyPath, containerPath);
        if (!succeeded) {
            RecoverInterruptedPublish(keyPath, containerPath);
            return fail(CinTableImportError::StorageUnavailable);
        }
        if (!DeleteTransactionFiles(keyPath, containerPath))
            return fail(CinTableImportError::CleanupIncomplete);
        return true;
    }

    bool CinTableStorage::HasManagedTable()
    {
        CinTableRevision revision;
        return GetManagedTableRevision(&revision) && revision.present;
    }

    bool CinTableStorage::RemoveManagedTable()
    {
        if (!IsCurrentInteractiveUser())
            return false;
        std::wstring containerPath;
        std::wstring keyPath;
        if (!GetManagedTablePath(&containerPath) || !GetManagedKeyPath(&keyPath))
            return false;
        const std::filesystem::path directory =
            std::filesystem::path(containerPath).parent_path();
        const DWORD attributes = GetFileAttributesW(directory.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES)
            return IsMissingFileError(GetLastError());
        if (!IsSafeDirectoryChain(directory, false))
            return false;
        const std::wstring lockPath = (directory / L"active.lock").wstring();
        ManagedTableLock lock;
        if (lock.Acquire(lockPath, true) != LockResult::Locked ||
            !RecoverInterruptedPublish(keyPath, containerPath)) {
            return false;
        }

        bool movedKey = false;
        bool movedContainer = false;
        if (!MoveExistingToBackup(keyPath, keyPath + L".bak", &movedKey) ||
            !MoveExistingToBackup(containerPath, containerPath + L".bak",
                &movedContainer)) {
            RecoverInterruptedPublish(keyPath, containerPath);
            return false;
        }
        if (!DeleteRegularFileIfPresent(keyPath + L".bak") ||
            !DeleteRegularFileIfPresent(containerPath + L".bak") ||
            !DeleteTransactionFiles(keyPath, containerPath) ||
            !DeleteRegularFileIfPresent((directory / L"active.cin").wstring()) ||
            !DeleteRegularFileIfPresent((directory / L"active.cin.tmp").wstring())) {
            return false;
        }
        CinTableRevision after;
        return CaptureRevision(keyPath, containerPath, &after) && !after.present;
    }

#if defined(KEYKEY_TSF_STORAGE_TEST)
    void CinTableStorage::SetTestManagedDirectory(const std::wstring& directory)
    {
        g_testManagedDirectory = directory;
    }
#endif
}
