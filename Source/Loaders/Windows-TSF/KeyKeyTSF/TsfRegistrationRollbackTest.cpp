// Run the production registration entry points against isolated HKCU trees and
// fake TSF managers. Never call the system's Register/Unregister implementations.
#include "TsfTextService.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

const CLSID CLSID_KeyKeyTextService =
{ 0x6fecf2a5, 0x8d2d, 0x41c1, { 0x9a, 0xb4, 0xf6, 0xa4, 0x6d, 0xee, 0x54, 0xd7 } };
const GUID GUID_KeyKeyTraditionalChineseProfile =
{ 0xf0cb6b4b, 0xf0b7, 0x4b49, { 0xa4, 0x4c, 0x6d, 0xe1, 0xc4, 0x1f, 0xe2, 0x8e } };

namespace
{
    constexpr HRESULT kInjectedFailure = HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
    const wchar_t kClassPath[] = L"Software\\Classes\\CLSID\\{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}";
    const wchar_t kTipPath[] = L"Software\\Microsoft\\CTF\\TIP\\{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}";
    const wchar_t kLanguagePath[] = L"LanguageProfile\\0x00000404\\{F0CB6B4B-F0B7-4B49-A44C-6DE1C41FE28E}";
    HKEY testRoot = nullptr, machineRoot = nullptr, userRoot = nullptr;
    HKEY machineClasses = nullptr, userClasses = nullptr;
    unsigned cases = 0, failures = 0;
    std::vector<std::string> actions;
    int failComWrite = 0, comWrites = 0, failProfile = 0, failCategory = -1;
    int failCreate = 0, creates = 0, modulePathFailure = 0;
    int failUnregisterCategory = -1, failEnumeration = 0;
    bool failAfterWrite = false, faultOccurred = false, useUserCom = false;
    bool failRollbackWrite = false, ignoreRollbackWrite = false, failReads = false;
    bool failProfileRemoval = false;
    HRESULT initializeResult = S_OK;
    unsigned initializations = 0, uninitializations = 0, debugMessages = 0, transactions = 0;
    bool omitExistingProfile = false;
    bool failRollbackEnumeration = false, staleRollbackEnumeration = false;

    void Check(bool passed, const char* name)
    {
        ++cases;
        if (!passed) {
            ++failures;
            std::printf("FAIL case=%s\n", name);
        }
    }

    std::wstring GuidText(REFGUID guid)
    {
        wchar_t text[40] = {};
        StringFromGUID2(guid, text, ARRAYSIZE(text));
        return text;
    }

    bool Exists(HKEY root, const std::wstring& path)
    {
        HKEY key = nullptr;
        const LONG status = RegOpenKeyExW(root, path.c_str(), 0, KEY_READ, &key);
        if (key) RegCloseKey(key);
        return status == ERROR_SUCCESS;
    }

    void Write(HKEY root, const std::wstring& path, const wchar_t* name,
        DWORD type, const void* data, DWORD bytes)
    {
        HKEY key = nullptr;
        LONG status = RegCreateKeyExW(root, path.c_str(), 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, nullptr, &key, nullptr);
        if (status == ERROR_SUCCESS) {
            status = RegSetValueExW(key, name, 0, type, static_cast<const BYTE*>(data), bytes);
            RegCloseKey(key);
        }
        Check(status == ERROR_SUCCESS, "isolated_fixture_write");
    }

    void WriteString(HKEY root, const std::wstring& path, const wchar_t* name, const wchar_t* value)
    {
        Write(root, path, name, REG_SZ, value, static_cast<DWORD>((wcslen(value) + 1) * sizeof(wchar_t)));
    }

    std::wstring ReadString(HKEY root, const std::wstring& path, const wchar_t* name)
    {
        wchar_t value[1024] = {};
        DWORD bytes = sizeof(value);
        RegGetValueW(root, path.c_str(), name, RRF_RT_REG_SZ, nullptr, value, &bytes);
        return value;
    }

    void Delete(HKEY root, const std::wstring& path)
    {
        const LONG status = RegDeleteTreeW(root, path.c_str());
        Check(status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND,
            "isolated_fixture_delete");
    }

    // Handles below this boundary are already isolated handles, never HKLM/HKCU.
    HKEY RedirectRoot(HKEY root)
    {
        if (root == HKEY_LOCAL_MACHINE) return machineRoot;
        if (root == HKEY_CURRENT_USER) return userRoot;
        if (root == HKEY_CLASSES_ROOT) return useUserCom ? userClasses : machineClasses;
        return root;
    }

