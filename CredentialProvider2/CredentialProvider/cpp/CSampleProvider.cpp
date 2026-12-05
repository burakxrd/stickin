//
// THIS CODE AND INFORMATION IS PROVIDED "AS IS" WITHOUT WARRANTY OF
// ANY KIND, EITHER EXPRESSED OR IMPLIED, INCLUDING BUT NOT LIMITED TO
// THE IMPLIED WARRANTIES OF MERCHANTABILITY AND/OR FITNESS FOR A
// PARTICULAR PURPOSE.
//
// Copyright (c) Microsoft Corporation. All rights reserved.
//
//

#include <initguid.h>
#include "CSampleProvider.h"
#include "CSampleCredential.h"
#include "guid.h"
#include <string>
#include "USBAuthHelper.h" 

bool IsTargetUser(LPCWSTR pszCurrentUsername)
{
    /*HKEY hKey;
    WCHAR szTargetUser[256] = { 0 };
    DWORD dwSize = sizeof(szTargetUser);
    bool bResult = false;

    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, L"SOFTWARE\\USBLogin", 0, KEY_READ, &hKey) == ERROR_SUCCESS)
    {
        if (RegQueryValueEx(hKey, L"TargetUser", NULL, NULL, (LPBYTE)szTargetUser, &dwSize) == ERROR_SUCCESS)
        {
            if (_wcsicmp(szTargetUser, pszCurrentUsername) == 0)
            {
                bResult = true;
            }
        }
        RegCloseKey(hKey);
    }*/
    return true;
}

CSampleProvider::CSampleProvider() :
    _cRef(1),
    _pCredential(nullptr),
    _pCredProviderUserArray(nullptr),
    _pCredProvEvents(nullptr),
    _hThread(NULL),
    _hEventStop(NULL),
    _fRecreateEnumeratedCredentials(false), 
    _cpus(CPUS_LOGON),                      
    _upAdviseContext(0)                    
{
    DllAddRef();
}

CSampleProvider::~CSampleProvider()
{
    if (_pCredential != nullptr)
    {
        _pCredential->Release();
        _pCredential = nullptr;
    }
    if (_pCredProviderUserArray != nullptr)
    {
        _pCredProviderUserArray->Release();
        _pCredProviderUserArray = nullptr;
    }

    if (_hThread != NULL)
    {
        SetEvent(_hEventStop);
        WaitForSingleObject(_hThread, 1000);
        CloseHandle(_hThread);
        CloseHandle(_hEventStop);
    }

    if (_pCredProvEvents != nullptr)
    {
        _pCredProvEvents->Release();
        _pCredProvEvents = nullptr;
    }

    DllRelease();
}

HRESULT CSampleProvider::SetUsageScenario(
    CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus,
    DWORD /*dwFlags*/)
{
    HRESULT hr;
    switch (cpus)
    {
    case CPUS_LOGON:
    case CPUS_UNLOCK_WORKSTATION:
        _cpus = cpus;
        _fRecreateEnumeratedCredentials = true;
        hr = S_OK;
        break;

    case CPUS_CHANGE_PASSWORD:
    case CPUS_CREDUI:
        hr = E_NOTIMPL;
        break;

    default:
        hr = E_INVALIDARG;
        break;
    }
    return hr;
}

HRESULT CSampleProvider::SetSerialization(_In_ CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION const* /*pcpcs*/)
{
    return E_NOTIMPL;
}

HRESULT CSampleProvider::Advise(
    _In_ ICredentialProviderEvents* pcpe,
    _In_ UINT_PTR upAdviseContext)
{
    if (_pCredProvEvents)
    {
        _pCredProvEvents->Release();
    }

    _pCredProvEvents = pcpe;
    _pCredProvEvents->AddRef();
    _upAdviseContext = upAdviseContext;

    _hEventStop = CreateEvent(NULL, TRUE, FALSE, NULL);
    _hThread = CreateThread(NULL, 0, _ThreadProc, this, 0, NULL);

    return S_OK;
}

HRESULT CSampleProvider::UnAdvise()
{
    if (_hThread != NULL)
    {
        SetEvent(_hEventStop);
        WaitForSingleObject(_hThread, 2000);
        CloseHandle(_hThread);
        CloseHandle(_hEventStop);
        _hThread = NULL;
        _hEventStop = NULL;
    }

    if (_pCredProvEvents)
    {
        _pCredProvEvents->Release();
        _pCredProvEvents = nullptr;
    }
    return S_OK;
}

DWORD WINAPI CSampleProvider::_ThreadProc(LPVOID lpParameter)
{
    CSampleProvider* pProvider = static_cast<CSampleProvider*>(lpParameter);
    if (pProvider) pProvider->_WorkerThread();
    return 0;
}

void CSampleProvider::_WorkerThread()
{
    bool bWasPresent = IsUsbAuthDevicePresent();

    while (WaitForSingleObject(_hEventStop, 500) == WAIT_TIMEOUT)
    {
        bool bIsPresent = IsUsbAuthDevicePresent();

        if (bIsPresent != bWasPresent)
        {
            bWasPresent = bIsPresent;
            if (_pCredProvEvents)
            {
                _pCredProvEvents->CredentialsChanged(_upAdviseContext);
            }
        }
    }
}

