#include "Lang.h"

#include <wchar.h>

namespace
{
    constexpr wchar_t kKey[]   = L"SOFTWARE\\StickIn";
    constexpr wchar_t kValue[] = L"Language";
}

namespace lang
{
    Setting GetSetting()
    {
        WCHAR sz[8] = {};
        DWORD cb = sizeof(sz);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, kKey, kValue, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
                         nullptr, sz, &cb) != ERROR_SUCCESS)
        {
            return Setting::Auto;
        }
        if (_wcsicmp(sz, L"tr") == 0)
        {
            return Setting::Turkish;
        }
        if (_wcsicmp(sz, L"en") == 0)
        {
            return Setting::English;
        }
        return Setting::Auto;
    }

    HRESULT SetSetting(Setting setting)
    {
        HKEY hKey = nullptr;
        LSTATUS st = RegCreateKeyExW(HKEY_LOCAL_MACHINE, kKey, 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY,
                                     nullptr, &hKey, nullptr);
        if (st != ERROR_SUCCESS)
        {
            return HRESULT_FROM_WIN32(st);
        }
        if (setting == Setting::Auto)
        {
            st = RegDeleteValueW(hKey, kValue);
            if (st == ERROR_FILE_NOT_FOUND)
            {
                st = ERROR_SUCCESS;
            }
        }
        else
        {
            PCWSTR psz = (setting == Setting::Turkish) ? L"tr" : L"en";
            st = RegSetValueExW(hKey, kValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(psz),
                                static_cast<DWORD>((wcslen(psz) + 1) * sizeof(WCHAR)));
        }
        RegCloseKey(hKey);
        return HRESULT_FROM_WIN32(st);
    }

    bool IsTurkish()
    {
        switch (GetSetting())
        {
        case Setting::Turkish:
            return true;
        case Setting::English:
            return false;
        default:
            return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_TURKISH;
        }
    }
}
