#pragma once
#include <bcrypt.h>
#include <sddl.h>
#include <taskschd.h>
#include <cwctype>

namespace
{
    constexpr int kPersonalKeysPending = 4101;
    constexpr unsigned kCleanupDepthLimit = 64;
    constexpr size_t kCleanupEntryLimit = 100000;
    struct PersonalCleanupResult
    {
        unsigned remainingKeys = 0, remainingItems = 0;
        bool unsafe = false, legacyReview = false;
        int Code() const
        {
            if (unsafe) return 1603;
            if (remainingKeys) return kPersonalKeysPending;
            if (legacyReview) return kLegacyMigrationReview;
            return remainingItems ? 3010 : 0;
        }
    };
#if defined(OPENTPM_USER_SETUP_TEST)
    void (*g_testCleanupAttempt)(const fs::path&) = nullptr;
    std::wstring g_testCleanupTaskName, g_testCleanupTaskArguments;
#endif

    // Pin every ancestor without FILE_SHARE_DELETE. A checked parent cannot be
    // renamed/replaced by a junction between validation and handle deletion.
    class CleanupParents
    {
    public:
        explicit CleanupParents(const fs::path& path)
        {
            try {
                Require(path.is_absolute() && path.lexically_normal() == path, "Invalid cleanup parent");
                std::vector<fs::path> chain;
                for (auto current = path; !current.empty();) {
                    chain.push_back(current);
                    auto parent = current.parent_path();
                    if (parent == current) break;
                    current = parent;
                }
                for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
                    HANDLE handle = CreateFileW(it->c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
                    Require(handle != INVALID_HANDLE_VALUE, "Cannot pin cleanup parent");
                    handles.push_back(handle);
                    BY_HANDLE_FILE_INFORMATION info = {};
                    Require(GetFileInformationByHandle(handle, &info) &&
                        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                        !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT), "Unsafe cleanup parent");
                }
            }
            catch (...) { Close(); throw; }
        }
        ~CleanupParents() { Close(); }
        HANDLE Leaf() const { return handles.back(); }
        CleanupParents(const CleanupParents&) = delete;
        CleanupParents& operator=(const CleanupParents&) = delete;
    private:
        std::vector<HANDLE> handles;
        void Close() { for (auto handle : handles) CloseHandle(handle); handles.clear(); }
    };

    bool CleanupFile(const fs::path& path, bool directory = false)
    {
        if (Missing(path)) return true;
        CleanupParents parents(path.parent_path());
        HANDLE file = CreateFileW(path.c_str(), DELETE | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | (directory ? FILE_FLAG_BACKUP_SEMANTICS : 0), nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        BY_HANDLE_FILE_INFORMATION info = {};
        bool safe = GetFileInformationByHandle(file, &info) &&
            !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
            !!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == directory;
        if (safe && (info.dwFileAttributes & FILE_ATTRIBUTE_READONLY)) {
            // Do not change the attributes of an outside hard-link alias.
            FILE_BASIC_INFO basic = {};
            basic.FileAttributes = info.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY;
            if (!basic.FileAttributes) basic.FileAttributes = FILE_ATTRIBUTE_NORMAL;
            safe = info.nNumberOfLinks == 1 &&
                SetFileInformationByHandle(file, FileBasicInfo, &basic, sizeof(basic));
        }
        FILE_DISPOSITION_INFO discard = { TRUE };
        const bool removed = safe && SetFileInformationByHandle(file, FileDispositionInfo, &discard, sizeof(discard));
        CloseHandle(file);
        if (!removed) return false;
        // Delete-pending is not absence: another handle may still hold the file.
        return Missing(path);
    }

    bool CleanupKey(const fs::path& path)
    {
        std::wstring name = path.filename().wstring();
        std::transform(name.begin(), name.end(), name.begin(), towlower);
        return name.find(L".dpapi") != std::wstring::npos;
    }

    void CollectCleanup(const fs::path& root, std::vector<fs::path>& files,
        std::vector<fs::path>& directories, PersonalCleanupResult& result, unsigned depth = 0)
    {
        try {
            Require(depth < kCleanupDepthLimit && files.size() + directories.size() < kCleanupEntryLimit, "Cleanup tree limit");
            if (Missing(root)) return;
            CleanupParents parents(root);
            directories.push_back(root);
            std::error_code error;
            fs::directory_iterator iterator(root, error), end;
            Require(!error, "Cannot enumerate cleanup directory");
            for (; iterator != end; iterator.increment(error)) {
                Require(!error && files.size() + directories.size() < kCleanupEntryLimit, "Cannot enumerate cleanup entry");
                const auto path = iterator->path();
                const DWORD attributes = GetFileAttributesW(path.c_str());
                if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                    result.unsafe = true;
                    continue;
                }
                if (attributes & FILE_ATTRIBUTE_DIRECTORY) CollectCleanup(path, files, directories, result, depth + 1);
                else files.push_back(path);
            }
            Require(!error, "Cannot finish cleanup enumeration");
        }
        catch (const std::exception&) { result.unsafe = true; }
    }

    std::wstring CleanupSid();

    // The same Windows user can have more than one logon session.
    class PersonalMigrationMutex
    {
    public:
        PersonalMigrationMutex()
        {
#if defined(OPENTPM_USER_SETUP_TEST)
            const auto name = L"Local\\OpenTPM-Migration-Test-" + CleanupSid();
#else
            const auto name = L"Global\\OpenTPM-Migration-6FECF2A5-" + CleanupSid();
#endif
            mutex = CreateMutexW(nullptr, FALSE, name.c_str());
            Require(mutex != nullptr, "Cannot open personal migration lock");
            const DWORD status = WaitForSingleObject(mutex, 0);
            if (status != WAIT_OBJECT_0 && status != WAIT_ABANDONED) {
                CloseHandle(mutex);
                throw std::runtime_error("Another personal data migration or removal is running");
            }
        }
        ~PersonalMigrationMutex() { ReleaseMutex(mutex); CloseHandle(mutex); }
        PersonalMigrationMutex(const PersonalMigrationMutex&) = delete;
        PersonalMigrationMutex& operator=(const PersonalMigrationMutex&) = delete;
    private:
        HANDLE mutex;
    };

    fs::path MigrationOwnerPath(const fs::path& work);

    PersonalCleanupResult RemovePersonalData()
    {
        RequireUnelevated();
        PersonalMigrationMutex lock;
        const auto root = PersonalRoot();
        Require(!root.empty(), "Missing personal data root");
        const fs::path roots[] = { root, LegacyPersonalRoot() };
        PersonalCleanupResult result;
        std::vector<fs::path> files, directories;
        for (const auto& managed : roots) CollectCleanup(managed, files, directories, result);
        const auto work = LegacyPersonalRoot() / L".otpm-mig";
        fs::path owner;
        try { if (!Missing(work)) owner = MigrationOwnerPath(work); }
        catch (const std::exception&) { result.unsafe = true; }
        std::stable_partition(files.begin(), files.end(), CleanupKey);
        for (const auto& path : files) {
            if (path == owner) continue;
#if defined(OPENTPM_USER_SETUP_TEST)
            if (g_testCleanupAttempt) g_testCleanupAttempt(path);
#endif
            try { (void)CleanupFile(path); } catch (const std::exception&) { /* Continue with other keys and files. */ }
        }
        for (auto it = directories.rbegin(); it != directories.rend(); ++it) {
            try {
                if (*it == work && !owner.empty() && Missing(work / L"d")) (void)CleanupFile(owner);
                (void)CleanupFile(*it, true);
            } catch (const std::exception&) {}
        }
        // Only our settings tree, in both views. A registry failure must not
        // prevent the independent attempt to remove every file/key above.
        for (REGSAM view : { KEY_WOW64_32KEY, KEY_WOW64_64KEY }) {
            HKEY software = nullptr;
            const auto opened = RegOpenKeyExW(UserHive(), L"Software", REG_OPTION_OPEN_LINK,
                KEY_READ | KEY_WRITE | view, &software);
            if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND) continue;
            if (opened != ERROR_SUCCESS) { ++result.remainingItems; continue; }
            try {
                DWORD type = 0;
                Require(RegQueryValueExW(software, L"SymbolicLinkValue", nullptr, &type, nullptr, nullptr) == ERROR_FILE_NOT_FOUND,
                    "Unsafe settings ancestor");
                RequirePlainRegistryTree(software, L"OpenTPM");
                const auto removed = RegDeleteTreeW(software, L"OpenTPM");
                Require(removed == ERROR_SUCCESS || removed == ERROR_FILE_NOT_FOUND || removed == ERROR_PATH_NOT_FOUND,
                    "Cannot remove personal settings");
                Require(!KeyExists(software, L"OpenTPM"), "Personal settings remain");
            }
            catch (const std::exception&) { result.unsafe = true; }
            RegCloseKey(software);
        }
        // Re-enumerate: a successful delete call or an old list is insufficient.
        files.clear(); directories.clear();
        for (const auto& managed : roots) CollectCleanup(managed, files, directories, result);
        result.remainingItems += static_cast<unsigned>(files.size() + directories.size());
        for (const auto& path : files) if (CleanupKey(path)) ++result.remainingKeys;
        try { result.legacyReview = LegacyMigrationReviewNeeded(); }
        catch (const std::exception&) { result.unsafe = true; }
        return result;
    }

    fs::path PersonalCleanupRoot() { return PersonalRoot().parent_path() / L"o_tpm-cleanup"; }

    std::wstring CleanupSid()
    {
        HANDLE token = nullptr;
        Require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) != FALSE, "Cannot read cleanup identity");
        DWORD size = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        std::vector<BYTE> bytes(size);
        const BOOL read = GetTokenInformation(token, TokenUser, bytes.data(), size, &size);
        CloseHandle(token);
        Require(read != FALSE, "Cannot read cleanup user");
        LPWSTR text = nullptr;
        Require(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(bytes.data())->User.Sid, &text) != FALSE,
            "Cannot encode cleanup user");
        const std::wstring sid(text);
        LocalFree(text);
        return sid;
    }

    std::wstring CleanupHash(const std::vector<BYTE>& bytes)
    {
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        Require(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0, "Cannot hash cleanup helper");
        BYTE hash[32] = {};
        const auto status = BCryptHash(algorithm, nullptr, 0, const_cast<BYTE*>(bytes.data()),
            static_cast<ULONG>(bytes.size()), hash, sizeof(hash));
        BCryptCloseAlgorithmProvider(algorithm, 0);
        Require(status >= 0, "Cannot hash cleanup helper");
        std::wstring text;
        for (BYTE value : hash) { text += L"0123456789ABCDEF"[value >> 4]; text += L"0123456789ABCDEF"[value & 15]; }
        return text;
    }

    std::wstring CleanupAccountSid(const std::wstring& account)
    {
        // Scheduler readback normalizes a supplied SID to an account name.
        // Compare the resolved identity, rather than its display spelling.
        PSID parsed = nullptr;
        if (ConvertStringSidToSidW(account.c_str(), &parsed)) {
            LPWSTR text = nullptr;
            const BOOL converted = ConvertSidToStringSidW(parsed, &text);
            LocalFree(parsed);
            Require(converted != FALSE, "Cannot normalize cleanup account");
            const std::wstring result(text); LocalFree(text); return result;
        }
        DWORD size = 0, domainSize = 0;
        SID_NAME_USE use = SidTypeUnknown;
        LookupAccountNameW(nullptr, account.c_str(), nullptr, &size, nullptr, &domainSize, &use);
        Require(GetLastError() == ERROR_INSUFFICIENT_BUFFER && size, "Cannot resolve cleanup account");
        std::vector<BYTE> sid(size);
        std::wstring domain(domainSize, L'\0');
        Require(LookupAccountNameW(nullptr, account.c_str(), sid.data(), &size, domain.data(), &domainSize, &use),
            "Cannot resolve cleanup account");
        LPWSTR text = nullptr;
        Require(ConvertSidToStringSidW(sid.data(), &text), "Cannot encode cleanup account");
        const std::wstring result(text); LocalFree(text); return result;
    }

    std::wstring CleanupLiteral(const std::wstring& text)
    {
        std::wstring quoted = L"'";
        for (auto character : text) { quoted += character; if (character == L'\'') quoted += character; }
        return quoted + L"'";
    }

    std::wstring CleanupScript(const wchar_t* mode, const std::wstring& hash)
    {
        const HRSRC resource = FindResourceW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101), RT_RCDATA);
        Require(resource != nullptr, "Missing cleanup continuation script");
        const HGLOBAL loaded = LoadResource(GetModuleHandleW(nullptr), resource);
        const auto data = static_cast<const BYTE*>(LockResource(loaded));
        const DWORD size = SizeofResource(GetModuleHandleW(nullptr), resource);
        Require(data && size && size < 16000, "Invalid cleanup continuation script");
        std::wstring script(data, data + size);
        script += L"\nexit (Invoke-PersonalCleanup -Mode " + CleanupLiteral(mode) + L" -Sid " + CleanupLiteral(CleanupSid()) +
            L" -HelperHash " + CleanupLiteral(hash) + L")\n";
        return script;
    }

    std::vector<BYTE> CleanupHelperBytes()
    {
        wchar_t module[32768] = {};
        const DWORD length = GetModuleFileNameW(nullptr, module, ARRAYSIZE(module));
        Require(length && length < ARRAYSIZE(module), "Cannot locate cleanup helper");
        return ReadBytes(module, 16 * 1024 * 1024);
    }

    std::wstring CleanupPowerShell()
    {
        wchar_t system[MAX_PATH] = {};
        const auto length = GetSystemDirectoryW(system, ARRAYSIZE(system));
        Require(length && length < ARRAYSIZE(system), "Cannot locate cleanup PowerShell");
        return std::wstring(system) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    }

    std::wstring CleanupArguments(const std::wstring& script)
    {
        DWORD size = 0;
        const DWORD bytes = static_cast<DWORD>(script.size() * sizeof(wchar_t));
        Require(CryptBinaryToStringW(reinterpret_cast<const BYTE*>(script.data()), bytes,
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &size), "Cannot encode cleanup task");
        std::wstring encoded(size, L'\0');
        Require(CryptBinaryToStringW(reinterpret_cast<const BYTE*>(script.data()), bytes,
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, encoded.data(), &size), "Cannot encode cleanup task");
        encoded.resize(wcslen(encoded.c_str()));
        auto result = L"-NoProfile -NonInteractive -WindowStyle Hidden -EncodedCommand " + encoded;
        Require(result.size() + CleanupPowerShell().size() < 32000, "Cleanup task command is too long");
        return result;
    }

    template<class T> struct CleanupCom
    {
        T* value = nullptr;
        CleanupCom() = default;
        CleanupCom(const CleanupCom&) = delete;
        CleanupCom& operator=(const CleanupCom&) = delete;
        ~CleanupCom() { if (value) value->Release(); }
        T** Out() { return &value; }
        T* operator->() const { return value; }
    };
    struct CleanupString
    {
        BSTR value;
        explicit CleanupString(const std::wstring& text) : value(SysAllocString(text.c_str())) { Require(value != nullptr, "Cleanup string allocation"); }
        ~CleanupString() { SysFreeString(value); }
        operator BSTR() const { return value; }
    };

    void RegisterCleanupTask(const std::wstring& hash, bool& ownsTask)
    {
        ownsTask = false;
        const auto sid = CleanupSid();
        auto name = L"OpenTPM-PersonalCleanup-6FECF2A5-" + sid;
        auto arguments = CleanupArguments(CleanupScript(L"Run", hash));
#if defined(OPENTPM_USER_SETUP_TEST)
        Require(g_testCleanupTaskName.rfind(L"OpenTPM-PersonalCleanupTest-", 0) == 0 &&
            g_testCleanupTaskArguments == L"-NoProfile -NonInteractive -Command exit 0",
            "Test scheduler action was not isolated");
        name = g_testCleanupTaskName;
        arguments = g_testCleanupTaskArguments;
#endif
        CleanupCom<ITaskService> service;
        Require(SUCCEEDED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER,
            IID_ITaskService, reinterpret_cast<void**>(service.Out()))), "Cannot connect cleanup scheduler");
        VARIANT empty; VariantInit(&empty);
        Require(SUCCEEDED(service->Connect(empty, empty, empty, empty)), "Cannot connect cleanup scheduler");
        CleanupCom<ITaskFolder> folder;
        Require(SUCCEEDED(service->GetFolder(CleanupString(L"\\"), folder.Out())), "Cannot open cleanup task folder");
        CleanupCom<ITaskDefinition> definition;
        Require(SUCCEEDED(service->NewTask(0, definition.Out())), "Cannot define cleanup task");
        CleanupCom<IRegistrationInfo> info;
        const auto description = L"OpenTPM personal cleanup 1.11:" + sid + L":" + hash;
        Require(SUCCEEDED(definition->get_RegistrationInfo(info.Out())) &&
            SUCCEEDED(info->put_Description(CleanupString(description))), "Cannot identify cleanup task");
        CleanupCom<IPrincipal> principal;
        Require(SUCCEEDED(definition->get_Principal(principal.Out())) &&
            SUCCEEDED(principal->put_UserId(CleanupString(sid))) &&
            SUCCEEDED(principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN)) &&
            SUCCEEDED(principal->put_RunLevel(TASK_RUNLEVEL_LUA)), "Cannot restrict cleanup identity");
        CleanupCom<ITriggerCollection> triggers;
        CleanupCom<ITrigger> trigger;
        CleanupCom<ILogonTrigger> logon;
        Require(SUCCEEDED(definition->get_Triggers(triggers.Out())) &&
            SUCCEEDED(triggers->Create(TASK_TRIGGER_LOGON, trigger.Out())) &&
            SUCCEEDED(trigger->QueryInterface(IID_ILogonTrigger, reinterpret_cast<void**>(logon.Out()))) &&
            SUCCEEDED(logon->put_UserId(CleanupString(sid))), "Cannot define original-user cleanup trigger");
        CleanupCom<ITaskSettings> settings;
        Require(SUCCEEDED(definition->get_Settings(settings.Out())) &&
            SUCCEEDED(settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE)) &&
            SUCCEEDED(settings->put_StopIfGoingOnBatteries(VARIANT_FALSE)) &&
            SUCCEEDED(settings->put_StartWhenAvailable(VARIANT_TRUE)) &&
            SUCCEEDED(settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW)) &&
            SUCCEEDED(settings->put_ExecutionTimeLimit(CleanupString(L"PT10M"))), "Cannot set cleanup task lifetime");
        CleanupCom<IActionCollection> actions;
        CleanupCom<IAction> action;
        CleanupCom<IExecAction> execute;
        Require(SUCCEEDED(definition->get_Actions(actions.Out())) &&
            SUCCEEDED(actions->Create(TASK_ACTION_EXEC, action.Out())) &&
            SUCCEEDED(action->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(execute.Out()))) &&
            SUCCEEDED(execute->put_Path(CleanupString(CleanupPowerShell()))) &&
            SUCCEEDED(execute->put_Arguments(CleanupString(arguments))), "Cannot set cleanup action");
        // Refuse an existing same-name task unless its action and owner match.
        const auto verify = [&](IRegisteredTask* task) {
            const auto equal = [](auto getter, const std::wstring& expected, bool identity = false) {
                BSTR value = nullptr;
                const HRESULT read = getter(&value);
                const std::wstring actual(value ? value : L"");
                SysFreeString(value);
                return SUCCEEDED(read) && !actual.empty() && expected == (identity ? CleanupAccountSid(actual) : actual);
            };
            CleanupCom<ITaskDefinition> readback;
            CleanupCom<IPrincipal> owner;
            CleanupCom<IRegistrationInfo> registration;
            CleanupCom<IActionCollection> taskActions;
            CleanupCom<IAction> taskAction;
            CleanupCom<IExecAction> taskExecute;
            CleanupCom<ITriggerCollection> taskTriggers;
            CleanupCom<ITrigger> taskTrigger;
            CleanupCom<ILogonTrigger> taskLogon;
            TASK_RUNLEVEL_TYPE level = TASK_RUNLEVEL_HIGHEST;
            TASK_LOGON_TYPE type = TASK_LOGON_NONE;
            VARIANT_BOOL enabled = VARIANT_FALSE;
            LONG count = 0;
            Require(SUCCEEDED(task->get_Enabled(&enabled)) && enabled == VARIANT_TRUE &&
                SUCCEEDED(task->get_Definition(readback.Out())) &&
                SUCCEEDED(readback->get_Principal(owner.Out())) &&
                SUCCEEDED(owner->get_RunLevel(&level)) && level == TASK_RUNLEVEL_LUA &&
                SUCCEEDED(owner->get_LogonType(&type)) && type == TASK_LOGON_INTERACTIVE_TOKEN &&
                equal([&](BSTR* value) { return owner->get_UserId(value); }, sid, true) &&
                SUCCEEDED(readback->get_RegistrationInfo(registration.Out())) &&
                equal([&](BSTR* value) { return registration->get_Description(value); }, description) &&
                SUCCEEDED(readback->get_Actions(taskActions.Out())) &&
                SUCCEEDED(taskActions->get_Count(&count)) && count == 1 &&
                SUCCEEDED(taskActions->get_Item(1, taskAction.Out())) &&
                SUCCEEDED(taskAction->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(taskExecute.Out()))) &&
                equal([&](BSTR* value) { return taskExecute->get_Path(value); }, CleanupPowerShell()) &&
                equal([&](BSTR* value) { return taskExecute->get_Arguments(value); }, arguments) &&
                SUCCEEDED(readback->get_Triggers(taskTriggers.Out())) &&
                SUCCEEDED(taskTriggers->get_Count(&count)) && count == 1 &&
                SUCCEEDED(taskTriggers->get_Item(1, taskTrigger.Out())) &&
                SUCCEEDED(taskTrigger->get_Enabled(&enabled)) && enabled == VARIANT_TRUE &&
                SUCCEEDED(taskTrigger->QueryInterface(IID_ILogonTrigger, reinterpret_cast<void**>(taskLogon.Out()))) &&
                equal([&](BSTR* value) { return taskLogon->get_UserId(value); }, sid, true),
                "Cleanup task readback identity/action/trigger did not match");
        };
        CleanupCom<IRegisteredTask> existing;
        const HRESULT found = folder->GetTask(CleanupString(name), existing.Out());
        if (SUCCEEDED(found)) { verify(existing.value); ownsTask = true; return; }
        Require(found == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "Cannot inspect existing cleanup task");
        CleanupCom<IRegisteredTask> registered;
        VARIANT user; VariantInit(&user); user.vt = VT_BSTR; user.bstrVal = SysAllocString(sid.c_str());
        const HRESULT saved = folder->RegisterTaskDefinition(CleanupString(name), definition.value, TASK_CREATE,
            user, empty, TASK_LOGON_INTERACTIVE_TOKEN, empty, registered.Out());
        VariantClear(&user);
        Require(SUCCEEDED(saved), "Cannot register original-user cleanup retry");
        ownsTask = true;
        verify(registered.value);
    }

    DWORD RunPersonalCleanup(const wchar_t* mode)
    {
        RequireUnelevated();
        return RunRemovalPowerShell(CleanupScript(mode, CleanupHash(CleanupHelperBytes())));
    }

    bool CreatePrivateSetupDirectory(const fs::path& root, const std::wstring& sid)
    {
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        const auto sddl = L"O:" + sid + L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;" + sid + L")";
        Require(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1,
            &descriptor, nullptr), "Cannot protect private setup directory");
        SECURITY_ATTRIBUTES security = { sizeof(security), descriptor, FALSE };
        const BOOL created = CreateDirectoryW(root.c_str(), &security);
        const DWORD error = GetLastError();
        LocalFree(descriptor);
        Require(created || error == ERROR_ALREADY_EXISTS, "Cannot create private setup directory");
        return created != FALSE;
    }

    // The caller pins this directory and its ancestors throughout the check.
    void RequirePrivateSetupAccess(const fs::path& root, const std::wstring& sid, bool containsPersonalData)
    {
        PSECURITY_DESCRIPTOR access = nullptr;
        PSID owner = nullptr, user = nullptr;
        PACL dacl = nullptr;
        Require(ConvertStringSidToSidW(sid.c_str(), &user), "Invalid cleanup owner");
        const DWORD inspected = GetNamedSecurityInfoW(const_cast<LPWSTR>(root.c_str()), SE_FILE_OBJECT,
            OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr, &dacl, nullptr, &access);
        bool privateAccess = inspected == ERROR_SUCCESS && owner && EqualSid(owner, user) && dacl && IsValidAcl(dacl);
        if (privateAccess && containsPersonalData) {
            SECURITY_DESCRIPTOR_CONTROL control = 0;
            DWORD revision = 0;
            privateAccess = GetSecurityDescriptorControl(access, &control, &revision) && (control & SE_DACL_PROTECTED);
        }
        BYTE admin[SECURITY_MAX_SID_SIZE] = {}, system[SECURITY_MAX_SID_SIZE] = {};
        DWORD sidSize = sizeof(admin);
        privateAccess = privateAccess && CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, admin, &sidSize);
        sidSize = sizeof(system);
        privateAccess = privateAccess && CreateWellKnownSid(WinLocalSystemSid, nullptr, system, &sidSize);
        const DWORD modifying = FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_ATTRIBUTES | FILE_WRITE_EA |
            FILE_DELETE_CHILD | DELETE | WRITE_DAC | WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL;
        for (DWORD index = 0; privateAccess && index < dacl->AceCount; ++index) {
            void* entry = nullptr;
            privateAccess = GetAce(dacl, index, &entry) != FALSE;
            if (!privateAccess) break;
            const auto ace = static_cast<ACCESS_ALLOWED_ACE*>(entry);
            if (ace->Header.AceType == ACCESS_DENIED_ACE_TYPE) continue;
            privateAccess = ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE &&
                ((!containsPersonalData && !(ace->Mask & modifying)) || EqualSid(&ace->SidStart, user) ||
                    EqualSid(&ace->SidStart, admin) || EqualSid(&ace->SidStart, system));
        }
        if (access) LocalFree(access);
        LocalFree(user);
        Require(privateAccess, "Unexpected access rights on private setup directory");
    }

    void StagePersonalCleanup(const std::vector<BYTE>& helper)
    {
        RequireUnelevated();
        const auto root = PersonalCleanupRoot();
        Require(InstallLayout::SafeDirectory(root, true), "Unsafe cleanup continuation directory");
        const auto sid = CleanupSid();
        CreatePrivateSetupDirectory(root, sid);
        CleanupParents parents(root);
        RequirePrivateSetupAccess(root, sid, false);
        const auto path = root / L"OpenTPMUserSetup.exe";
        if (Missing(path)) WriteNew(path, helper);
        else Require(ReadBytes(path, 16 * 1024 * 1024) == helper, "Cleanup helper differs; inspect before replacing it");
        for (const auto& entry : fs::directory_iterator(root)) {
            Require(entry.path() == path, "Unexpected continuation file; no extra files were removed");
        }
    }

    DWORD PreparePersonalCleanup()
    {
        bool ownsTask = false;
        try {
            RequireUnelevated();
            const auto helper = CleanupHelperBytes();
            // If task creation is forbidden, do not leave a helper directory
            // that would unnecessarily block the next install attempt.
            RegisterCleanupTask(CleanupHash(helper), ownsTask);
            StagePersonalCleanup(helper);
            return 0;
        }
        catch (const std::exception& error) {
            std::fprintf(stderr, "Personal cleanup preparation: %s\n", error.what());
            if (!ownsTask) return 1603;
            try { if (RunPersonalCleanup(L"Cancel") == 0) return 1603; }
            catch (const std::exception&) {}
            return 4102; // Preparation changed state and rollback is incomplete.
        }
    }
}
