#include "TsfTextService.h"
#if defined(OPENTPM_STANDARD_INSTALL)
#include "OpenTPMInstallLayout.h"
#include "KeyKeyTSFResources.h"
#endif

#include <algorithm>
#include <new>
#include <string>
#include <strsafe.h>
#include <vector>

HINSTANCE g_moduleInstance = nullptr;
volatile LONG g_moduleReferenceCount = 0;

namespace
{
    const wchar_t kServiceDescription[] = L"OpenTPM";
    const wchar_t kThreadingModel[] = L"Apartment";
    const LANGID kTraditionalChinese = MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL);
    // These Windows 8+ TSF capability GUIDs are not exposed by every SDK.
    // They declare that the TIP supports the Windows input-mode icon surface.
    const GUID kTipCapImmersiveSupport =
    { 0x13a016df, 0x560b, 0x46cd, { 0x94, 0x7a, 0x4c, 0x3a, 0xf1, 0xe0, 0xe3, 0x5d } };
    const GUID kTipCapSystraySupport =
    { 0x25504fb4, 0x7bab, 0x4bc1, { 0x9c, 0x69, 0xcf, 0x81, 0x89, 0x0f, 0x0e, 0xf5 } };
    const GUID kKeyboardCategories[] = {
        GUID_TFCAT_TIP_KEYBOARD,
        GUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT,
        GUID_TFCAT_TIPCAP_UIELEMENTENABLED,
        kTipCapImmersiveSupport,
        kTipCapSystraySupport,
    };
    const HRESULT kRegistrationRollbackFailed = HRESULT_FROM_WIN32(ERROR_CAN_NOT_COMPLETE);

    void KeepFirstFailure(HRESULT result, HRESULT* first)
    {
        if (FAILED(result) && SUCCEEDED(*first))
            *first = result;
    }

    struct RegistrationKey
    {
        HKEY handle = nullptr;
        ~RegistrationKey() { if (handle) RegCloseKey(handle); }
    };

    struct RegistrationValue
    {
        std::wstring name;
        DWORD type = REG_NONE;
        std::vector<BYTE> data;
    };

    struct RegistrationTree
    {
        std::wstring name;
        bool exists = false;
        std::vector<RegistrationValue> values;
        std::vector<RegistrationTree> children;
    };

    template<class Entry>
    const Entry* FindRegistrationEntry(const std::vector<Entry>& entries, const std::wstring& name)
    {
        for (const Entry& entry : entries) {
            if (_wcsicmp(entry.name.c_str(), name.c_str()) == 0)
                return &entry;
        }
        return nullptr;
    }

    // Only the four OpenTPM-owned CLSID/TIP trees are captured, in memory.
    // Never snapshot/delete their parent Classes, CTF, or other services.
    HRESULT ReadRegistrationTree(HKEY parent, const wchar_t* path, RegistrationTree* tree)
    {
        RegistrationKey key;
        LONG status = RegOpenKeyExW(parent, path, REG_OPTION_OPEN_LINK, KEY_READ, &key.handle);
        if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND)
            return S_OK;
        if (status != ERROR_SUCCESS)
            return HRESULT_FROM_WIN32(status);
        tree->exists = true;
        DWORD maxChild = 0, maxName = 0, maxData = 0;
        status = RegQueryInfoKeyW(key.handle, nullptr, nullptr, nullptr, nullptr,
            &maxChild, nullptr, nullptr, &maxName, &maxData, nullptr, nullptr);
        if (status != ERROR_SUCCESS)
            return HRESULT_FROM_WIN32(status);
        std::vector<wchar_t> name((std::max)(maxChild, maxName) + 1);
        std::vector<BYTE> data((std::max)(maxData, DWORD(1)));
        for (DWORD index = 0; ; ++index) {
            DWORD length = static_cast<DWORD>(name.size()), bytes = static_cast<DWORD>(data.size()), type = 0;
            status = RegEnumValueW(key.handle, index, name.data(), &length, nullptr,
                &type, data.data(), &bytes);
            if (status == ERROR_NO_MORE_ITEMS)
                break;
            if (status != ERROR_SUCCESS)
                return HRESULT_FROM_WIN32(status);
            // Refuse registry links rather than following them outside our scope.
            if (type == REG_LINK)
                return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
            tree->values.push_back({ std::wstring(name.data(), length), type,
                std::vector<BYTE>(data.data(), data.data() + bytes) });
        }
        for (DWORD index = 0; ; ++index) {
            DWORD length = static_cast<DWORD>(name.size());
            status = RegEnumKeyExW(key.handle, index, name.data(), &length,
                nullptr, nullptr, nullptr, nullptr);
            if (status == ERROR_NO_MORE_ITEMS)
                break;
            if (status != ERROR_SUCCESS)
                return HRESULT_FROM_WIN32(status);
            RegistrationTree child;
            child.name.assign(name.data(), length);
            HRESULT hr = ReadRegistrationTree(key.handle, child.name.c_str(), &child);
            if (FAILED(hr))
                return hr;
            tree->children.push_back(std::move(child));
        }
        return S_OK;
    }

    bool SameRegistrationTree(const RegistrationTree& left, const RegistrationTree& right)
    {
        if (left.exists != right.exists || left.values.size() != right.values.size() ||
            left.children.size() != right.children.size())
            return false;
        for (const RegistrationValue& value : left.values) {
            const auto* other = FindRegistrationEntry(right.values, value.name);
            if (!other || value.type != other->type || value.data != other->data)
                return false;
        }
        for (const RegistrationTree& child : left.children) {
            const auto* other = FindRegistrationEntry(right.children, child.name);
            if (!other || !SameRegistrationTree(child, *other))
                return false;
        }
        return true;
    }

    bool RegistrationContainsProfile(const RegistrationTree& tree, const std::wstring& profile)
    {
        for (const RegistrationTree& child : tree.children) {
            if (_wcsicmp(child.name.c_str(), profile.c_str()) == 0 ||
                RegistrationContainsProfile(child, profile))
                return true;
        }
        return false;
    }

    HRESULT RestoreRegistrationTree(HKEY parent, const wchar_t* path,
        const RegistrationTree& before)
    {
        RegistrationTree current;
        HRESULT hr = ReadRegistrationTree(parent, path, &current);
        if (FAILED(hr) || SameRegistrationTree(before, current))
            return hr;
        if (!before.exists) {
            const LONG status = RegDeleteTreeW(parent, path);
            return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND
                ? S_OK : HRESULT_FROM_WIN32(status);
        }
        RegistrationKey key;
        const LONG status = RegCreateKeyExW(parent, path, 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_READ | KEY_WRITE, nullptr, &key.handle, nullptr);
        if (status != ERROR_SUCCESS)
            return HRESULT_FROM_WIN32(status);
        // Restore values in place so existing key ACLs and unrelated data survive.
        HRESULT result = S_OK;
        for (const RegistrationValue& value : current.values) {
            if (!FindRegistrationEntry(before.values, value.name))
                KeepFirstFailure(HRESULT_FROM_WIN32(RegDeleteValueW(key.handle,
                    value.name.c_str())), &result);
        }
        for (const RegistrationValue& value : before.values) {
            const auto* other = FindRegistrationEntry(current.values, value.name);
            if (!other || value.type != other->type || value.data != other->data)
                KeepFirstFailure(HRESULT_FROM_WIN32(RegSetValueExW(key.handle,
                    value.name.c_str(), 0, value.type, value.data.data(),
                    static_cast<DWORD>(value.data.size()))), &result);
        }
        for (const RegistrationTree& child : current.children) {
            if (!FindRegistrationEntry(before.children, child.name))
                KeepFirstFailure(HRESULT_FROM_WIN32(RegDeleteTreeW(key.handle,
                    child.name.c_str())), &result);
        }
        for (const RegistrationTree& child : before.children)
            KeepFirstFailure(RestoreRegistrationTree(key.handle, child.name.c_str(), child), &result);
        return result;
    }

    struct RegistrationSnapshot
    {
        HKEY root = nullptr;
        std::wstring path;
        RegistrationTree tree;
    };

    HRESULT CaptureRegistration(std::vector<RegistrationSnapshot>* snapshots)
    {
        wchar_t clsid[40] = {};
        if (!StringFromGUID2(CLSID_KeyKeyTextService, clsid, ARRAYSIZE(clsid)))
            return E_FAIL;
        for (const wchar_t* prefix : { L"Software\\Classes\\CLSID\\",
            L"Software\\Microsoft\\CTF\\TIP\\" }) {
            for (HKEY root : { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER }) {
                RegistrationSnapshot snapshot;
                snapshot.root = root;
                snapshot.path = std::wstring(prefix) + clsid;
                HRESULT hr = ReadRegistrationTree(root, snapshot.path.c_str(), &snapshot.tree);
                if (FAILED(hr))
                    return hr;
                snapshots->push_back(std::move(snapshot));
            }
        }
        return S_OK;
    }

    HRESULT RestoreRegistration(const std::vector<RegistrationSnapshot>& snapshots)
    {
        HRESULT result = S_OK;
        // Undo TIP/Profile/category changes before COM, in reverse write order.
        for (auto entry = snapshots.rbegin(); entry != snapshots.rend(); ++entry)
            KeepFirstFailure(RestoreRegistrationTree(entry->root, entry->path.c_str(), entry->tree), &result);
        for (const RegistrationSnapshot& snapshot : snapshots) {
            RegistrationTree verified;
            HRESULT hr = ReadRegistrationTree(snapshot.root, snapshot.path.c_str(), &verified);
            KeepFirstFailure(hr, &result);
            if (SUCCEEDED(hr) && !SameRegistrationTree(snapshot.tree, verified))
                KeepFirstFailure(kRegistrationRollbackFailed, &result);
        }
        return result;
    }

    HRESULT SetRegistryString(HKEY key, const wchar_t* valueName, const wchar_t* value)
    {
        const DWORD bytes = static_cast<DWORD>((wcslen(value) + 1) * sizeof(wchar_t));
        return HRESULT_FROM_WIN32(RegSetValueExW(key, valueName, 0, REG_SZ,
            reinterpret_cast<const BYTE*>(value), bytes));
    }

    HRESULT GetClassKeyPath(wchar_t* keyPath, size_t keyPathLength)
    {
        wchar_t clsid[40] = {};
        if (!StringFromGUID2(CLSID_KeyKeyTextService, clsid, ARRAYSIZE(clsid)) ||
            FAILED(StringCchPrintfW(keyPath, keyPathLength, L"CLSID\\%s", clsid)))
            return E_FAIL;
        return S_OK;
    }

    HRESULT RegisterComClass()
    {
        wchar_t keyPath[80] = {};
        wchar_t modulePath[MAX_PATH] = {};
        if (FAILED(GetClassKeyPath(keyPath, ARRAYSIZE(keyPath))))
            return E_FAIL;
        const DWORD length = GetModuleFileNameW(g_moduleInstance, modulePath, ARRAYSIZE(modulePath));
        if (!length)
            return HRESULT_FROM_WIN32(GetLastError());
        if (length >= ARRAYSIZE(modulePath))
            return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);

        HKEY classKey = nullptr;
        LONG status = RegCreateKeyExW(HKEY_CLASSES_ROOT, keyPath, 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &classKey, nullptr);
        if (status != ERROR_SUCCESS)
            return HRESULT_FROM_WIN32(status);

        HRESULT hr = SetRegistryString(classKey, nullptr, kServiceDescription);
        HKEY serverKey = nullptr;
        if (SUCCEEDED(hr)) {
            status = RegCreateKeyExW(classKey, L"InprocServer32", 0, nullptr,
                REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &serverKey, nullptr);
            if (status == ERROR_SUCCESS) {
                hr = SetRegistryString(serverKey, nullptr, modulePath);
                if (SUCCEEDED(hr))
                    hr = SetRegistryString(serverKey, L"ThreadingModel", kThreadingModel);
                RegCloseKey(serverKey);
            }
            else {
                hr = HRESULT_FROM_WIN32(status);
            }
        }
        RegCloseKey(classKey);
        return hr;
    }

    HRESULT RegisterProfile()
    {
        ITfInputProcessorProfiles* profiles = nullptr;
        HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr,
            CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfiles,
            reinterpret_cast<void**>(&profiles));
        if (FAILED(hr))
            return hr;

        hr = profiles->Register(CLSID_KeyKeyTextService);
        if (SUCCEEDED(hr)) {
            wchar_t modulePath[MAX_PATH] = {};
            const DWORD length = GetModuleFileNameW(g_moduleInstance, modulePath, ARRAYSIZE(modulePath));
            if (!length) {
                hr = HRESULT_FROM_WIN32(GetLastError());
            }
            else if (length >= ARRAYSIZE(modulePath)) {
                hr = HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
            }
            else {
#if defined(OPENTPM_STANDARD_INSTALL)
                const unsigned methods = KeyKeyTSF::InstallLayout::InstalledMethods(g_moduleInstance);
                const unsigned defaults = KeyKeyTSF::InstallLayout::InitialMethods(g_moduleInstance);
                const int icons[] = { IDI_EASY_INPUT_PROFILE, IDI_CNS_CANGJIE_PROFILE, IDI_GENERIC_INPUT_PROFILE };
                for (unsigned index = 0; index < 3 && SUCCEEDED(hr); ++index) {
                    if (!(methods & (1u << index))) continue;
                    const wchar_t* description = KeyKeyTSF::InputMethodProfileDescription(
                        static_cast<KeyKeyTSF::InputMethod>(index));
                    hr = profiles->AddLanguageProfile(CLSID_KeyKeyTextService, kTraditionalChinese,
                        KeyKeyTSF::kInputMethodProfiles[index], description,
                        static_cast<ULONG>(wcslen(description)), modulePath,
                        static_cast<ULONG>(wcslen(modulePath)), static_cast<ULONG>(-icons[index]));
                    if (SUCCEEDED(hr)) hr = profiles->EnableLanguageProfileByDefault(
                        CLSID_KeyKeyTextService, kTraditionalChinese, KeyKeyTSF::kInputMethodProfiles[index],
                        index != static_cast<unsigned>(KeyKeyTSF::InputMethod::Generic) &&
                        (defaults & (1u << index)) ? TRUE : FALSE);
                }
#else
                const wchar_t* description = KeyKeyTSF::InputMethodProfileDescription(
                    KeyKeyTSF::InputMethod::Easy);
                hr = profiles->AddLanguageProfile(CLSID_KeyKeyTextService,
                    kTraditionalChinese, GUID_KeyKeyTraditionalChineseProfile,
                    description, static_cast<ULONG>(wcslen(description)),
                    modulePath, static_cast<ULONG>(wcslen(modulePath)), 0);
#endif
            }
        }
        profiles->Release();
        return hr;
    }

    struct RegistrationMembership
    {
        bool service = false;
        bool profile = false;
        bool categories[ARRAYSIZE(kKeyboardCategories)] = {};
    };

    HRESULT ReadRegistrationMembership(bool* serviceExists, bool* profileExists,
        bool* categories)
    {
        ITfInputProcessorProfiles* profiles = nullptr;
        HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr,
            CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfiles, reinterpret_cast<void**>(&profiles));
        if (FAILED(hr))
            return hr;
        IEnumGUID* services = nullptr;
        hr = profiles->EnumInputProcessorInfo(&services);
        if (SUCCEEDED(hr)) {
            GUID service = {};
            ULONG fetched = 0;
            while ((hr = services->Next(1, &service, &fetched)) == S_OK && fetched == 1) {
                if (service == CLSID_KeyKeyTextService)
                    *serviceExists = true;
            }
            services->Release();
        }
        if (SUCCEEDED(hr)) {
            IEnumTfLanguageProfiles* languages = nullptr;
            hr = profiles->EnumLanguageProfiles(kTraditionalChinese, &languages);
            if (SUCCEEDED(hr)) {
                TF_LANGUAGEPROFILE profile = {};
                ULONG fetched = 0;
                while ((hr = languages->Next(1, &profile, &fetched)) == S_OK && fetched == 1) {
                    if (profile.clsid == CLSID_KeyKeyTextService &&
                        profile.guidProfile == GUID_KeyKeyTraditionalChineseProfile)
                        *profileExists = true;
                }
                languages->Release();
            }
        }
        profiles->Release();
        if (FAILED(hr))
            return hr;
        ITfCategoryMgr* manager = nullptr;
        hr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
            IID_ITfCategoryMgr, reinterpret_cast<void**>(&manager));
        if (FAILED(hr))
            return hr;
        IEnumGUID* enumeration = nullptr;
        hr = manager->EnumCategoriesInItem(CLSID_KeyKeyTextService, &enumeration);
        if (SUCCEEDED(hr)) {
            GUID category = {};
            ULONG fetched = 0;
            while ((hr = enumeration->Next(1, &category, &fetched)) == S_OK && fetched == 1) {
                for (size_t index = 0; index < ARRAYSIZE(kKeyboardCategories); ++index) {
                    if (category == kKeyboardCategories[index])
                        categories[index] = true;
                }
            }
            enumeration->Release();
        }
        manager->Release();
        return hr;
    }

    HRESULT UpdateKeyboardCategories(bool add, const bool* existing = nullptr, bool* attempted = nullptr)
    {
        ITfCategoryMgr* categoryManager = nullptr;
        HRESULT hr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
            IID_ITfCategoryMgr, reinterpret_cast<void**>(&categoryManager));
        if (FAILED(hr))
            return hr;
        HRESULT result = S_OK;
        for (size_t index = 0; index < ARRAYSIZE(kKeyboardCategories); ++index) {
            if (add && existing && existing[index])
                continue;
            if (add && attempted)
                attempted[index] = true; // A failing API may still have written part of its state.
            const GUID& category = kKeyboardCategories[index];
            hr = add
                ? categoryManager->RegisterCategory(CLSID_KeyKeyTextService,
                    category, CLSID_KeyKeyTextService)
                : categoryManager->UnregisterCategory(CLSID_KeyKeyTextService,
                    category, CLSID_KeyKeyTextService);
            KeepFirstFailure(hr, &result);
            if (add && FAILED(hr))
                break;
        }
        categoryManager->Release();
        return result;
    }

    HRESULT RemoveProfile(bool languageOnly = false)
    {
        ITfInputProcessorProfiles* profiles = nullptr;
        HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr,
            CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfiles,
            reinterpret_cast<void**>(&profiles));
        if (SUCCEEDED(hr)) {
            hr = languageOnly ? profiles->RemoveLanguageProfile(CLSID_KeyKeyTextService,
                kTraditionalChinese, GUID_KeyKeyTraditionalChineseProfile)
                : profiles->Unregister(CLSID_KeyKeyTextService);
            profiles->Release();
        }
        return hr;
    }

    HRESULT RollbackRegistration(const std::vector<RegistrationSnapshot>& snapshots,
        const RegistrationMembership& original, bool serviceExisted, bool profileExisted,
        bool profileAttempted, const bool* categoriesAttempted)
    {
        HRESULT result = S_OK;
        if (std::any_of(categoriesAttempted, categoriesAttempted + ARRAYSIZE(kKeyboardCategories),
            [](bool attempted) { return attempted; })) {
            ITfCategoryMgr* manager = nullptr;
            HRESULT hr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                IID_ITfCategoryMgr, reinterpret_cast<void**>(&manager));
            KeepFirstFailure(hr, &result);
            if (SUCCEEDED(hr)) {
                for (size_t index = ARRAYSIZE(kKeyboardCategories); index-- > 0; ) {
                    if (categoriesAttempted[index])
                        KeepFirstFailure(manager->UnregisterCategory(CLSID_KeyKeyTextService,
                            kKeyboardCategories[index], CLSID_KeyKeyTextService), &result);
                }
                manager->Release();
            }
        }
        if (profileAttempted && !profileExisted) {
            // Unregister removes every language profile: never use it for an existing TIP.
            KeepFirstFailure(RemoveProfile(serviceExisted), &result);
        }
        try {
            KeepFirstFailure(RestoreRegistration(snapshots), &result);
            RegistrationMembership verified;
            const HRESULT hr = ReadRegistrationMembership(&verified.service,
                &verified.profile, verified.categories);
            KeepFirstFailure(hr, &result);
            if (SUCCEEDED(hr) && (original.service != verified.service ||
                original.profile != verified.profile ||
                !std::equal(std::begin(original.categories), std::end(original.categories),
                    std::begin(verified.categories))))
                KeepFirstFailure(kRegistrationRollbackFailed, &result);
        }
        catch (const std::bad_alloc&) {
            KeepFirstFailure(E_OUTOFMEMORY, &result);
        }
        return result;
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_moduleInstance = module;
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}

