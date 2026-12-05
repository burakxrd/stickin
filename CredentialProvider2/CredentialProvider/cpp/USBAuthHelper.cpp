#include "USBAuthHelper.h"
#include <tchar.h>       // _TCHAR, _tcslen
#include <strsafe.h>     // StringCchPrintf
#include <Shlwapi.h>     // PathCombine, PathFileExists
#include <Wincrypt.h>    // DPAPI (CryptUnprotectData)
#include <combaseapi.h>  // CoTaskMemAlloc
#include <winioctl.h>    // GetDriveType

#pragma comment(lib, "Shlwapi.lib")
#pragma comment(lib, "Crypt32.lib")


static bool IsRemovableDrive(const TCHAR* pszDrive)
{
    UINT uDriveType = GetDriveType(pszDrive);
    return (uDriveType == DRIVE_REMOVABLE);
}


static bool FindAuthKeyFile(_Out_writes_(cchKeyPath) TCHAR* pszFoundKeyPath, DWORD cchKeyPath)
{
    TCHAR szDriveStrings[MAX_PATH * 4];
    TCHAR* pDrive = szDriveStrings;

    if (GetLogicalDriveStrings(ARRAYSIZE(szDriveStrings) - 1, szDriveStrings) == 0)
    {
        return false; 
    }

    while (*pDrive)
    {
        if (IsRemovableDrive(pDrive))
        {
            if (PathCombine(pszFoundKeyPath, pDrive, AUTH_KEY_FILENAME))
            {
                if (PathFileExists(pszFoundKeyPath))
                {
                    return true;
                }
            }
        }
        pDrive += _tcslen(pDrive) + 1;
    }

    return false;
}


bool IsUsbAuthDevicePresent()
{
    TCHAR szKeyFilePath[MAX_PATH];
    return FindAuthKeyFile(szKeyFilePath, ARRAYSIZE(szKeyFilePath));
}


HRESULT ReadPasswordFromUsb(_Outptr_result_nullonfailure_ PWSTR* ppszPassword)
{
    *ppszPassword = nullptr;
    TCHAR szKeyFilePath[MAX_PATH];

    if (!FindAuthKeyFile(szKeyFilePath, ARRAYSIZE(szKeyFilePath)))
    {
        return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    }
    HANDLE hFile = CreateFile(
        szKeyFilePath,
        GENERIC_READ,
        FILE_SHARE_READ,
        NULL,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        NULL
    );

    if (hFile == INVALID_HANDLE_VALUE)
    {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    DWORD dwFileSize = GetFileSize(hFile, NULL);
    if (dwFileSize == 0 || dwFileSize == INVALID_FILE_SIZE)
    {
        CloseHandle(hFile);
        return E_FAIL;
    }

    BYTE* pEncryptedBlob = (BYTE*)HeapAlloc(GetProcessHeap(), 0, dwFileSize);
    if (!pEncryptedBlob)
    {
        CloseHandle(hFile);
        return E_OUTOFMEMORY;
    }

    DWORD dwBytesRead = 0;
    if (!ReadFile(hFile, pEncryptedBlob, dwFileSize, &dwBytesRead, NULL) || dwBytesRead != dwFileSize)
    {
        CloseHandle(hFile);
        HeapFree(GetProcessHeap(), 0, pEncryptedBlob);
        return E_FAIL;
    }

    CloseHandle(hFile);

    DATA_BLOB dataIn;
    DATA_BLOB dataOut;

    dataIn.pbData = pEncryptedBlob;
    dataIn.cbData = dwFileSize;


    if (CryptUnprotectData(
        &dataIn,
        NULL,       
        NULL,       
        NULL,      
        NULL,     
        0,        
        &dataOut    
    ))
    {
        

        size_t cchPassword = (dataOut.cbData / sizeof(WCHAR));
        PWSTR pszDecryptedPassword = (PWSTR)dataOut.pbData;

        *ppszPassword = (PWSTR)CoTaskMemAlloc(dataOut.cbData);
        if (*ppszPassword)
        {
            StringCchCopyW(*ppszPassword, cchPassword, pszDecryptedPassword);

            SecureZeroMemory(dataOut.pbData, dataOut.cbData);
            LocalFree(dataOut.pbData); 
            HeapFree(GetProcessHeap(), 0, pEncryptedBlob);
            return S_OK;
        }
        else
        {
            SecureZeroMemory(dataOut.pbData, dataOut.cbData);
            LocalFree(dataOut.pbData);
            HeapFree(GetProcessHeap(), 0, pEncryptedBlob);
            return E_OUTOFMEMORY;
        }
    }
    else
    {
        HeapFree(GetProcessHeap(), 0, pEncryptedBlob);
        return HRESULT_FROM_WIN32(GetLastError());
    }
}