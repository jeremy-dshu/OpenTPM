#pragma once

namespace
{
#if defined(OPENTPM_USER_SETUP_TEST)
    void (*g_testMigrationBeforePublish)() = nullptr;
    void (*g_testMigrationAfterPublish)() = nullptr;
#endif

    struct MigrationHandle
    {
        HANDLE value;
        explicit MigrationHandle(HANDLE handle) : value(handle)
        {
            Require(handle != INVALID_HANDLE_VALUE, "Cannot open migration file");
        }
        ~MigrationHandle() { CloseHandle(value); }
        MigrationHandle(const MigrationHandle&) = delete;
        MigrationHandle& operator=(const MigrationHandle&) = delete;
    };

    std::wstring MigrationDirectoryId(HANDLE directory)
    {
        BY_HANDLE_FILE_INFORMATION info = {};
        Require(GetFileInformationByHandle(directory, &info) &&
            (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
            (info.nFileIndexHigh || info.nFileIndexLow), "Invalid migration directory identity");
        wchar_t id[32];
        swprintf_s(id, L"%08lX-%08lX%08lX", info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow);
        return id;
    }

    fs::path MigrationOwnerPath(const fs::path& work)
    {
        CleanupParents held(work);
        return work / (L"owner-" + MigrationDirectoryId(held.Leaf()));
    }

    void RecoverMigration(const fs::path& work, const std::wstring& sid)
    {
        if (Missing(work)) return;
        {
            CleanupParents held(work);
            RequirePrivateSetupAccess(work, sid, true);
            const auto owner = MigrationOwnerPath(work), data = work / L"d";
            if (!fs::is_empty(work)) {
                Require(!Missing(owner) && ReadBytes(owner, 0).empty(), "Unrecognized personal migration directory");
                for (const auto& entry : fs::directory_iterator(work))
                    Require(entry.path() == owner || entry.path() == data, "Unrecognized personal migration entry");

                std::vector<fs::path> files, directories;
                PersonalCleanupResult result;
                CollectCleanup(data, files, directories, result);
                std::stable_partition(files.begin(), files.end(), CleanupKey);
                for (const auto& path : files) {
                    try { (void)CleanupFile(path); } catch (const std::exception&) {}
                }
                for (auto it = directories.rbegin(); it != directories.rend(); ++it) {
                    try { (void)CleanupFile(*it, true); } catch (const std::exception&) {}
                }
                Require(!result.unsafe && Missing(data), "Incomplete migration cleanup; close locked files and retry");
                Require(CleanupFile(owner), "Cannot remove migration ownership record");
            }
        }
        // The only markerless state we retire is an empty reserved directory.
        // This also covers a crash just before marker creation or after its deletion.
        Require(CleanupFile(work, true), "Cannot remove empty migration directory");
    }

    DWORD CALLBACK FlushMigrationStream(LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER streamSize,
        LARGE_INTEGER copied, DWORD, DWORD reason, HANDLE, HANDLE destination, LPVOID)
    {
        if (reason == CALLBACK_CHUNK_FINISHED && copied.QuadPart == streamSize.QuadPart &&
            !FlushFileBuffers(destination)) return PROGRESS_CANCEL;
        return PROGRESS_CONTINUE;
    }

    void CopyMigrationFile(const fs::path& source, const fs::path& target)
    {
        MigrationHandle in(CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        BY_HANDLE_FILE_INFORMATION info = {};
        Require(GetFileInformationByHandle(in.value, &info) &&
            !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)),
            "Unsafe migration source");
        // Keep Windows copy semantics, including read-only attributes, EFS and
        // named streams. The pinned source cannot be replaced while it is copied.
        Require(CopyFileExW(source.c_str(), target.c_str(), FlushMigrationStream, nullptr, nullptr,
            COPY_FILE_FAIL_IF_EXISTS) != FALSE, "Cannot copy legacy personal data");
    }

