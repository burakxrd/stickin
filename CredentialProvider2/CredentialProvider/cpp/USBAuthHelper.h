#pragma once

#include <windows.h>
#include <credentialprovider.h> 

#define AUTH_KEY_FILENAME L"winlogin.key"


bool IsUsbAuthDevicePresent();


HRESULT ReadPasswordFromUsb(_Outptr_result_nullonfailure_ PWSTR* ppszPassword);