HRESULT CSampleProvider::GetFieldDescriptorCount(_Out_ DWORD* pdwCount)
{
    *pdwCount = SFI_NUM_FIELDS;
    return S_OK;
}

HRESULT CSampleProvider::GetFieldDescriptorAt(
    DWORD dwIndex,
    _Outptr_result_nullonfailure_ CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR** ppcpfd)
{
    HRESULT hr;
    *ppcpfd = nullptr;

    if ((dwIndex < SFI_NUM_FIELDS) && ppcpfd)
    {
        hr = FieldDescriptorCoAllocCopy(s_rgCredProvFieldDescriptors[dwIndex], ppcpfd);
    }
    else
    {
        hr = E_INVALIDARG;
    }
    return hr;
}

HRESULT CSampleProvider::GetCredentialCount(
    _Out_ DWORD* pdwCount,
    _Out_ DWORD* pdwDefault,
    _Out_ BOOL* pbAutoLogonWithDefault)
{
    *pdwCount = 0;
    *pdwDefault = CREDENTIAL_PROVIDER_NO_DEFAULT;
    *pbAutoLogonWithDefault = FALSE;

    if (_fRecreateEnumeratedCredentials)
    {
        _fRecreateEnumeratedCredentials = false;
        _ReleaseEnumeratedCredentials();
        _CreateEnumeratedCredentials();
    }

    if (_pCredential != nullptr)
    {
        *pdwCount = 1;
        *pdwDefault = 0;

        if (IsUsbAuthDevicePresent())
        {
            *pbAutoLogonWithDefault = TRUE;
        }
    }
    return S_OK;
}

HRESULT CSampleProvider::GetCredentialAt(
    DWORD dwIndex,
    _Outptr_result_nullonfailure_ ICredentialProviderCredential** ppcpc)
{
    HRESULT hr = E_INVALIDARG;
    *ppcpc = nullptr;

    if ((dwIndex == 0) && ppcpc)
    {
        hr = _pCredential->QueryInterface(IID_PPV_ARGS(ppcpc));
    }
    return hr;
}

HRESULT CSampleProvider::SetUserArray(_In_ ICredentialProviderUserArray* users)
{
    if (_pCredProviderUserArray)
    {
        _pCredProviderUserArray->Release();
    }
    _pCredProviderUserArray = users;
    _pCredProviderUserArray->AddRef();
    return S_OK;
}

void CSampleProvider::_CreateEnumeratedCredentials()
{
    switch (_cpus)
    {
    case CPUS_LOGON:
    case CPUS_UNLOCK_WORKSTATION:
    {
        _EnumerateCredentials();
        break;
    }
    default:
        break;
    }
}

void CSampleProvider::_ReleaseEnumeratedCredentials()
{
    if (_pCredential != nullptr)
    {
        _pCredential->Release();
        _pCredential = nullptr;
    }
}

HRESULT CSampleProvider::_EnumerateEmpty()
{
    return S_OK;
}

HRESULT CSampleProvider::_EnumerateEmptyTileCredential()
{
    return S_OK;
}

HRESULT CSampleProvider::_EnumerateCredentials()
{
    HRESULT hr = S_FALSE;
    if (_pCredProviderUserArray != nullptr)
    {
        DWORD dwUserCount;
        hr = _pCredProviderUserArray->GetCount(&dwUserCount);

        if (SUCCEEDED(hr))
        {
            for (DWORD i = 0; i < dwUserCount; i++)
            {
                ICredentialProviderUser* pCredUser = nullptr;
                hr = _pCredProviderUserArray->GetAt(i, &pCredUser);

                if (SUCCEEDED(hr))
                {
                    PWSTR pszUsername = nullptr;
                    hr = pCredUser->GetStringValue(PKEY_Identity_UserName, &pszUsername);

                    if (SUCCEEDED(hr) && pszUsername)
                    {
                        if (IsTargetUser(pszUsername))
                        {
                            _pCredential = new(std::nothrow) CSampleCredential();
                            if (_pCredential != nullptr)
                            {
                                hr = _pCredential->Initialize(_cpus, s_rgCredProvFieldDescriptors, s_rgFieldStatePairs, pCredUser);
                                if (FAILED(hr))
                                {
                                    _pCredential->Release();
                                    _pCredential = nullptr;
                                }
                                else
                                {
                                    hr = S_OK;
                                }
                            }
                            else
                            {
                                hr = E_OUTOFMEMORY;
                            }

                            CoTaskMemFree(pszUsername);
                            pCredUser->Release();
                            break; 
                        }
                    }
                    CoTaskMemFree(pszUsername);
                }
                pCredUser->Release();
            }
        }
    }
    return hr;
}

// --- CSample_CreateInstance ---
HRESULT CSample_CreateInstance(_In_ REFIID riid, _Outptr_ void** ppv)
{
    HRESULT hr;
    CSampleProvider* pProvider = new(std::nothrow) CSampleProvider();
    if (pProvider)
    {
        hr = pProvider->QueryInterface(riid, ppv);
        pProvider->Release();
    }
    else
    {
        hr = E_OUTOFMEMORY;
    }
    return hr;
}