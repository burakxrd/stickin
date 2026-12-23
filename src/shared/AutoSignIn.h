// Automatic sign-in: whether StickIn signs in by itself when the key is
// there, or waits for the sign-in button (or ENTER) on the sign-in screen.
//
// HKLM\SOFTWARE\StickIn, value AutoSignIn (REG_DWORD): 0 turns it off;
// missing or anything else means on. StickInKey changes it, the sign-in
// screen reads it each time it decides, so no restart is needed.

#pragma once

#include <windows.h>

namespace autosignin
{
    constexpr wchar_t kKey[]   = L"SOFTWARE\\StickIn";
    constexpr wchar_t kValue[] = L"AutoSignIn";

    inline bool IsOn()
    {
        DWORD dw = 1;
        DWORD cb = sizeof(dw);
        return RegGetValueW(HKEY_LOCAL_MACHINE, kKey, kValue, RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY,
                            nullptr, &dw, &cb) != ERROR_SUCCESS || dw != 0;
    }

    // Needs administrator rights.
    inline HRESULT Set(bool fOn)
    {
        DWORD dw = fOn ? 1 : 0;
        HKEY hKey = nullptr;
        LSTATUS st = RegCreateKeyExW(HKEY_LOCAL_MACHINE, kKey, 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY,
                                     nullptr, &hKey, nullptr);
        if (st == ERROR_SUCCESS)
        {
            st = RegSetValueExW(hKey, kValue, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&dw), sizeof(dw));
            RegCloseKey(hKey);
        }
        return HRESULT_FROM_WIN32(st);
    }
}