extern "C" STDAPI DllCanUnloadNow()
{
    return g_moduleReferenceCount == 0 ? S_OK : S_FALSE;
}

HRESULT RegisterKeyKeyTextService()
{
    const HRESULT initialization = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool shouldUninitialize = SUCCEEDED(initialization);
    if (FAILED(initialization) && initialization != RPC_E_CHANGED_MODE)
        return initialization;

    std::vector<RegistrationSnapshot> snapshots;
    bool serviceExisted = false, profileExisted = false, profileAttempted = false;
    RegistrationMembership original;
    bool categoriesAttempted[ARRAYSIZE(kKeyboardCategories)] = {};
    bool mutationAttempted = false;
    HRESULT hr = S_OK;
    try {
        hr = CaptureRegistration(&snapshots);
        if (SUCCEEDED(hr))
            hr = ReadRegistrationMembership(&original.service, &original.profile, original.categories);
        serviceExisted = original.service;
        profileExisted = original.profile;
        // A partial/disabled registration may not be returned by TSF enumeration.
        wchar_t profileGuid[40] = {};
        StringFromGUID2(GUID_KeyKeyTraditionalChineseProfile, profileGuid, ARRAYSIZE(profileGuid));
        for (size_t index : { size_t(2), size_t(3) }) {
            if (index < snapshots.size() && snapshots[index].tree.exists) {
                serviceExisted = true;
                if (RegistrationContainsProfile(snapshots[index].tree, profileGuid))
                    profileExisted = true;
            }
        }
        if (SUCCEEDED(hr)) {
            mutationAttempted = true;
            hr = RegisterComClass();
        }
        if (SUCCEEDED(hr)) {
            profileAttempted = true;
            hr = RegisterProfile();
        }
        if (SUCCEEDED(hr))
            hr = UpdateKeyboardCategories(true, original.categories, categoriesAttempted);
    }
    catch (const std::bad_alloc&) {
        hr = E_OUTOFMEMORY;
    }
    if (FAILED(hr) && mutationAttempted) {
        const HRESULT rollback = RollbackRegistration(snapshots, original, serviceExisted,
            profileExisted, profileAttempted, categoriesAttempted);
        if (FAILED(rollback)) {
            wchar_t message[160] = {};
            StringCchPrintfW(message, ARRAYSIZE(message),
                L"OpenTPM: registration failed (0x%08lX); rollback incomplete (0x%08lX).\n", hr, rollback);
            OutputDebugStringW(message);
            hr = kRegistrationRollbackFailed;
        }
    }
    if (shouldUninitialize)
        CoUninitialize();
    return hr;
}

HRESULT UnregisterKeyKeyTextService()
{
    const HRESULT initialization = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool shouldUninitialize = SUCCEEDED(initialization);
    HRESULT result = S_OK;
    if (SUCCEEDED(initialization) || initialization == RPC_E_CHANGED_MODE) {
        KeepFirstFailure(UpdateKeyboardCategories(false), &result);
        KeepFirstFailure(RemoveProfile(), &result);
    }
    else
        result = initialization;
    if (shouldUninitialize)
        CoUninitialize();

    wchar_t keyPath[80] = {};
    if (FAILED(GetClassKeyPath(keyPath, ARRAYSIZE(keyPath))))
        return E_FAIL;
    const LONG status = RegDeleteTreeW(HKEY_CLASSES_ROOT, keyPath);
    if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND && status != ERROR_PATH_NOT_FOUND)
        KeepFirstFailure(HRESULT_FROM_WIN32(status), &result);
    return result;
}

extern "C" STDAPI DllRegisterServer()
{
    return RegisterKeyKeyTextService();
}

extern "C" STDAPI DllUnregisterServer()
{
    return UnregisterKeyKeyTextService();
}
