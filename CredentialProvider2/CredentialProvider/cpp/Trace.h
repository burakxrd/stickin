// Optional trace log for debugging inside LogonUI.
//
// Off by default. Enable with (admin):
//   reg add HKLM\SOFTWARE\UsbCredProv /v Trace /t REG_DWORD /d 1 /f
// Output: C:\ProgramData\UsbCredProv\trace.log (UTF-8).
// Never pass passwords or tokens to Trace.

#pragma once

#include <windows.h>

void Trace(_In_z_ _Printf_format_string_ PCWSTR pszFormat, ...);