    LSTATUS TestRegOpenKeyExW(HKEY root, LPCWSTR path, DWORD options, REGSAM access, PHKEY key)
    {
        if (failReads) return ERROR_ACCESS_DENIED;
        return RegOpenKeyExW(RedirectRoot(root), path, options, access, key);
    }

    LSTATUS TestRegCreateKeyExW(HKEY root, LPCWSTR path, DWORD reserved, LPWSTR name,
        DWORD options, REGSAM access, const LPSECURITY_ATTRIBUTES security, PHKEY key, LPDWORD disposition)
    {
        if (faultOccurred && failRollbackWrite) return ERROR_ACCESS_DENIED;
        const bool fail = !faultOccurred && ++comWrites == failComWrite;
        if (fail && !failAfterWrite) { faultOccurred = true; return ERROR_WRITE_FAULT; }
        const LONG status = RegCreateKeyExW(RedirectRoot(root), path, reserved, name,
            options, access, security, key, disposition);
        if (fail) {
            if (*key) { RegCloseKey(*key); *key = nullptr; }
            faultOccurred = true;
            return ERROR_WRITE_FAULT;
        }
        return status;
    }

    LSTATUS TestRegSetValueExW(HKEY root, LPCWSTR name, DWORD reserved, DWORD type,
        const BYTE* data, DWORD bytes)
    {
        if (faultOccurred && failRollbackWrite) return ERROR_ACCESS_DENIED;
        if (faultOccurred && ignoreRollbackWrite) return ERROR_SUCCESS;
        const bool fail = !faultOccurred && ++comWrites == failComWrite;
        if (fail && !failAfterWrite) { faultOccurred = true; return ERROR_WRITE_FAULT; }
        const LONG status = RegSetValueExW(RedirectRoot(root), name, reserved, type, data, bytes);
        if (fail) { faultOccurred = true; return ERROR_WRITE_FAULT; }
        return status;
    }

    LSTATUS TestRegDeleteTreeW(HKEY root, LPCWSTR path)
    {
        if (faultOccurred && failRollbackWrite) return ERROR_ACCESS_DENIED;
        return RegDeleteTreeW(RedirectRoot(root), path);
    }

    LSTATUS TestRegDeleteValueW(HKEY root, LPCWSTR name)
    {
        if (faultOccurred && failRollbackWrite) return ERROR_ACCESS_DENIED;
        return RegDeleteValueW(RedirectRoot(root), name);
    }

    HRESULT TestCoInitializeEx(LPVOID, DWORD)
    { ++initializations; ++transactions; return initializeResult; }
    void TestCoUninitialize() { ++uninitializations; }
    void TestOutputDebugStringW(LPCWSTR text)
    {
        if (text && wcsstr(text, L"rollback incomplete")) ++debugMessages;
    }
    DWORD TestGetModuleFileNameW(HMODULE module, LPWSTR path, DWORD count)
    {
        if (modulePathFailure == 1) { SetLastError(ERROR_PATH_NOT_FOUND); return 0; }
        if (modulePathFailure == 2) return count;
        return GetModuleFileNameW(module, path, count);
    }

    template<class Interface, class Item>
    class FakeEnumeration final : public Interface
    {
    public:
        std::vector<Item> items;
        ULONG references = 1, cursor = 0;
        explicit FakeEnumeration(std::vector<Item> input) : items(std::move(input)) {}
        STDMETHODIMP QueryInterface(REFIID, void** result) override
        { *result = nullptr; return E_NOINTERFACE; }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override
        {
            const ULONG remaining = --references;
            if (!remaining) delete this;
            return remaining;
        }
        STDMETHODIMP Next(ULONG count, Item* output, ULONG* fetched) override
        {
            if (failEnumeration || (faultOccurred && failRollbackEnumeration)) return kInjectedFailure;
            ULONG copied = 0;
            while (copied < count && cursor < items.size()) output[copied++] = items[cursor++];
            if (fetched) *fetched = copied;
            return copied == count ? S_OK : S_FALSE;
        }
        STDMETHODIMP Skip(ULONG count) override
        { cursor = (std::min)(cursor + count, static_cast<ULONG>(items.size())); return S_OK; }
        STDMETHODIMP Reset() override { cursor = 0; return S_OK; }
        STDMETHODIMP Clone(Interface**) override { return E_NOTIMPL; }
    };

