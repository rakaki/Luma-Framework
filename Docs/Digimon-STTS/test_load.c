#include <windows.h>
#include <stdio.h>
int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: test_load <dll>\n"); return 2; }
    HMODULE m = LoadLibraryA(argv[1]);
    if (!m) { printf("FAIL err=%lu\n", GetLastError()); return 1; }
    printf("OK handle=%p\n", (void*)m);
    FARPROC f = GetProcAddress(m, "AddonInit");
    printf("AddonInit=%p\n", (void*)f);
    return 0;
}
