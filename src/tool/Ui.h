// Console look of StickInKey: colors, step headings and message labels.
//
// Colors are used only when the output is a console that understands them and
// NO_COLOR is not set. Otherwise the same text is printed plain, so nothing
// may be told by color alone.

#pragma once

#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <wchar.h>
#include <strsafe.h>

namespace ui
{
    constexpr PCWSTR kAccent = L"\x1b[96m";
    constexpr PCWSTR kBold = L"\x1b[1;97m";
    constexpr PCWSTR kDim = L"\x1b[90m";
    constexpr PCWSTR kRed = L"\x1b[91m";
    constexpr PCWSTR kYellow = L"\x1b[93m";
    constexpr PCWSTR kGreen = L"\x1b[92m";
    constexpr PCWSTR kReset = L"\x1b[0m";

    struct ConsoleState
    {
        bool fColor;
        DWORD dwOldMode;
    };

    inline ConsoleState& State()
    {
        static ConsoleState state = {};
        return state;
    }

    // Turns colors on if the console can show them.
    inline void Init()
    {
        HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
        if (GetEnvironmentVariableW(L"NO_COLOR", nullptr, 0) == 0 && GetConsoleMode(hOut, &State().dwOldMode))
        {
            State().fColor = SetConsoleMode(hOut, State().dwOldMode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != FALSE;
        }
    }

    // Gives the console back as it was: a command prompt keeps using it.
    inline void Restore()
    {
        if (State().fColor)
        {
            fflush(stdout);
            SetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), State().dwOldMode);
            State().fColor = false;
        }
    }

    inline void Color(PCWSTR pszColor)
    {
        if (State().fColor)
        {
            fputws(pszColor, stdout);
        }
    }

    // Formats into psz. Names, volume labels and key file contents come from
    // outside, so control characters are replaced: they could otherwise send
    // commands to the console.
    inline void Format(_Out_writes_(cch) PWSTR psz, size_t cch, PCWSTR pszFormat, va_list args)
    {
        StringCchVPrintfW(psz, cch, pszFormat, args);
        for (PWSTR p = psz; *p; p++)
        {
            if ((*p < 0x20 && *p != L'\n') || (*p >= 0x7f && *p < 0xa0))
            {
                *p = L'?';
            }
        }
    }

    // Prints text in one color.
    inline void PrintIn(PCWSTR pszColor, _Printf_format_string_ PCWSTR pszFormat, ...)
    {
        WCHAR sz[2048];
        va_list args;
        va_start(args, pszFormat);
        Format(sz, ARRAYSIZE(sz), pszFormat, args);
        va_end(args);
        Color(pszColor);
        fputws(sz, stdout);
        Color(kReset);
    }

    // Prints text. A label at its start (ERROR:, WARNING:, DONE. ...) gets
    // its color; the rest stays in the console's own.
    inline void Print(_Printf_format_string_ PCWSTR pszFormat, ...)
    {
        static const struct { PCWSTR pszLabel; PCWSTR pszColor; } kLabels[] = {
            { L"ERROR:", kRed },      { L"HATA:", kRed },
            { L"WARNING:", kYellow }, { L"UYARI:", kYellow },
            { L"DONE.", kGreen },     { L"TAMAM.", kGreen },
        };

        WCHAR sz[2048];
        va_list args;
        va_start(args, pszFormat);
        Format(sz, ARRAYSIZE(sz), pszFormat, args);
        va_end(args);

        PCWSTR psz = sz;
        while (*psz == L'\n')
        {
            fputwc(*psz++, stdout);
        }
        for (const auto& label : kLabels)
        {
            size_t cch = wcslen(label.pszLabel);
            if (wcsncmp(psz, label.pszLabel, cch) == 0)
            {
                Color(label.pszColor);
                fputws(label.pszLabel, stdout);
                Color(kReset);
                psz += cch;
                break;
            }
        }
        fputws(psz, stdout);
    }

    // "── 1/3  USB stick"
    inline void Step(int n, int cSteps, PCWSTR pszTitle)
    {
        PrintIn(kAccent, L"\n\u2500\u2500 %d/%d  ", n, cSteps);
        PrintIn(kBold, L"%s\n", pszTitle);
    }

    // " [1] text"
    inline void Option(unsigned long n, PCWSTR pszText)
    {
        PrintIn(kAccent, L" [%lu] ", n);
        Print(L"%s\n", pszText);
    }

    // Four small colored squares that mark a Microsoft account. Always
    // followed by text that says so. Nothing without colors.
    inline void MicrosoftMark()
    {
        if (State().fColor)
        {
            // Each half block shows two squares: text color above, background below.
            fputws(L" \x1b[38;2;242;80;34;48;2;0;164;239m\u2580"
                   L"\x1b[38;2;127;186;0;48;2;255;185;0m\u2580\x1b[0m", stdout);
        }
    }
}