    class FakeProfiles final : public ITfInputProcessorProfiles
    {
    public:
        ULONG references = 1;
        STDMETHODIMP QueryInterface(REFIID, void** result) override
        { *result = static_cast<ITfInputProcessorProfiles*>(this); AddRef(); return S_OK; }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override { return --references; }
        STDMETHODIMP Register(REFCLSID clsid) override
        {
            Check(clsid == CLSID_KeyKeyTextService, "register_only_own_service");
            actions.push_back("register");
            if (failProfile == 1 && !failAfterWrite) { faultOccurred = true; return kInjectedFailure; }
            WriteString(machineRoot, kTipPath, L"ServiceMarker", L"new");
            if (failProfile == 1) { faultOccurred = true; return kInjectedFailure; }
            return S_OK;
        }
        STDMETHODIMP AddLanguageProfile(REFCLSID, LANGID language, REFGUID profile,
            const WCHAR* description, ULONG length, const WCHAR* icon, ULONG iconLength, ULONG index) override
        {
            Check(language == 0x0404 && profile == GUID_KeyKeyTraditionalChineseProfile, "add_only_own_profile");
            actions.push_back("profile");
            if (failProfile == 2 && !failAfterWrite) { faultOccurred = true; return kInjectedFailure; }
            const std::wstring path = std::wstring(kTipPath) + L"\\" + kLanguagePath;
            WriteString(machineRoot, path, L"Description", std::wstring(description, length).c_str());
            WriteString(machineRoot, path, L"IconFile", std::wstring(icon, iconLength).c_str());
            Write(machineRoot, path, L"IconIndex", REG_DWORD, &index, sizeof(index));
            WriteString(userRoot, path, L"UserMarker", L"new");
            if (failProfile == 2) { faultOccurred = true; return kInjectedFailure; }
            return S_OK;
        }
        STDMETHODIMP Unregister(REFCLSID) override
        {
            actions.push_back("unregister");
            if (failProfileRemoval) return E_ACCESSDENIED;
            Delete(machineRoot, kTipPath); Delete(userRoot, kTipPath);
            return S_OK;
        }
        STDMETHODIMP RemoveLanguageProfile(REFCLSID, LANGID, REFGUID) override
        {
            actions.push_back("remove-profile");
            if (failProfileRemoval) return E_ACCESSDENIED;
            Delete(machineRoot, std::wstring(kTipPath) + L"\\" + kLanguagePath);
            Delete(userRoot, std::wstring(kTipPath) + L"\\" + kLanguagePath);
            return S_OK;
        }
        STDMETHODIMP EnumInputProcessorInfo(IEnumGUID** output) override
        {
            std::vector<GUID> items{ GUID_NULL };
            if (Exists(machineRoot, kTipPath) || Exists(userRoot, kTipPath)) items.push_back(CLSID_KeyKeyTextService);
            *output = new FakeEnumeration<IEnumGUID, GUID>(std::move(items));
            return S_OK;
        }
        STDMETHODIMP EnumLanguageProfiles(LANGID, IEnumTfLanguageProfiles** output) override
        {
            std::vector<TF_LANGUAGEPROFILE> items(1);
            const std::wstring path = std::wstring(kTipPath) + L"\\" + kLanguagePath;
            if (!omitExistingProfile && (Exists(machineRoot, path) || Exists(userRoot, path))) {
                TF_LANGUAGEPROFILE profile = {};
                profile.clsid = CLSID_KeyKeyTextService;
                profile.guidProfile = GUID_KeyKeyTraditionalChineseProfile;
                profile.langid = 0x0404;
                items.push_back(profile);
            }
            *output = new FakeEnumeration<IEnumTfLanguageProfiles, TF_LANGUAGEPROFILE>(std::move(items));
            return S_OK;
        }
        STDMETHODIMP GetDefaultLanguageProfile(LANGID, REFGUID, CLSID*, GUID*) override { return E_NOTIMPL; }
        STDMETHODIMP SetDefaultLanguageProfile(LANGID, REFCLSID, REFGUID) override { return E_NOTIMPL; }
        STDMETHODIMP ActivateLanguageProfile(REFCLSID, LANGID, REFGUID) override { return E_NOTIMPL; }
        STDMETHODIMP GetActiveLanguageProfile(REFCLSID, LANGID*, GUID*) override { return E_NOTIMPL; }
        STDMETHODIMP GetLanguageProfileDescription(REFCLSID, LANGID, REFGUID, BSTR*) override { return E_NOTIMPL; }
        STDMETHODIMP GetCurrentLanguage(LANGID*) override { return E_NOTIMPL; }
        STDMETHODIMP ChangeCurrentLanguage(LANGID) override { return E_NOTIMPL; }
        STDMETHODIMP GetLanguageList(LANGID**, ULONG*) override { return E_NOTIMPL; }
        STDMETHODIMP EnableLanguageProfile(REFCLSID, LANGID, REFGUID, BOOL) override { return E_NOTIMPL; }
        STDMETHODIMP IsEnabledLanguageProfile(REFCLSID, LANGID, REFGUID, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP EnableLanguageProfileByDefault(REFCLSID, LANGID, REFGUID, BOOL) override { return E_NOTIMPL; }
        STDMETHODIMP SubstituteKeyboardLayout(REFCLSID, LANGID, REFGUID, HKL) override { return E_NOTIMPL; }
    } fakeProfiles;

