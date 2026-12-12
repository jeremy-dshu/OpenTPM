// Exercise the production registration call with a fake TSF manager only.
// Registry mutations are blocked; the installed OpenTPM is never registered.
#include "TsfTextService.h"
#include "CinInputMethod.h"
#include <strsafe.h>
#include <cstdio>
#include <string>

const CLSID CLSID_KeyKeyTextService =
{ 0x6fecf2a5, 0x8d2d, 0x41c1, { 0x9a, 0xb4, 0xf6, 0xa4, 0x6d, 0xee, 0x54, 0xd7 } };
const GUID GUID_KeyKeyTraditionalChineseProfile =
{ 0xf0cb6b4b, 0xf0b7, 0x4b49, { 0xa4, 0x4c, 0x6d, 0xe1, 0xc4, 0x1f, 0xe2, 0x8e } };

namespace
{
    unsigned cases = 0, failures = 0, registryWrites = 0;
    void Check(bool passed, const char* name)
    {
        ++cases;
        if (!passed) ++failures;
        std::printf("case=%s passed=%d\n", name, passed);
    }
    class RecordingProfiles final : public ITfInputProcessorProfiles
    {
    public:
        ULONG references = 1;
        unsigned registrations = 0, additions = 0;
        HRESULT registerResult = S_OK, addResult = S_OK;
        CLSID registeredClsid = {}, addedClsid = {};
        GUID profile = {};
        LANGID language = 0;
        ULONG descriptionLength = 0, iconPathLength = 0, iconIndex = 0;
        std::wstring description, iconPath;
        STDMETHODIMP QueryInterface(REFIID iid, void** result) override
        {
            if (!result) return E_INVALIDARG;
            *result = nullptr;
            if (iid != IID_IUnknown && iid != IID_ITfInputProcessorProfiles) return E_NOINTERFACE;
            *result = static_cast<ITfInputProcessorProfiles*>(this);
            AddRef();
            return S_OK;
        }
        STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
        STDMETHODIMP_(ULONG) Release() override { return --references; }
        STDMETHODIMP Register(REFCLSID clsid) override
        { ++registrations; registeredClsid = clsid; return registerResult; }
        STDMETHODIMP AddLanguageProfile(REFCLSID clsid, LANGID lang, REFGUID guid,
            const WCHAR* text, ULONG length, const WCHAR* path, ULONG pathLength, ULONG index) override
        {
            ++additions; addedClsid = clsid; language = lang; profile = guid;
            descriptionLength = length; iconPathLength = pathLength; iconIndex = index;
            description.assign(text, length); iconPath.assign(path, pathLength);
            return addResult;
        }
        STDMETHODIMP Unregister(REFCLSID) override { return E_NOTIMPL; }
        STDMETHODIMP RemoveLanguageProfile(REFCLSID, LANGID, REFGUID) override { return E_NOTIMPL; }
        STDMETHODIMP EnumInputProcessorInfo(IEnumGUID**) override { return E_NOTIMPL; }
        STDMETHODIMP GetDefaultLanguageProfile(LANGID, REFGUID, CLSID*, GUID*) override { return E_NOTIMPL; }
        STDMETHODIMP SetDefaultLanguageProfile(LANGID, REFCLSID, REFGUID) override { return E_NOTIMPL; }
        STDMETHODIMP ActivateLanguageProfile(REFCLSID, LANGID, REFGUID) override { return E_NOTIMPL; }
        STDMETHODIMP GetActiveLanguageProfile(REFCLSID, LANGID*, GUID*) override { return E_NOTIMPL; }
        STDMETHODIMP GetLanguageProfileDescription(REFCLSID, LANGID, REFGUID, BSTR*) override { return E_NOTIMPL; }
        STDMETHODIMP GetCurrentLanguage(LANGID*) override { return E_NOTIMPL; }
        STDMETHODIMP ChangeCurrentLanguage(LANGID) override { return E_NOTIMPL; }
        STDMETHODIMP GetLanguageList(LANGID**, ULONG*) override { return E_NOTIMPL; }
        STDMETHODIMP EnumLanguageProfiles(LANGID, IEnumTfLanguageProfiles**) override { return E_NOTIMPL; }
        STDMETHODIMP EnableLanguageProfile(REFCLSID, LANGID, REFGUID, BOOL) override { return E_NOTIMPL; }
        STDMETHODIMP IsEnabledLanguageProfile(REFCLSID, LANGID, REFGUID, BOOL*) override { return E_NOTIMPL; }
        STDMETHODIMP EnableLanguageProfileByDefault(REFCLSID, LANGID, REFGUID, BOOL) override { return E_NOTIMPL; }
        STDMETHODIMP SubstituteKeyboardLayout(REFCLSID, LANGID, REFGUID, HKL) override { return E_NOTIMPL; }
    } recordingProfiles;

