// SPIKE (throwaway, never merged): logs every ICredentialProviderFilter call.
// HKLM\SOFTWARE\StickIn\SpikeHide: 1 = hide all but StickIn, 2 = hide all but StickIn and the password provider.
#include <initguid.h>
#include <windows.h>
#include <unknwn.h>
#include <credentialprovider.h>
#include <shlwapi.h>
#include <new>
#include "Trace.h"

EXTERN_C const GUID CLSID_StickIn;
DEFINE_GUID(CLSID_SpikeFilter, 0x9ac994a0, 0xdddf, 0x495a, 0xba, 0x14, 0xb3, 0x5a, 0x5c, 0xd1, 0x91, 0x9c);
DEFINE_GUID(CLSID_PwdProv, 0x60b78e88, 0xead8, 0x445c, 0x9c, 0xfd, 0x0b, 0x87, 0xf7, 0x4e, 0xa6, 0xcd);

DWORD SpikeHideValue()
{
    DWORD v = 0, cb = sizeof(v);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\StickIn", L"SpikeHide", RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY,
                     nullptr, &v, &cb) != ERROR_SUCCESS) v = 0;
    return v;
}

static bool InAllowList(const WCHAR* clsid)
{
    WCHAR list[1024] = {};
    DWORD cb = sizeof(list) - sizeof(WCHAR);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\StickIn", L"SpikeAllow", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
                     nullptr, list, &cb) != ERROR_SUCCESS) return false;
    return StrStrIW(list, clsid) != nullptr;
}

class CSpikeFilter : public ICredentialProviderFilter
{
public:
    CSpikeFilter() : _cRef(1) {}
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv)
    {
        static const QITAB qit[] = { QITABENT(CSpikeFilter, ICredentialProviderFilter), { 0 } };
        return QISearch(this, qit, riid, ppv);
    }
    IFACEMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&_cRef); }
    IFACEMETHODIMP_(ULONG) Release() { long c = InterlockedDecrement(&_cRef); if (!c) delete this; return c; }

    IFACEMETHODIMP Filter(CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus, DWORD dwFlags, GUID* rgclsidProviders,
                          BOOL* rgbAllow, DWORD cProviders)
    {
        DWORD hide = SpikeHideValue();
        Trace(L"F Filter cpus=%d flags=0x%lx count=%lu SpikeHide=%lu", (int)cpus, dwFlags, cProviders, hide);
        for (DWORD i = 0; i < cProviders; i++)
        {
            WCHAR sz[64];
            StringFromGUID2(rgclsidProviders[i], sz, ARRAYSIZE(sz));
            BOOL allow = TRUE;
            if (hide != 0 && !IsEqualGUID(rgclsidProviders[i], CLSID_StickIn))
            {
                allow = ((hide == 2 && IsEqualGUID(rgclsidProviders[i], CLSID_PwdProv)) || InAllowList(sz)) ? TRUE : FALSE;
            }
            Trace(L"F   %s in=%d out=%d", sz, rgbAllow[i], allow);
            rgbAllow[i] = allow;
        }
        return S_OK;
    }
    IFACEMETHODIMP UpdateRemoteCredential(const CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION*,
                                          CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION*)
    {
        Trace(L"F UpdateRemoteCredential");
        return E_NOTIMPL;
    }
private:
    ~CSpikeFilter() {}
    long _cRef;
};

HRESULT SpikeFilter_CreateInstance(REFIID riid, void** ppv)
{
    *ppv = nullptr;
    CSpikeFilter* p = new(std::nothrow) CSpikeFilter();
    if (!p) return E_OUTOFMEMORY;
    Trace(L"F created");
    HRESULT hr = p->QueryInterface(riid, ppv);
    p->Release();
    return hr;
}