    const GUID testCategories[] = {
        GUID_TFCAT_TIP_KEYBOARD, GUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT, GUID_TFCAT_TIPCAP_UIELEMENTENABLED,
        { 0x13a016df, 0x560b, 0x46cd, { 0x94, 0x7a, 0x4c, 0x3a, 0xf1, 0xe0, 0xe3, 0x5d } },
        { 0x25504fb4, 0x7bab, 0x4bc1, { 0x9c, 0x69, 0xcf, 0x81, 0x89, 0x0f, 0x0e, 0xf5 } },
    };
    std::wstring CategoryPath(REFGUID category, bool reverse)
    {
        const std::wstring service = GuidText(CLSID_KeyKeyTextService);
        return std::wstring(kTipPath) + (reverse ? L"\\Category\\Item\\" + service + L"\\" + GuidText(category)
            : L"\\Category\\Category\\" + GuidText(category) + L"\\" + service);
    }

    class FakeCategories final : public ITfCategoryMgr
    {
    public:
        ULONG references = 1;
        STDMETHODIMP QueryInterface(REFIID, void** result) override
        { *result = static_cast<ITfCategoryMgr*>(this); AddRef(); return S_OK; }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override { return --references; }
        STDMETHODIMP RegisterCategory(REFCLSID owner, REFGUID category, REFGUID item) override
        {
            Check(owner == CLSID_KeyKeyTextService && item == CLSID_KeyKeyTextService, "category_scope_is_own_tip");
            const int index = static_cast<int>(std::find(std::begin(testCategories), std::end(testCategories), category) - std::begin(testCategories));
            actions.push_back("category" + std::to_string(index));
            if (index == failCategory && !failAfterWrite) { faultOccurred = true; return kInjectedFailure; }
            WriteString(machineRoot, CategoryPath(category, false), L"", L"new");
            // Simulate a category API failing after writing only its forward index.
            if (index == failCategory) { faultOccurred = true; return kInjectedFailure; }
            WriteString(machineRoot, CategoryPath(category, true), L"", L"new");
            return S_OK;
        }
        STDMETHODIMP UnregisterCategory(REFCLSID, REFGUID category, REFGUID) override
        {
            const int index = static_cast<int>(std::find(std::begin(testCategories), std::end(testCategories), category) - std::begin(testCategories));
            actions.push_back("uncategory" + std::to_string(index));
            if (index == failUnregisterCategory) return E_ACCESSDENIED;
            Delete(machineRoot, CategoryPath(category, false));
            Delete(machineRoot, CategoryPath(category, true));
            return S_OK;
        }
        STDMETHODIMP EnumCategoriesInItem(REFGUID, IEnumGUID** output) override
        {
            std::vector<GUID> items;
            for (const GUID& category : testCategories) {
                if (Exists(machineRoot, CategoryPath(category, false))) items.push_back(category);
            }
            if (faultOccurred && staleRollbackEnumeration) items.push_back(testCategories[4]);
            *output = new FakeEnumeration<IEnumGUID, GUID>(std::move(items));
            return S_OK;
        }
        STDMETHODIMP EnumItemsInCategory(REFGUID, IEnumGUID**) override { return E_NOTIMPL; }
        STDMETHODIMP FindClosestCategory(REFGUID, GUID*, const GUID**, ULONG) override { return E_NOTIMPL; }
        STDMETHODIMP RegisterGUIDDescription(REFCLSID, REFGUID, const WCHAR*, ULONG) override { return E_NOTIMPL; }
        STDMETHODIMP UnregisterGUIDDescription(REFCLSID, REFGUID) override { return E_NOTIMPL; }
        STDMETHODIMP GetGUIDDescription(REFGUID, BSTR*) override { return E_NOTIMPL; }
        STDMETHODIMP RegisterGUIDDWORD(REFCLSID, REFGUID, DWORD) override { return E_NOTIMPL; }
        STDMETHODIMP UnregisterGUIDDWORD(REFCLSID, REFGUID) override { return E_NOTIMPL; }
        STDMETHODIMP GetGUIDDWORD(REFGUID, DWORD*) override { return E_NOTIMPL; }
        STDMETHODIMP RegisterGUID(REFGUID, TfGuidAtom*) override { return E_NOTIMPL; }
        STDMETHODIMP GetGUID(TfGuidAtom, GUID*) override { return E_NOTIMPL; }
        STDMETHODIMP IsEqualTfGuidAtom(TfGuidAtom, REFGUID, BOOL*) override { return E_NOTIMPL; }
    } fakeCategories;

