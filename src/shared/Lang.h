// Language of StickIn's text: Turkish or English.
//
// HKLM\SOFTWARE\StickIn, value Language (REG_SZ): "tr" or "en" picks one;
// missing or anything else follows the Windows display language. The
// sign-in screen, StickInKey and the setup scripts all read it.

#pragma once

#include <windows.h>

namespace lang
{
    enum class Setting { Auto, English, Turkish };

    Setting GetSetting();
    // Needs administrator rights. Auto deletes the value.
    HRESULT SetSetting(Setting setting);

    // True if text should be Turkish: the setting, else the Windows language.
    bool IsTurkish();

    // Picks the English or Turkish text.
    inline PCWSTR Tx(PCWSTR pszEnglish, PCWSTR pszTurkish)
    {
        return IsTurkish() ? pszTurkish : pszEnglish;
    }
}
