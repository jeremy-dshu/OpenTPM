#pragma once

// Included after the original-user setup and installation validation helpers.
namespace
{
    struct MethodPending
    {
        std::wstring transaction;
        fs::path root;
        DWORD before = 0, after = 0, expected = 0, alternate = 0;
        DWORD inFlight = 0, phase = 0, createdDirectories = 0;
    };

    fs::path MethodPendingPath()
    {
        Require(InstallLayout::SafeDirectory(PersonalRoot(), true), "Unsafe personal directory");
        return PersonalRoot() / L"user" / L".methods-pending.txn";
    }

    void CheckMethodRoot(const fs::path& root)
    {
        RequireUnelevated();
#if defined(OPENTPM_USER_SETUP_TEST)
        Require(root.is_absolute() && InstallLayout::SafeDirectory(root), "Unsafe isolated manager installation");
#else
        ValidateMethodManagerRoot(root.c_str());
#endif
    }

    class MethodOperationLock final
    {
    public:
        MethodOperationLock() : m_lock(MethodPendingPath()) {}
    private:
        // A persistent empty lock file is shared by all commands. It is never
        // unlinked, which prevents a second process from locking a new identity.
        ConfigurationLock m_lock;
    };

    std::vector<BYTE> MethodPendingBytes(const MethodPending& pending)
    {
        const std::wstring root = pending.root.wstring();
        Require(root.size() < 32768 && pending.transaction.size() == 32, "Invalid manager transaction");
        const DWORD header[] = { 0x4F544D4D, 1, pending.before, pending.after, pending.expected,
            pending.alternate, pending.inFlight, pending.phase, pending.createdDirectories,
            static_cast<DWORD>(root.size()) };
        std::vector<BYTE> bytes(reinterpret_cast<const BYTE*>(header),
            reinterpret_cast<const BYTE*>(header) + sizeof(header));
        const auto transaction = reinterpret_cast<const BYTE*>(pending.transaction.data());
        bytes.insert(bytes.end(), transaction, transaction + 32 * sizeof(wchar_t));
        const auto path = reinterpret_cast<const BYTE*>(root.data());
        bytes.insert(bytes.end(), path, path + root.size() * sizeof(wchar_t));
        return bytes;
    }

    MethodPending LoadMethodPending(const std::wstring& transaction, const fs::path& root)
    {
        (void)TransactionPath(transaction);
        const auto bytes = ReadBytes(MethodPendingPath(), 66000);
        DWORD header[10] = {};
        Require(bytes.size() >= sizeof(header) + 64, "Truncated manager recovery record");
        memcpy(header, bytes.data(), sizeof(header));
        Require(header[0] == 0x4F544D4D && header[1] == 1 && header[2] <= 7 && header[3] <= 7 &&
            header[4] <= 7 && header[5] <= 7 && header[6] <= 1 && header[7] <= 5 && header[8] < 64 &&
            header[9] > 0 && header[9] < 32768 && bytes.size() == sizeof(header) + 64 + header[9] * 2,
            "Invalid manager recovery record");
        MethodPending pending;
        pending.transaction.resize(32);
        memcpy(pending.transaction.data(), bytes.data() + sizeof(header), 64);
        std::wstring savedRoot(header[9], L'\0');
        memcpy(savedRoot.data(), bytes.data() + sizeof(header) + 64, header[9] * 2);
        Require(savedRoot.find(L'\0') == std::wstring::npos, "Invalid saved installation path");
        pending.root = savedRoot;
        Require(pending.transaction == transaction && pending.root == root,
            "Recovery record belongs to another transaction or installation");
        pending.before = header[2]; pending.after = header[3]; pending.expected = header[4];
        pending.alternate = header[5]; pending.inFlight = header[6]; pending.phase = header[7];
        pending.createdDirectories = header[8];
        return pending;
    }