    HRESULT TestCoCreateInstance(REFCLSID clsid, LPUNKNOWN, DWORD, REFIID iid, LPVOID* result)
    {
        *result = nullptr;
        if (++creates == failCreate) return kInjectedFailure;
        if (clsid == CLSID_TF_InputProcessorProfiles && iid == IID_ITfInputProcessorProfiles)
            return fakeProfiles.QueryInterface(iid, result);
        if (clsid == CLSID_TF_CategoryMgr && iid == IID_ITfCategoryMgr)
            return fakeCategories.QueryInterface(iid, result);
        return E_NOINTERFACE;
    }

    // Optional host diagnostic: enumeration only, no registry or TSF writes.
    int ProbeReadOnly()
    {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const bool uninitialize = SUCCEEDED(hr);
        if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 2;
        ITfCategoryMgr* manager = nullptr;
        hr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
            IID_ITfCategoryMgr, reinterpret_cast<void**>(&manager));
        bool passed = SUCCEEDED(hr);
        if (manager) {
            for (const GUID& item : { CLSID_KeyKeyTextService, GUID_NULL }) {
                IEnumGUID* enumeration = nullptr;
                hr = manager->EnumCategoriesInItem(item, &enumeration);
                unsigned count = 0;
                if (SUCCEEDED(hr) && enumeration) {
                    GUID category = {};
                    ULONG fetched = 0;
                    while ((hr = enumeration->Next(1, &category, &fetched)) == S_OK && fetched == 1) ++count;
                    enumeration->Release();
                }
                std::printf("readonly_category_probe existing=%d hr=0x%08lX count=%u\n",
                    item == CLSID_KeyKeyTextService, hr, count);
                passed = passed && SUCCEEDED(hr);
            }
            manager->Release();
        }
        ITfInputProcessorProfiles* profiles = nullptr;
        hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
            IID_ITfInputProcessorProfiles, reinterpret_cast<void**>(&profiles));
        passed = passed && SUCCEEDED(hr);
        if (profiles) {
            IEnumGUID* services = nullptr;
            hr = profiles->EnumInputProcessorInfo(&services);
            passed = passed && SUCCEEDED(hr);
            unsigned serviceCount = 0;
            if (services) {
                GUID service = {};
                ULONG fetched = 0;
                while ((hr = services->Next(1, &service, &fetched)) == S_OK && fetched == 1) ++serviceCount;
                passed = passed && SUCCEEDED(hr);
                services->Release();
            }
            IEnumTfLanguageProfiles* languages = nullptr;
            hr = profiles->EnumLanguageProfiles(0x0404, &languages);
            passed = passed && SUCCEEDED(hr);
            unsigned profileCount = 0;
            if (languages) {
                TF_LANGUAGEPROFILE profile = {};
                ULONG fetched = 0;
                while ((hr = languages->Next(1, &profile, &fetched)) == S_OK && fetched == 1) ++profileCount;
                passed = passed && SUCCEEDED(hr);
                languages->Release();
            }
            std::printf("readonly_profile_probe services=%u profiles=%u hr=0x%08lX\n", serviceCount, profileCount, hr);
            profiles->Release();
        }
        if (uninitialize) CoUninitialize();
        std::printf("readonly_host_probe=%s architecture=%u real_registration_calls=0\n",
            passed ? "passed" : "failed", static_cast<unsigned>(sizeof(void*) * 8));
        return passed ? 0 : 1;
    }
}

