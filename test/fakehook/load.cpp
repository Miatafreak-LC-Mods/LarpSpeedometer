#include <windows.h>
#include <cstdio>
int main(int c, char** a) {
    if (!LoadLibraryA(a[1])) { printf("  hook itself failed %lu\n", GetLastError()); return 2; }
    HMODULE m = LoadLibraryA(a[2]);
    printf("  %s: %s (error %lu)\n", a[2], m ? "LOADED" : "FAILED", m ? 0 : GetLastError());
    if (c > 3) { HMODULE n = LoadLibraryA(a[3]); printf("  second copy: %s\n", n ? "LOADED" : "FAILED"); }
    return m ? 0 : 1;
}