    void UpdateMethodPending(const MethodPending& pending)
    {
        const fs::path temporary = MethodPendingPath().wstring() + L"." + pending.transaction + L".tmp";
        RemoveFile(temporary);
        WriteNew(temporary, MethodPendingBytes(pending));
        Require(MoveFileExW(temporary.c_str(), MethodPendingPath().c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE, "Cannot persist manager recovery state");
    }

    void PrepareMethods(const std::wstring& transaction, const fs::path& root,
        unsigned before, unsigned after, const std::wstring& source)
    {
        CheckMethodRoot(root);
        (void)TransactionPath(transaction);
        Require(before <= 7 && after <= 7, "Invalid input method selection");
        CheckOriginalUser();
        Require(Missing(MethodPendingPath()), "A previous input method change requires recovery");
        Require(EnabledMethods() == before, "Enabled input methods changed; reopen the manager");
        if (before == after) return;
        const bool addingGeneric = !(before & 4) && (after & 4);
        const bool importGeneric = addingGeneric && source != L"-";
        if (addingGeneric && !importGeneric) {
            InputMethodConfiguration configuration;
            std::wstring table;
            Require(SUCCEEDED(CinTableStorage::ReadManagedInputConfiguration(&configuration)) &&
                CinTableStorage::ReadManagedTable(InputMethod::Generic, configuration.versions[2], &table),
                "Select a CIN file before adding Generic input");
            if (!table.empty()) SecureZeroMemory(table.data(), table.size() * sizeof(wchar_t));
        }
        Journal directories;
        try {
            CreatePersonalDirectories(&directories);
            MethodOperationLock lock;
            CheckOriginalUser();
            Require(Missing(MethodPendingPath()) && EnabledMethods() == before,
                "Another input method change is in progress");
            MethodPending pending;
            pending.transaction = transaction; pending.root = root;
            pending.before = pending.expected = pending.alternate = before; pending.after = after;
            pending.createdDirectories = directories.createdDirectories;
            WriteNew(MethodPendingPath(), MethodPendingBytes(pending));
            try { Prepare(transaction, after, source, importGeneric, true); }
            catch (...) {
                // Prepare already attempts storage rollback. A remaining journal
                // means recovery did not finish, so retain both records.
                if (Missing(TransactionPath(transaction))) RemoveFile(MethodPendingPath());
                throw;
            }
        }
        catch (...) { RemoveCreatedDirectories(directories.createdDirectories); throw; }
    }

    void ChangeMethodMask(MethodPending* pending, unsigned target)
    {
        MethodProfiles profiles;
        unsigned current = profiles.Read();
        Require(current == pending->expected || (pending->inFlight && current == pending->alternate),
            "Enabled input methods changed outside this transaction; recovery was preserved");
        for (unsigned index = 0; index < 3; ++index) {
            const bool enabled = (target & (1u << index)) != 0;
            if (((current & (1u << index)) != 0) == enabled) continue;
            Require(profiles.Read() == current, "Input methods changed concurrently; recovery was preserved");
            pending->expected = current;
            pending->alternate = enabled ? current | (1u << index) : current & ~(1u << index);
            pending->inFlight = 1;
            UpdateMethodPending(*pending); // Persist both possible outcomes before the API call.
            profiles.Set(index, enabled);
            current = profiles.Read();
            Require(current == pending->alternate, "Windows did not apply the requested input method state");
            pending->expected = current; pending->inFlight = 0;
            UpdateMethodPending(*pending);
        }
        Require(profiles.Read() == target, "Input method verification failed");
        pending->expected = pending->alternate = target; pending->inFlight = 0;
    }

    void ApplyMethods(const std::wstring& transaction, const fs::path& root)
    {
        CheckMethodRoot(root);
        MethodOperationLock lock;
        MethodPending pending = LoadMethodPending(transaction, root);
        Require(pending.phase <= 1, "Manager transaction has already finished applying");
        Require(!Missing(TransactionPath(transaction)), "Storage recovery journal is missing");
        pending.phase = 1;
        UpdateMethodPending(pending);
        ChangeMethodMask(&pending, pending.after);
        pending.phase = 2;
        UpdateMethodPending(pending);
    }

    void RollbackMethods(const std::wstring& transaction, const fs::path& root)
    {
        CheckMethodRoot(root);
        (void)TransactionPath(transaction);
        if (Missing(MethodPendingPath())) {
            Require(Missing(TransactionPath(transaction)), "Storage journal requires separate recovery");
            return;
        }
        MethodOperationLock lock;
        MethodPending pending = LoadMethodPending(transaction, root);
        Require(pending.phase < 5, "Commit cleanup has started; retry commit instead of rollback");
        const unsigned current = EnabledMethods();
        Require(current == pending.before || current == pending.expected ||
            (pending.inFlight && current == pending.alternate),
            "Enabled input methods changed outside this transaction; recovery was preserved");
        pending.expected = current; pending.inFlight = 0; pending.phase = 3;
        UpdateMethodPending(pending);
        ChangeMethodMask(&pending, pending.before);
        pending.phase = 4;
        UpdateMethodPending(pending);
        Rollback(transaction);
        Require(EnabledMethods() == pending.before, "Original profile state could not be restored");
        RemoveFile(MethodPendingPath());
        RemoveCreatedDirectories(pending.createdDirectories);
    }

    void CommitMethods(const std::wstring& transaction, const fs::path& root)
    {
        CheckMethodRoot(root);
        MethodOperationLock lock;
        MethodPending pending = LoadMethodPending(transaction, root);
        Require((pending.phase == 2 || pending.phase == 5) && EnabledMethods() == pending.after,
            "Cannot commit an unverified or changed input method state");
        pending.phase = 5;
        UpdateMethodPending(pending);
        Commit(transaction);
        RemoveFile(MethodPendingPath());
    }
}
