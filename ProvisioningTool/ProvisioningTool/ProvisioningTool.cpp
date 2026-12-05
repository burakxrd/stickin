#include <windows.h>
#include <tchar.h>
#include <stdio.h>      
#include <conio.h>      
#include <strsafe.h>    
#include <Shlwapi.h>    
#include <Wincrypt.h>   
#include <winioctl.h>
#include <vector>

#pragma comment(lib, "Shlwapi.lib")
#pragma comment(lib, "Crypt32.lib")

#define AUTH_KEY_FILENAME L"winlogin.key"

struct UsbDriveInfo {
    TCHAR Letter;
    TCHAR Path[4];
};

bool SelectRemovableDrive(TCHAR* pszSelectedDrivePath)
{
    TCHAR szDriveStrings[MAX_PATH * 4];
    std::vector<UsbDriveInfo> drives;

    if (GetLogicalDriveStrings(ARRAYSIZE(szDriveStrings) - 1, szDriveStrings) == 0)
    {
        _tprintf(L"ERROR: Could not list drives.\n");
        return false;
    }

    TCHAR* pDrive = szDriveStrings;
    while (*pDrive)
    {
        if (GetDriveType(pDrive) == DRIVE_REMOVABLE)
        {
            UsbDriveInfo info;
            info.Letter = pDrive[0];
            StringCchCopy(info.Path, 4, pDrive);
            drives.push_back(info);
        }
        pDrive += _tcslen(pDrive) + 1;
    }

    if (drives.empty())
    {
        _tprintf(L"ERROR: No removable USB drive found. Please insert a USB drive and try again.\n");
        return false;
    }

    _tprintf(L"\nFound USB Drives:\n");
    _tprintf(L"----------------------\n");
    for (size_t i = 0; i < drives.size(); ++i)
    {
        _tprintf(L" [%d] Drive %s\n", (int)i + 1, drives[i].Path);
    }
    _tprintf(L"----------------------\n");

    int selection = 0;
    while (true)
    {
        _tprintf(L"\nEnter the number of the drive you want to use: ");

        if (wscanf_s(L"%d", &selection) == 1)
        {
            if (selection > 0 && selection <= (int)drives.size())
            {
                StringCchCopy(pszSelectedDrivePath, MAX_PATH, drives[selection - 1].Path);

                while ((getchar()) != '\n');
                return true;
            }
        }

        while ((getchar()) != '\n');
        _tprintf(L"Invalid selection. Please try again.\n");
    }
}

