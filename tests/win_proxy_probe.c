#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>

int main(void)
{
    HINTERNET h = WinHttpOpen(L"BattleHingeProbe/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!h) {
        fprintf(stderr, "WinHttpOpen failed: %lu\n", GetLastError());
        return 1;
    }
    BOOL closed = WinHttpCloseHandle(h);
    printf("PASS\tWinHttpOpen+WinHttpCloseHandle through proxy winhttp.dll (closed=%d)\n", closed);
    return closed ? 0 : 1;
}