    void CopyMigrationTree(const fs::path& legacy, const fs::path& staging,
        std::vector<std::unique_ptr<ConfigurationLock>>& locks)
    {
        std::vector<fs::path> lockedPairs;
        const fs::path configuration = legacy / L"user" / ConfigurationPath().filename();
        if (!Missing(configuration)) {
            CleanupParents configurationParent(configuration.parent_path());
            locks.push_back(std::make_unique<ConfigurationLock>(configuration));
        }
        size_t entries = 4; // legacy root, work directory, ownership record and staged data root
        for (const wchar_t* name : { L"user", L"effect", L"easy", L"cnscj", L"generic" }) {
            const fs::path directory = legacy / name;
            if (Missing(directory)) continue;
            CleanupParents methodDirectory(directory);
            Require(++entries <= kCleanupEntryLimit, "Legacy migration entry limit");
            Require(CreateDirectoryW((staging / name).c_str(), nullptr), "Cannot create migration method directory");
            for (fs::recursive_directory_iterator it(directory), end; it != end; ++it) {
                const fs::path path = it->path();
                CleanupParents sourceParent(path.parent_path());
                const DWORD attributes = GetFileAttributesW(path.c_str());
                Require(++entries <= kCleanupEntryLimit && attributes != INVALID_FILE_ATTRIBUTES &&
                    !(attributes & FILE_ATTRIBUTE_REPARSE_POINT), "Unsafe legacy personal data");
                const fs::path target = staging / path.lexically_relative(legacy);
                CleanupParents targetParent(target.parent_path());
                if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
                    // legacy/work/d/method are already four levels in the uninstall walk.
                    Require(static_cast<unsigned>(it.depth()) + 4 < kCleanupDepthLimit,
                        "Legacy migration exceeds recoverable directory depth");
                    Require(CreateDirectoryW(target.c_str(), nullptr), "Cannot create migration subdirectory");
                    continue;
                }
                Require(path.extension() != L".txn", "Finish the previous setup recovery before upgrading");
                if (path.extension() == L".lock" || path.extension() == L".tmp") continue;
                if ((!_wcsicmp(path.filename().c_str(), L"active.cin.enc") ||
                    !_wcsicmp(path.filename().c_str(), L"active.key.dpapi")) &&
                    std::find(lockedPairs.begin(), lockedPairs.end(), path.parent_path()) == lockedPairs.end()) {
                    // Use the same lock file and byte range as dictionary writers.
                    locks.push_back(std::make_unique<ConfigurationLock>(path.parent_path() / L"active"));
                    const auto key = ReadBytes(path.parent_path() / L"active.key.dpapi", 64 * 1024);
                    const auto container = ReadBytes(path.parent_path() / L"active.cin.enc", 16 * 1024 * 1024 + 4096);
                    std::string text;
                    const bool valid = CinTableCrypto::Decrypt(key, container, &text);
                    if (!text.empty()) SecureZeroMemory(text.data(), text.size());
                    Require(valid, "Cannot validate the legacy encrypted dictionary and key pair");
                    lockedPairs.push_back(path.parent_path());
                }
                CopyMigrationFile(path, target);
            }
        }
    }

    void PublishMigration(const fs::path& data, const fs::path& root, const std::wstring& expectedId)
    {
        MigrationHandle directory(CreateFileW(data.c_str(), DELETE | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
        Require(MigrationDirectoryId(directory.value) == expectedId, "Migration directory changed before publication");
        const auto& name = root.native();
        const DWORD bytes = static_cast<DWORD>(name.size() * sizeof(wchar_t));
        std::vector<BYTE> buffer(sizeof(FILE_RENAME_INFO) + bytes, 0);
        auto rename = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
        rename->FileNameLength = bytes;
        memcpy(rename->FileName, name.data(), bytes);
        // Same-volume rename of the identified directory. ReplaceIfExists is FALSE.
        Require(SetFileInformationByHandle(directory.value, FileRenameInfo, rename, static_cast<DWORD>(buffer.size())),
            "Cannot publish migrated personal data");
    }

    void MigratePersonalData(const std::wstring& transaction)
    {
        (void)TransactionPath(transaction);
        PersonalMigrationMutex lock;
        Require(Missing(PersonalCleanupRoot()), "Pending personal removal must finish before migration");
        const fs::path root = PersonalRoot(), legacy = LegacyPersonalRoot();
        if (Missing(legacy)) return;
        CleanupParents legacyParents(legacy);
        const auto sid = CleanupSid();
        const auto work = legacy / L".otpm-mig", data = work / L"d";
        RecoverMigration(work, sid);
        if (!Missing(root)) return;
        Require(CreatePrivateSetupDirectory(work, sid), "Migration directory already exists");
        try {
            CleanupParents workParents(work);
            RequirePrivateSetupAccess(work, sid, true);
            WriteNew(MigrationOwnerPath(work), {}); // CREATE_NEW, identity-bound, flushed before any private bytes.
            Require(CreateDirectoryW(data.c_str(), nullptr), "Cannot create personal migration data directory");
            std::wstring id;
            std::vector<std::unique_ptr<ConfigurationLock>> sourceLocks;
            {
                CleanupParents dataParents(data);
                id = MigrationDirectoryId(dataParents.Leaf());
                CopyMigrationTree(legacy, data, sourceLocks);
#if defined(OPENTPM_USER_SETUP_TEST)
                if (g_testMigrationBeforePublish) g_testMigrationBeforePublish();
#endif
            }
            PublishMigration(data, root, id);
#if defined(OPENTPM_USER_SETUP_TEST)
            if (g_testMigrationAfterPublish) g_testMigrationAfterPublish();
#endif
        }
        catch (...) { RecoverMigration(work, sid); throw; }
        RecoverMigration(work, sid);
    }

    void RecoverUnpublishedMigration()
    {
        const auto work = LegacyPersonalRoot() / L".otpm-mig";
        if (Missing(work)) return;
        PersonalMigrationMutex lock;
        RecoverMigration(work, CleanupSid());
    }
}