#define CoCreateInstance TestCoCreateInstance
#define CoInitializeEx TestCoInitializeEx
#define CoUninitialize TestCoUninitialize
#define RegOpenKeyExW TestRegOpenKeyExW
#define RegCreateKeyExW TestRegCreateKeyExW
#define RegSetValueExW TestRegSetValueExW
#define RegDeleteTreeW TestRegDeleteTreeW
#define RegDeleteValueW TestRegDeleteValueW
#define GetModuleFileNameW TestGetModuleFileNameW
#define OutputDebugStringW TestOutputDebugStringW
#include "DllMain.cpp"
#undef CoCreateInstance
#undef CoInitializeEx
#undef CoUninitialize
#undef RegOpenKeyExW
#undef RegCreateKeyExW
#undef RegSetValueExW
#undef RegDeleteTreeW
#undef RegDeleteValueW
#undef GetModuleFileNameW
#undef OutputDebugStringW

namespace
{
    void Reset(bool existing, bool partialProfile = false)
    {
        failComWrite = comWrites = failProfile = failCreate = creates = modulePathFailure = 0;
        failCategory = failUnregisterCategory = -1;
        failEnumeration = 0; omitExistingProfile = false;
        failRollbackEnumeration = staleRollbackEnumeration = false;
        failAfterWrite = faultOccurred = useUserCom = failRollbackWrite = ignoreRollbackWrite = failReads = failProfileRemoval = false;
        initializeResult = S_OK;
        initializations = uninitializations = debugMessages = 0;
        actions.clear();
        for (HKEY root : { machineRoot, userRoot }) {
            Delete(root, kClassPath); Delete(root, kTipPath);
            WriteString(root, L"Software\\Classes\\CLSID\\{00000000-0000-0000-0000-000000000001}", L"", L"unrelated COM");
            WriteString(root, L"Software\\Microsoft\\CTF\\TIP\\{00000000-0000-0000-0000-000000000001}", L"", L"unrelated TIP");
            WriteString(root, L"OtherRegistryView\\CLSID", L"", L"other architecture must survive");
            if (existing) {
                WriteString(root, kClassPath, L"", L"previous COM description");
                WriteString(root, std::wstring(kClassPath) + L"\\InprocServer32", L"", L"C:\\Old\\KeyKeyTSF.dll");
                WriteString(root, std::wstring(kClassPath) + L"\\InprocServer32", L"ThreadingModel", L"Both");
                const BYTE opaque[] = { 0, 42, 0, 255, 64 };
                Write(root, kClassPath, L"UnrelatedBinary", REG_BINARY, opaque, sizeof(opaque));
                Write(root, kTipPath, L"ZeroLength", REG_NONE, nullptr, 0);
                WriteString(root, std::wstring(kTipPath) + L"\\LanguageProfile\\0x00000409\\OtherProfile", L"Description", L"other profile");
                if (!partialProfile) {
                    const std::wstring path = std::wstring(kTipPath) + L"\\" + kLanguagePath;
                    WriteString(root, path, L"Description", L"previous profile description");
                    WriteString(root, path, L"IconFile", L"C:\\Old\\icon.ico");
                    const DWORD disabled = 0;
                    Write(root, path, L"Enable", REG_DWORD, &disabled, sizeof(disabled));
                }
            }
        }
        if (existing) {
            for (int index : { 0, 2 }) {
                WriteString(machineRoot, CategoryPath(testCategories[index], false), L"", L"existing category");
                WriteString(machineRoot, CategoryPath(testCategories[index], true), L"", L"existing category");
            }
        }
    }

    struct Before
    {
        RegistrationTree machine, user;
        Before()
        {
            Check(ReadRegistrationTree(machineRoot, L"", &machine) == S_OK, "snapshot_whole_isolated_machine");
            Check(ReadRegistrationTree(userRoot, L"", &user) == S_OK, "snapshot_whole_isolated_user");
        }
        void Verify() const
        {
            RegistrationTree actualMachine, actualUser;
            Check(ReadRegistrationTree(machineRoot, L"", &actualMachine) == S_OK &&
                SameRegistrationTree(machine, actualMachine), "machine_tree_exactly_restored_including_unrelated_keys");
            Check(ReadRegistrationTree(userRoot, L"", &actualUser) == S_OK &&
                SameRegistrationTree(user, actualUser), "user_tree_exactly_restored_including_disabled_profile");
            Check(fakeProfiles.references == 1 && fakeCategories.references == 1, "all_com_references_released");
            Check(initializations == 1 && uninitializations == 1, "com_initialization_balanced");
        }
    };

