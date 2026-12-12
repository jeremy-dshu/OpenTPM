#include "TsfTextService.h"

#include <new>

class KeyKeyClassFactory final : public IClassFactory
{
public:
    KeyKeyClassFactory() : m_referenceCount(1)
    {
        InterlockedIncrement(&g_moduleReferenceCount);
    }

    STDMETHODIMP QueryInterface(REFIID iid, void** result) override
    {
        if (!result)
            return E_INVALIDARG;
        *result = nullptr;
        if (iid == IID_IUnknown || iid == IID_IClassFactory) {
            *result = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    STDMETHODIMP_(ULONG) AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&m_referenceCount));
    }

    STDMETHODIMP_(ULONG) Release() override
    {
        const LONG references = InterlockedDecrement(&m_referenceCount);
        if (!references)
            delete this;
        return static_cast<ULONG>(references);
    }

    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID iid, void** result) override
    {
        return KeyKeyTextService::CreateInstance(outer, iid, result);
    }

    STDMETHODIMP LockServer(BOOL lock) override
    {
        if (lock)
            InterlockedIncrement(&g_moduleReferenceCount);
        else
            InterlockedDecrement(&g_moduleReferenceCount);
        return S_OK;
    }

private:
    ~KeyKeyClassFactory()
    {
        InterlockedDecrement(&g_moduleReferenceCount);
    }

    LONG m_referenceCount;
};

extern "C" STDAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void** result)
{
    if (!result)
        return E_INVALIDARG;
    *result = nullptr;
    if (clsid != CLSID_KeyKeyTextService)
        return CLASS_E_CLASSNOTAVAILABLE;

    KeyKeyClassFactory* factory = new (std::nothrow) KeyKeyClassFactory();
    if (!factory)
        return E_OUTOFMEMORY;
    const HRESULT hr = factory->QueryInterface(iid, result);
    factory->Release();
    return hr;
}