    HRESULT TestCoCreateInstance(REFCLSID clsid, LPUNKNOWN outer, DWORD context, REFIID iid, LPVOID* result)
    {
        if (!result) return E_INVALIDARG;
        *result = nullptr;
        if (clsid != CLSID_TF_InputProcessorProfiles || outer || context != CLSCTX_INPROC_SERVER ||
            iid != IID_ITfInputProcessorProfiles) return E_NOINTERFACE;
        return recordingProfiles.QueryInterface(iid, result);
    }
    template<class... Arguments> LSTATUS RefuseRegistryMutation(Arguments...)
    { ++registryWrites; return ERROR_ACCESS_DENIED; }
}

#define CoCreateInstance TestCoCreateInstance
#define RegCreateKeyExW RefuseRegistryMutation
#define RegSetValueExW RefuseRegistryMutation
#define RegDeleteTreeW RefuseRegistryMutation
#include "DllMain.cpp"
#undef CoCreateInstance
#undef RegCreateKeyExW
#undef RegSetValueExW
#undef RegDeleteTreeW

int wmain()
{
    using namespace KeyKeyTSF;
    Check(std::wstring(InputMethodProfileDescription(InputMethod::Easy)) == L"OpenTPM輕鬆詞庫",
        "easy_profile_name_matches_requested_text");
    Check(std::wstring(InputMethodProfileDescription(InputMethod::Cangjie)) == L"OpenTPM全字庫倉頡",
        "cangjie_profile_name_matches_requested_text");
    Check(std::wstring(InputMethodProfileDescription(InputMethod::Generic)) == L"OpenTPM通用輸入",
        "generic_profile_name_matches_requested_text");
    Check(!InputMethodProfileDescription(static_cast<InputMethod>(3)), "invalid_method_has_no_profile_name");
    Check(std::wstring(kServiceDescription) == L"OpenTPM", "shared_com_platform_name_is_not_a_method_name");
    g_moduleInstance = GetModuleHandleW(nullptr);
    Check(RegisterProfile() == S_OK, "production_profile_registration_succeeds_with_fake_manager");
    Check(recordingProfiles.description == L"OpenTPM輕鬆詞庫", "actual_registered_profile_uses_easy_name_not_platform_name");
    Check(recordingProfiles.descriptionLength == 11 && recordingProfiles.description.find(L'\0') == std::wstring::npos,
        "registered_description_length_includes_all_chinese_characters_not_terminator");
    Check(recordingProfiles.registeredClsid == CLSID_KeyKeyTextService && recordingProfiles.addedClsid == CLSID_KeyKeyTextService &&
        recordingProfiles.profile == GUID_KeyKeyTraditionalChineseProfile && recordingProfiles.language == 0x0404,
        "existing_service_profile_and_language_identity_preserved");
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(g_moduleInstance, path, ARRAYSIZE(path));
    Check(recordingProfiles.iconPath == path && recordingProfiles.iconPathLength == wcslen(path) && recordingProfiles.iconIndex == 0,
        "branding_icon_path_index_and_length_unchanged");
    Check(recordingProfiles.registrations == 1 && recordingProfiles.additions == 1 && recordingProfiles.references == 1,
        "only_existing_profile_registered_and_com_reference_balanced");
    Check(registryWrites == 0, "no_real_registry_mutation_during_isolated_test");
    std::printf("cases=%u failures=%u\n", cases, failures);
    return failures ? 1 : 0;
}