HRESULT GetPasswordSecurely(_Out_writes_(cchPassword) TCHAR* pszPassword, DWORD cchPassword)
{
    HANDLE hConsole = GetStdHandle(STD_INPUT_HANDLE);
    if (hConsole == INVALID_HANDLE_VALUE)
    {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    DWORD dwOldMode;
    if (!GetConsoleMode(hConsole, &dwOldMode))
    {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    DWORD dwNewMode = dwOldMode & ~ENABLE_ECHO_INPUT;
    if (!SetConsoleMode(hConsole, dwNewMode))
    {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    DWORD dwCharsRead = 0;
    if (!ReadConsole(hConsole, pszPassword, cchPassword - 1, &dwCharsRead, NULL))
    {
        SetConsoleMode(hConsole, dwOldMode);
        return HRESULT_FROM_WIN32(GetLastError());
    }

    if (dwCharsRead >= 2 && pszPassword[dwCharsRead - 2] == L'\r' && pszPassword[dwCharsRead - 1] == L'\n')
    {
        pszPassword[dwCharsRead - 2] = L'\0';
    }
    else
    {
        pszPassword[dwCharsRead] = L'\0';
    }

    SetConsoleMode(hConsole, dwOldMode);
    _tprintf(L"\n");
    return S_OK;
}


int _tmain(int argc, _TCHAR* argv[])
{
    TCHAR szDrivePath[MAX_PATH];
    TCHAR szPassword[MAX_PATH];
    TCHAR szPasswordConfirm[MAX_PATH];
    TCHAR szKeyFilePath[MAX_PATH];
    HANDLE hFile = INVALID_HANDLE_VALUE;
    DATA_BLOB dataIn, dataOut;

    ZeroMemory(szPassword, sizeof(szPassword));
    ZeroMemory(szPasswordConfirm, sizeof(szPasswordConfirm));

    _tprintf(L"USB Key Provisioning Tool\n");
    _tprintf(L"------------------------\n");

    _tprintf(L"Please insert the USB drive and press ENTER to search...");
    _getch();

    if (!SelectRemovableDrive(szDrivePath))
    {
        _tprintf(L"Exiting application. (Press ENTER)");
        _getch();
        return -1;
    }

    _tprintf(L"\nSelected Drive: %s\n", szDrivePath);

    while (true)
    {
        _tprintf(L"Please enter your Windows password (will not be displayed): ");
        if (FAILED(GetPasswordSecurely(szPassword, ARRAYSIZE(szPassword))))
        {
            _tprintf(L"ERROR: Failed to read password.\n");
            return -1;
        }

        _tprintf(L"Please confirm your password: ");
        if (FAILED(GetPasswordSecurely(szPasswordConfirm, ARRAYSIZE(szPasswordConfirm))))
        {
            _tprintf(L"ERROR: Failed to read confirmation password.\n");
            return -1;
        }

        if (wcscmp(szPassword, szPasswordConfirm) == 0)
        {
            if (wcslen(szPassword) > 0)
            {
                break;
            }
            else
            {
                _tprintf(L"ERROR: Password cannot be empty. Please try again.\n\n");
            }
        }
        else
        {
            _tprintf(L"ERROR: Passwords do not match! Please try again.\n\n");
            SecureZeroMemory(szPassword, sizeof(szPassword));
            SecureZeroMemory(szPasswordConfirm, sizeof(szPasswordConfirm));
        }
    }

    _tprintf(L"Password received and verified (length: %d characters).\n", (int)wcslen(szPassword));

    _tprintf(L"Encrypting password...\n");

    dataIn.pbData = (BYTE*)szPassword;
    dataIn.cbData = (wcslen(szPassword) + 1) * sizeof(TCHAR);

    if (!CryptProtectData(
        &dataIn,
        L"Credential Provider USB Key",
        NULL,
        NULL,
        NULL,
        CRYPTPROTECT_LOCAL_MACHINE,
        &dataOut
    ))
    {
        _tprintf(L"ERROR: Failed to encrypt password. Error code: %d\n", GetLastError());
        SecureZeroMemory(szPassword, sizeof(szPassword));
        SecureZeroMemory(szPasswordConfirm, sizeof(szPasswordConfirm));
        return -1;
    }

    SecureZeroMemory(szPassword, sizeof(szPassword));
    SecureZeroMemory(szPasswordConfirm, sizeof(szPasswordConfirm));

    _tprintf(L"Password successfully encrypted (Encrypted size: %d bytes).\n", dataOut.cbData);

    PathCombine(szKeyFilePath, szDrivePath, AUTH_KEY_FILENAME);
    _tprintf(L"Writing to file '%s'...\n", szKeyFilePath);

    hFile = CreateFile(
        szKeyFilePath,
        GENERIC_WRITE,
        0,
        NULL,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        NULL
    );

    if (hFile == INVALID_HANDLE_VALUE)
    {
        _tprintf(L"ERROR: Could not create key file. Error code: %d\n", GetLastError());
        LocalFree(dataOut.pbData);
        return -1;
    }

    DWORD dwBytesWritten = 0;
    if (!WriteFile(hFile, dataOut.pbData, dataOut.cbData, &dwBytesWritten, NULL) || dwBytesWritten != dataOut.cbData)
    {
        _tprintf(L"ERROR: Failed to write to key file. Error code: %d\n", GetLastError());
        CloseHandle(hFile);
        LocalFree(dataOut.pbData);
        return -1;
    }

    CloseHandle(hFile);
    LocalFree(dataOut.pbData);

    _tprintf(L"\n------------------------\n");
    _tprintf(L"SUCCESS!\n");
    _tprintf(L"Your key has been successfully written to the USB drive.\n");
    _tprintf(L"Press any key to exit...");
    _getch();

    return 0;
}