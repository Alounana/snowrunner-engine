#include <windows.h>
#include <stdio.h>
#include <dinput.h>
__declspec(dllimport) LONG WINAPI CallNtPowerInformation(int, void *, ULONG, void *, ULONG);
int main(void)
{
#ifdef POWER
    GetModuleHandleW(NULL);
    char caps[512];
    CallNtPowerInformation(4, NULL, 0, caps, sizeof(caps));
#elif defined(CHAIN_DINPUT)
    IDirectInput8W *input = NULL;
    DirectInput8Create(GetModuleHandleW(NULL), 0x800, &IID_IDirectInput8W, (void **)&input, NULL);
#else
    DWORD n;
    GetFileVersionInfoSizeW(L"SnowRunner.exe", &n);
#endif
    Sleep(1600);
    puts("ready");
    fflush(stdout);
    return getchar() == 'x' ? 0 : 1;
}
