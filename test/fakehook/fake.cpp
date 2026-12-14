// A stand-in ViceHook.dll for the load test: only some of ViceHook's functions (FULL adds nativePush64).
#include <windows.h>
#include <cstdint>
#include <cstdio>
#define X extern "C" __declspec(dllexport)
static uint64_t g_ret[16];
X void scriptRegister(HMODULE, void (*)()) { puts("  hook: scriptRegister called"); fflush(stdout); }
X void scriptUnregister(HMODULE) {}
X void scriptWait(DWORD) {}
X void nativeInit(uint64_t) {}
#ifdef FULL
X void nativePush64(uint64_t) {}
#endif
X uint64_t* nativeCall() { return g_ret; }
X void logLine(const char* s) { printf("  hook log: %s\n", s); }
X uint32_t getGameVersion() { return 0; }
X void* getGameBase() { return nullptr; }
X int createTexture(const char*) { return 0; }
X void drawImage(int, float, float, float, float, float) {}
X void drawText(const char*, float, float, float, uint32_t, int) {}