    void CheckFailure(const Before& before)
    {
        Check(DllRegisterServer() == kInjectedFailure, "original_registration_failure_is_returned");
        Check(faultOccurred, "requested_failure_was_reached");
        before.Verify();
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc == 2 && std::wstring(argv[1]) == L"--probe-readonly") return ProbeReadOnly();
    if (argc != 1) return 2;
    GUID run = {};
    if (FAILED(CoCreateGuid(&run))) return 2;
    const std::wstring testPath = L"Software\\OpenTPM\\Tests\\RegistrationRollback-" + GuidText(run);
    if (testPath.find(L"Software\\OpenTPM\\Tests\\RegistrationRollback-") != 0) return 2;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, testPath.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE,
        KEY_ALL_ACCESS, nullptr, &testRoot, nullptr) != ERROR_SUCCESS) return 2;
    if (RegCreateKeyExW(testRoot, L"Machine", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &machineRoot, nullptr) ||
        RegCreateKeyExW(testRoot, L"User", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &userRoot, nullptr) ||
        RegCreateKeyExW(machineRoot, L"Software\\Classes", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &machineClasses, nullptr) ||
        RegCreateKeyExW(userRoot, L"Software\\Classes", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &userClasses, nullptr)) return 2;
    g_moduleInstance = GetModuleHandleW(nullptr);

    for (bool existing : { false, true }) {
        for (bool userCom : { false, true }) {
            for (bool after : { false, true }) {
                for (int operation = 1; operation <= 5; ++operation) {
                    Reset(existing); useUserCom = userCom;
                    Before before;
                    failComWrite = operation; failAfterWrite = after;
                    CheckFailure(before);
                    Check(actions.empty(), "com_failure_does_not_start_profile_or_categories");
                }
                for (int stage : { 1, 2 }) {
                    Reset(existing); useUserCom = userCom;
                    Before before;
                    failProfile = stage; failAfterWrite = after;
                    CheckFailure(before);
                }
                for (int category = 0; category < 5; ++category) {
                    if (existing && (category == 0 || category == 2)) continue;
                    Reset(existing); useUserCom = userCom;
                    Before before;
                    failCategory = category; failAfterWrite = after;
                    CheckFailure(before);
                    std::vector<std::string> undone;
                    for (const std::string& action : actions) {
                        if (action.find("uncategory") == 0) undone.push_back(action);
                    }
                    std::vector<std::string> expected;
                    for (int index = category; index >= 0; --index) {
                        if (!existing || (index != 0 && index != 2)) expected.push_back("uncategory" + std::to_string(index));
                    }
                    Check(undone == expected, "new_categories_rolled_back_in_reverse_including_failed_call");
                    Check(!existing || std::find(actions.begin(), actions.end(), "unregister") == actions.end(),
                        "existing_service_is_never_wholesale_unregistered_on_failure");
                }
            }
        }
    }
    for (bool after : { false, true }) {
        Reset(true, true);
        Before before;
        failCategory = 4; failAfterWrite = after;
        CheckFailure(before);
        Check(std::find(actions.begin(), actions.end(), "remove-profile") != actions.end(), "new_profile_only_removed_from_existing_service");
        Check(std::find(actions.begin(), actions.end(), "unregister") == actions.end(), "other_language_profiles_are_not_unregistered");
    }
    Reset(true);
    {
        Before before; omitExistingProfile = true; failCategory = 4; failAfterWrite = true;
        CheckFailure(before);
        Check(std::find(actions.begin(), actions.end(), "remove-profile") == actions.end() &&
            std::find(actions.begin(), actions.end(), "unregister") == actions.end(),
            "profile_missing_from_enumeration_is_preserved_using_original_registry_snapshot");
    }
    for (int creation = 1; creation <= 4; ++creation) {
        Reset(true); Before before; failCreate = creation;
        Check(DllRegisterServer() == kInjectedFailure, "tsf_manager_creation_failure_returned");
        before.Verify();
    }
    for (int pathFailure : { 1, 2 }) {
        Reset(true); Before before; modulePathFailure = pathFailure;
        const HRESULT expected = HRESULT_FROM_WIN32(pathFailure == 1 ? ERROR_PATH_NOT_FOUND : ERROR_INSUFFICIENT_BUFFER);
        Check(DllRegisterServer() == expected, "invalid_or_truncated_dll_path_rejected");
        before.Verify();
    }
    Reset(true);
    {
        Before before; failEnumeration = 1;
        Check(DllRegisterServer() == kInjectedFailure, "failed_membership_enumeration_aborts_before_writes");
        failEnumeration = 0;
        before.Verify();
        Check(comWrites == 0 && actions.empty(), "enumeration_failure_does_not_mutate_any_registration");
    }
    Reset(true);
    {
        Before before; failReads = true;
        Check(DllRegisterServer() == E_ACCESSDENIED, "unreadable_snapshot_aborts_before_writes");
        failReads = false;
        before.Verify();
        Check(comWrites == 0 && actions.empty(), "snapshot_failure_does_not_mutate_registration");
    }
    Reset(true);
    initializeResult = E_ACCESSDENIED;
    Check(DllRegisterServer() == E_ACCESSDENIED && !uninitializations && !comWrites && actions.empty(),
        "com_initialization_failure_leaves_no_registration_and_no_uninitialize");

    for (int failureMode : { 0, 1, 2, 3 }) {
        Reset(true); failCategory = 4; failAfterWrite = true;
        failRollbackWrite = failureMode == 0;
        ignoreRollbackWrite = failureMode == 1;
        failUnregisterCategory = failureMode == 2 ? 4 : -1;
        if (failureMode == 3) { Reset(false); failCategory = 4; failProfileRemoval = true; }
        Check(DllRegisterServer() == kRegistrationRollbackFailed, "rollback_error_or_failed_readback_never_reported_as_original_clean_failure");
        Check(debugMessages == 1, "rollback_incomplete_diagnostic_is_emitted");
        Check(std::find(actions.begin(), actions.end(), "uncategory0") != actions.end() || failureMode != 3,
            "rollback_continues_after_a_cleanup_failure");
    }
    for (bool stale : { false, true }) {
        Reset(true); failCategory = 4;
        failRollbackEnumeration = !stale; staleRollbackEnumeration = stale;
        Check(DllRegisterServer() == kRegistrationRollbackFailed,
            "rollback_tsf_readback_failure_or_stale_api_state_is_reported_incomplete");
        Check(debugMessages == 1, "tsf_readback_failure_has_incomplete_rollback_diagnostic");
    }

    for (HRESULT initialization : { S_OK, S_FALSE, RPC_E_CHANGED_MODE }) {
        Reset(true); initializeResult = initialization;
        Check(SUCCEEDED(DllRegisterServer()), "successful_reregistration_still_supported");
        Check(initializations == 1 && uninitializations == (initialization == RPC_E_CHANGED_MODE ? 0u : 1u),
            "com_apartment_success_sfalse_and_changedmode_balanced");
        Check(ReadString(useUserCom ? userRoot : machineRoot, kClassPath, L"") == L"OpenTPM", "successful_com_description_updated");
        Check(ReadString(machineRoot, std::wstring(kTipPath) + L"\\" + kLanguagePath, L"Description") == L"OpenTPM輕鬆詞庫",
            "successful_profile_name_updated_not_skipped");
        Check(ReadString(machineRoot, CategoryPath(testCategories[0], false), L"") == L"existing category", "preexisting_category_not_rewritten");
        Check(fakeProfiles.references == 1 && fakeCategories.references == 1, "successful_registration_releases_managers");
    }
    Reset(false);
    Check(SUCCEEDED(DllRegisterServer()), "fresh_registration_success");
    Check(SUCCEEDED(DllUnregisterServer()), "normal_unregistration_success");
    Check(!Exists(machineRoot, kClassPath) && !Exists(machineRoot, kTipPath), "normal_unregister_removes_own_roots");
    for (int failureMode : { 0, 1, 2 }) {
        Reset(true);
        if (failureMode == 0) failUnregisterCategory = 0;
        if (failureMode == 1) failProfileRemoval = true;
        if (failureMode == 2) initializeResult = E_ACCESSDENIED;
        Check(FAILED(DllUnregisterServer()), "unregistration_failure_not_hidden_by_successful_com_delete");
        Check(!Exists(machineRoot, kClassPath), "unregistration_attempts_other_cleanup_after_failure");
    }

    failReads = faultOccurred = failRollbackWrite = false;
    RegCloseKey(userClasses); RegCloseKey(machineClasses);
    RegCloseKey(userRoot); RegCloseKey(machineRoot); RegCloseKey(testRoot);
    Check(RegDeleteTreeW(HKEY_CURRENT_USER, testPath.c_str()) == ERROR_SUCCESS, "delete_only_this_run_guid_test_root");
    Check(!Exists(HKEY_CURRENT_USER, testPath), "isolated_test_root_removed");
    std::printf("cases=%u failures=%u transactions=%u architecture=%u isolated_registry=1 real_tsf_registration=0\n",
        cases, failures, transactions, static_cast<unsigned>(sizeof(void*) * 8));
    return failures ? 1 : 0;
}
