#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

// sendkey.exe <windowTitle> <vk1[,vk2,...]> <count> <delayMs> [holdMs]
static void Press(WORD vk, int holdMs)
{
    INPUT in[2] = {0};
    in[0].type = INPUT_KEYBOARD;
    in[0].ki.wVk = vk;
    in[1].type = INPUT_KEYBOARD;
    in[1].ki.wVk = vk;
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
    Sleep(holdMs);
}

int main(int argc, char** argv)
{
    if (argc < 5) { printf("usage: sendkey.exe <title> <vk,csv> <count> <delayMs> [holdMs]\n"); return 1; }

    HWND hwnd = FindWindowW(NULL, NULL);
    WCHAR title[512];
    MultiByteToWideChar(CP_UTF8, 0, argv[1], -1, title, 512);
    hwnd = FindWindowW(NULL, title);
    if (!hwnd)
    {
        printf("window not found\n");
        return 2;
    }
    ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
    SetActiveWindow(hwnd);
    Sleep(700);
    printf("focused hwnd=%p\n", (void*)hwnd);

    WORD vks[16]; int nvks = 0;
    char* p = argv[2];
    while (*p && nvks < 16)
    {
        vks[nvks++] = (WORD)strtol(p, &p, 0);
        if (*p == ',') p++;
    }
    int count = atoi(argv[3]);
    int delay = atoi(argv[4]);
    int hold = (argc > 5) ? atoi(argv[5]) : 80;

    for (int i = 0; i < count; ++i)
    {
        for (int k = 0; k < nvks; ++k)
            Press(vks[k], hold);
        Sleep(delay);
    }
    printf("sent %d x %d keys\n", count, nvks);
    return 0;
}
