// Speedometer.asi - a see-through speedometer cluster for GTA VI under larp, built on the ViceHook SDK.
// Shown automatically while you drive, in mph. No hotkeys (F6/F7 are game keys).
//
// Everything on it is real game data: speed, the car's condition (its health) and its heading. The game exposes no rpm or gear, so there is no rev counter.
//
// Images live in mods\speedo\ (made by tools\make_dial.py): face.png, one cropped needle picture per
// 0.25 mph and one condition-arc picture per 2 %, placed with parts.txt. ViceHook can't rotate images.
// The needle runs on a time-based spring, so it glides however often the game lets the script run.
#include <windows.h>
#include <delayimp.h>
#include <windows.h>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <string>
#include "natives.h"
#include "SpeedoShared.h"

// ---- the engine: rpm and gear, read from the game's memory (read only) ----------------------------
// The game keeps six "engine" objects for the cars around the player (found 2026-12-13 on build
// 1794606036 by comparing memory against the engine sound's rev value): 0x580 bytes each, the first 8
// bytes a vtable at image+0x662bb90, with the car's speed in m/s at +0x5C, revs 0 (idle) .. 1 (limit)
// at +0x23C and the gear at +0x378. The player's is the one whose speed matches GET_ENTITY_SPEED.
// On any other game build, or when nothing matches, rpm stays "not known" and the dial simulates it.
namespace engine {
static const uint32_t  kBuild = 1794606036;
static const uintptr_t kVtRva = 0x662bb90, kLimit = 0x10000000000ull;
static const int       kSpeed = 0x5C, kRpm = 0x23C, kGear = 0x378, kMax = 16;
// kRpm and kGear are the engine SOUND's state: they follow the gearbox about half a second late. The gearbox itself:
// reverse ratio at +0x1C, forward ratios from +0x20, int16 current gear at +0x72 (0 = reverse), int16 number of forward
// gears at +0x76, engine speed 0.2 (idle)..1.0 (limit) at +0x80. The ratios and the count are constant for a car.
static const int       kRatios = 0x1C, kGearNow = 0x72, kGearCount = 0x76, kRevs = 0x80, kBoxEnd = 0x84;
static volatile LONG   g_state = 0;            // 0 not looked yet, 1 looking, 2 found, 3 not found
static uintptr_t       g_vt = 0, g_slots[kMax];
static volatile LONG   g_count = 0;
static float           g_err[kMax];
static int             g_chosen = -1;
static DWORD           g_lastSearch = 0;

static bool Read(uintptr_t a, void* out, size_t n) {
    __try { memcpy(out, (const void*)a, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void ScanRange(uintptr_t from, uintptr_t to) {
    __try {
        for (uintptr_t a = (from + 7) & ~(uintptr_t)7; a + 8 <= to; a += 8)
            if (*(const uintptr_t*)a == g_vt && g_count < kMax) g_slots[InterlockedIncrement(&g_count) - 1] = a;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
static void ScanAll(uintptr_t from, uintptr_t to) {
    MEMORY_BASIC_INFORMATION m;
    for (uintptr_t a = from; a < to && VirtualQuery((const void*)a, &m, sizeof m); a = (uintptr_t)m.BaseAddress + m.RegionSize) {
        DWORD p = m.Protect & 0xFF;
        if (m.State == MEM_COMMIT && (p == PAGE_READWRITE || p == PAGE_EXECUTE_READWRITE || p == PAGE_WRITECOPY || p == PAGE_EXECUTE_WRITECOPY) && !(m.Protect & PAGE_GUARD)) {
            uintptr_t lo = (uintptr_t)m.BaseAddress, hi = lo + m.RegionSize;
            ScanRange(lo < from ? from : lo, hi > to ? to : hi);
        }
    }
}
static DWORD WINAPI Search(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    DWORD t0 = GetTickCount();
    g_count = 0;
    ScanAll(0x27F000000ull, 0x280000000ull);              // where it has been on every start so far
    if (g_count == 0) ScanAll(0x10000, kLimit);           // otherwise everywhere (a few seconds, once)
    char line[160];
    if (g_count > 0) snprintf(line, sizeof line, "Speedometer: %ld engine objects found (first at %p) in %lu ms: the tachometer shows the game's own revs", g_count, (void*)g_slots[0], GetTickCount() - t0);
    else snprintf(line, sizeof line, "Speedometer: no engine objects found (%lu ms): the tachometer stays simulated", GetTickCount() - t0);
    logLine(line);
    for (float& e : g_err) e = 5.f;
    InterlockedExchange(&g_state, g_count > 0 ? 2 : 3);
    return 0;
}
static void StartSearch() {
    if (InterlockedCompareExchange(&g_state, 1, 0) != 0) return;
    g_lastSearch = GetTickCount();
    HANDLE t = CreateThread(nullptr, 0, Search, nullptr, 0, nullptr);
    if (t) CloseHandle(t); else InterlockedExchange(&g_state, 3);
}

} static unsigned g_vehClass = 0; static float g_topMph = 0; static int g_gears = 0;

// The car's real gearbox. The engine objects above belong to the engine SOUND, which keeps its own pretend gearbox: with
// the real one held in a gear (a manual-gears mod) the two disagree. The real one is found the way the game's own
// VEHICLE::_SET_VEHICLE_MAXIMUM_AND_MINIMUM_GEAR does it (build 1794606036): the vehicle from its handle, an index at
// vehicle+0x9C, the object from a pool; in it int32 current gear at +0xD4 (0 = reverse), gears including reverse at +0xE4,
// highest and lowest allowed gear at +0xE8 / +0xEC.
namespace gearbox {
static const uintptr_t kLockRva = 0xAAD44E0, kLockFn = 0x4B40, kUnlockFn = 0x4D9DAB0, kResolveFn = 0xD35050, kPoolFn = 0x5056860, kBoxVt = 0x6544220;
static uintptr_t g_box = 0; static uint64_t g_boxCar = 0; static DWORD g_boxTry = 0;
static uintptr_t Find(const Vehicle& veh) {
    const uintptr_t base = (uintptr_t)getGameBase();
    Vehicle h = veh; uintptr_t obj = 0;
    __try {
        ((void (*)(void*))(base + kLockFn))((void*)(base + kLockRva));          // the lock every script native takes
        __try {
            const uintptr_t v = (uintptr_t)((void* (*)(void*))(base + kResolveFn))(&h);
            if (v) obj = (uintptr_t)((void* (*)(uint32_t))(base + kPoolFn))(*(uint32_t*)(v + 0x9C));
        } __finally { ((void (*)(void*))(base + kUnlockFn))((void*)(base + kLockRva)); }
    } __except (EXCEPTION_EXECUTE_HANDLER) { obj = 0; }
    return obj;
}
// The real gear: 1.., 0 = reverse, or -100 when not known. *locked: a mod holds the gearbox in one gear.
static int Gear(bool inCar, const Vehicle& veh, uint64_t car, bool* locked) {
    *locked = false;
    static bool supported = getGameVersion() == engine::kBuild && getGameBase() != nullptr;
    if (!supported || !inCar) { g_boxCar = 0; g_box = 0; return -100; }
    const uintptr_t vt = (uintptr_t)getGameBase() + kBoxVt;
    uintptr_t have = 0;
    if (car != g_boxCar || !g_box || !engine::Read(g_box, &have, sizeof have) || have != vt) {
        if (car == g_boxCar && GetTickCount() - g_boxTry < 1000) return -100;   // not found: try again once a second
        g_boxCar = car; g_boxTry = GetTickCount();
        g_box = Find(veh);
        if (!g_box || !engine::Read(g_box, &have, sizeof have) || have != vt) { g_box = 0; return -100; }
        logLine("Speedometer: the vehicle's gearbox found, the gear shown is the real one");
    }
    int32_t f[7];                                                              // +0xD4 current, +0xDC next, +0xE4 count, +0xE8 max, +0xEC min
    if (!engine::Read(g_box + 0xD4, f, sizeof f)) return -100;
    const int cur = f[0], count = f[4], hi = f[5], lo = f[6];
    if (count < 1 || count > 12 || cur < 0 || cur >= count) return -100;
    *locked = hi == lo && hi > 0;
    return cur;
}
}  // namespace gearbox

namespace engine {
// Call every tick. Gives revs 0..1 (or -1) and the gear (or 0) of the car the player drives.
static void Update(bool inCar, uint64_t car, float speedMs, int realGear, bool realLocked, float* rpm, int* gear) {
    *rpm = -1.f; *gear = 0;
    static bool supported = getGameVersion() == kBuild && getGameBase() != nullptr;
    if (!supported) return;
    if (!g_vt) g_vt = (uintptr_t)getGameBase() + kVtRva;
    if (!inCar) return;
    static uint64_t lastCar = 0;
    static int still[kMax];   // updates in a row that an object's revs sat at zero while the car was moving
    static float print[8]; static int16_t printCount = 0; static bool hasPrint = false;   // the picked car's gear ratios
    static int run[kMax]; static float runLo[kMax], runHi[kMax];   // how long, and over what speeds, an object has followed the player
    if (car != lastCar) { lastCar = car; g_chosen = -1; hasPrint = false; for (float& e : g_err) e = 5.f; for (int& n : still) n = 0; for (int& n : run) n = 0; }   // a different car: work it out again
    if (g_state == 0) { StartSearch(); return; }
    if (g_state == 3 && GetTickCount() - g_lastSearch > 60000) { InterlockedExchange(&g_state, 0); return; }   // try again later
    if (g_state != 2) return;
    // The object's speed is the car's speed smoothed (it trails by about a third of a second), so under hard
    // acceleration the two differ by several mph. Compare against the car's speed smoothed the same way.
    static float trail = 0; static DWORD trailTick = 0; static uint64_t trailCar = 0;
    { const DWORD now = GetTickCount(); float dt = (now - trailTick) * 0.001f; trailTick = now;
      if (car != trailCar || dt > 0.5f) { trailCar = car; trail = speedMs; } else trail += (speedMs - trail) * (1.f - expf(-dt / 0.35f)); }
    int best = -1, alive = 0;
    float eff[kMax];
    for (int i = 0; i < g_count; i++) {
        uintptr_t vt = 0; float v = 0;
        eff[i] = 99.f;
        if (!Read(g_slots[i], &vt, sizeof vt) || vt != g_vt || !Read(g_slots[i] + kSpeed, &v, sizeof v)) { g_err[i] = 99.f; continue; }
        alive++;
        if (speedMs > 2.f) g_err[i] += (fabsf(v - trail) - g_err[i]) * 0.12f;      // only moving tells the cars apart
        // A car can have a second object that carries its speed but whose engine never turns (revs stay 0).
        // Picking that one left the needle on idle while driving, so an object like that does not count.
        float r = 0;
        if (speedMs > 4.f && Read(g_slots[i] + kRpm, &r, sizeof r) && r < 0.005f) { if (still[i] < 1000) still[i]++; } else if (speedMs > 4.f) still[i] = 0;
        // A car in traffic can match the player's speed for a moment. To count, an object must have followed the
        // player's speed without a break for a while, through a real change of speed.
        if (speedMs > 2.f) {
            if (fabsf(v - trail) < 1.2f) { if (run[i]++ == 0) { runLo[i] = runHi[i] = speedMs; } if (speedMs < runLo[i]) runLo[i] = speedMs; if (speedMs > runHi[i]) runHi[i] = speedMs; }
            else run[i] = 0;
        }
        bool proven = run[i] >= 30 && runHi[i] - runLo[i] >= 2.5f;
        eff[i] = g_err[i] + (still[i] > 12 ? 50.f : 0.f) + (proven || i == g_chosen ? 0.f : 10.f);
        if (best < 0 || eff[i] < eff[best]) best = i;
    }
    if (alive == 0) { if (GetTickCount() - g_lastSearch > 30000) InterlockedExchange(&g_state, 0); return; }   // the objects moved: look again
    // Once picked it stays picked for this car: in a burnout or a slide the object's (wheel) speed and the
    // car's own speed differ, and that must not drop it. It only moves when another one is clearly the match.
    if (g_chosen >= 0 && best >= 0 && best != g_chosen && eff[best] < 0.4f && eff[g_chosen] > 2.5f) g_chosen = -1;
    if (g_chosen < 0 && best >= 0 && eff[best] < 0.6f) {
        bool clear = true;
        for (int i = 0; i < g_count; i++) if (i != best && eff[i] < eff[best] + 0.5f) clear = false;
        if (clear) {
            g_chosen = best;
            hasPrint = Read(g_slots[best] + kRatios, print, sizeof print) && Read(g_slots[best] + kGearCount, &printCount, sizeof printCount);
            char line[96]; snprintf(line, sizeof line, "Speedometer: engine object %d of %ld is this car's", best, g_count); logLine(line);
        }
    }
    if (g_chosen < 0) return;
    // The game hands these objects from car to car. The gear ratios are a car's fingerprint: when they change, this
    // object is no longer the player's car, so work it out again at once (not when the speed match has drifted off).
    if (hasPrint) {
        float now[8]; int16_t cnt = 0;
        if (Read(g_slots[g_chosen] + kRatios, now, sizeof now) && Read(g_slots[g_chosen] + kGearCount, &cnt, sizeof cnt) && (cnt != printCount || memcmp(now, print, sizeof now) != 0)) {
            logLine("Speedometer: the engine object went to another car, looking again");
            g_chosen = -1; hasPrint = false; for (float& e : g_err) e = 5.f; for (int& n : run) n = 0;
            return;
        }
    }
    float r = -1; int g = 0;
    if (!Read(g_slots[g_chosen] + kRpm, &r, sizeof r) || !Read(g_slots[g_chosen] + kGear, &g, sizeof g)) return;
    if (!(r >= -0.05f && r <= 1.05f)) return;
    // The needle shows the sound's late revs (+0x23C): recordings with a gear held by a manual-gears mod show that pair
    // following the real gearbox (1.00 on the limiter in the held gear), while the early pair (+0x72 / +0x80) changes gear
    // by itself at the automatic's usual speeds and its revs stop near 0.74. The gear comes from the real gearbox.
    if (realGear >= 0) {
        *rpm = r < 0 ? 0 : r > 1 ? 1 : r;
        // an automatic standing on the brake reads as neutral (the sound's gear is 0 there); a held gear is shown as it is
        *gear = realGear == 0 || (!realLocked && g == 0 && speedMs < 0.67f) ? -1 : realGear;
        return;
    }
    *rpm = r < 0 ? 0 : r > 1 ? 1 : r;
    *gear = g >= 1 && g <= 9 && !(g_gears > 0 && g > g_gears) ? g : g == 0 ? -1 : 0;   // a gear the vehicle does not have is a glitch: not shown
    // the game's 0 is reverse (also held at a standstill on the brake): -1 here
}
}  // namespace engine

static const int   kMaxMph       = 160;
static const int   kStepsPerMph  = 4;
static const int   kNeedles      = kMaxMph * kStepsPerMph + 1;
static const int   kArcs         = 51;
static const float kDialH        = 0.28f;   // cluster height as a fraction of the window height
static const float kMarginX      = 0.010f;
static const float kMarginY      = 0.05f;
static bool g_diag = true;                  // logs readings for the first 2 minutes

struct Part { int tex = -1; float x = 0, y = 0, w = 0, h = 0; char name[32] = {}; };
static int   g_face = -1;
static char  g_speedoDir[MAX_PATH] = {};    // ...\mods\speedo\ (with the trailing slash)

// ---- screenshot support ------------------------------------------------------------------------
// Every draw call of the current frame is also written down here. When Alt+F1 (NVIDIA's screenshot
// key) goes down, the last frame's list is saved as speedo\last-shot.txt, and tools\shot-compose
// draws the same thing into NVIDIA's HDR screenshot, which can't see ViceHook's overlay window.
static std::string g_frame, g_lastFrame;

static void RecImage(int tex, const char* name, float x, float y, float w, float h) {
    drawImage(tex, x, y, w, h, 1.f);
    char l[160];
    snprintf(l, sizeof l, "image %s %.6f %.6f %.6f %.6f\n", name, x, y, w, h);
    g_frame += l;
}
static void RecRect(float x, float y, float w, float h, uint32_t rgba) {
    drawRect(x, y, w, h, rgba);
    char l[128];
    snprintf(l, sizeof l, "rect %.6f %.6f %.6f %.6f %08X\n", x, y, w, h, rgba);
    g_frame += l;
}
static void RecText(const char* text, float x, float y, float size, uint32_t rgba, int align) {
    drawText(text, x, y, size, rgba, align);
    char l[160];
    snprintf(l, sizeof l, "text %.6f %.6f %.6f %08X %d %s\n", x, y, size, rgba, align, text);
    g_frame += l;
}

static unsigned long long UnixMs() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return u.QuadPart / 10000ULL - 11644473600000ULL;
}

static void SaveShot() {
    if (!g_speedoDir[0]) return;
    char tmp[MAX_PATH], dst[MAX_PATH];
    snprintf(tmp, sizeof tmp, "%slast-shot.tmp", g_speedoDir);
    snprintf(dst, sizeof dst, "%slast-shot.txt", g_speedoDir);
    FILE* f = nullptr;
    if (fopen_s(&f, tmp, "w") != 0 || !f) return;
    RECT rc{};
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) GetClientRect(fg, &rc);
    fprintf(f, "time %llu\nwindow %ld %ld\n", UnixMs(), rc.right, rc.bottom);
    fputs(g_lastFrame.c_str(), f);
    fclose(f);
    MoveFileExA(tmp, dst, MOVEFILE_REPLACE_EXISTING);
}
static Part  g_needle[kNeedles];
static Part  g_arc[kArcs];
static float g_canvasW = 1.22f;             // canvas width / height
static bool  g_loaded = false;

static uint32_t g_entered = 0;             // times the player got into a vehicle from on foot

static bool LoadTextures() {
    g_face = createTexture("speedo\\face.png");
    if (g_face < 0) return false;

    char dir[MAX_PATH];
    if (getLogPath(dir, sizeof dir) <= 0) return false;      // ...\mods\ViceHook.log
    char* slash = strrchr(dir, '\\');
    if (!slash) return false;
    strcpy_s(slash + 1, dir + sizeof dir - (slash + 1), "speedo\\");
    strcpy_s(g_speedoDir, dir);
    strcat_s(dir, "parts.txt");
    FILE* f = nullptr;
    if (fopen_s(&f, dir, "r") != 0 || !f) return false;

    char line[256], name[64];
    float x, y, w, h;
    while (fgets(line, sizeof line, f)) {
        if (sscanf_s(line, "canvas %f", &x) == 1) { g_canvasW = x; continue; }
        if (sscanf_s(line, "%63s %f %f %f %f", name, (unsigned)sizeof name, &x, &y, &w, &h) != 5) continue;
        int idx;
        Part* p = nullptr;
        if (sscanf_s(name, "needle_%d.png", &idx) == 1 && idx >= 0 && idx < kNeedles) p = &g_needle[idx];
        else if (sscanf_s(name, "arc_%d.png", &idx) == 1 && idx >= 0 && idx < kArcs) p = &g_arc[idx];
        if (!p) continue;
        char path[96];
        snprintf(path, sizeof path, "speedo\\%s", name);
        p->tex = createTexture(path);
        strcpy_s(p->name, name);
        p->x = x; p->y = y; p->w = w; p->h = h;
    }
    fclose(f);
    return g_needle[0].tex >= 0;
}

// Width/height of the game window, so the dial stays round on any screen shape.
static float WindowAspect() {
    static float aspect = 16.f / 9.f;
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) {
        RECT rc;
        if (GetClientRect(fg, &rc) && rc.bottom > 0 && rc.right > 0) aspect = (float)rc.right / (float)rc.bottom;
    }
    return aspect;
}

static double Now() {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)freq.QuadPart;
}

static const char* Compass(float heading) {
    // headings are radians in this game (ViceHook README); GTA counts them anticlockwise from north
    float deg = std::fabs(heading) > 6.3f ? heading : heading * 57.29578f;
    float bearing = std::fmod(360.f - deg, 360.f);
    if (bearing < 0) bearing += 360.f;
    static const char* names[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return names[(int)((bearing + 22.5f) / 45.f) % 8];
}

static void DrawPart(const Part& p, float x0, float y0, float cw, float ch) {
    if (p.tex >= 0) RecImage(p.tex, p.name, x0 + p.x * cw, y0 + p.y * ch, p.w * cw, p.h * ch);
}

static void DrawCluster(float mph, float condition, const char* heading) {
    const float ch = kDialH;
    const float cw = ch * g_canvasW / WindowAspect();
    const float x0 = 1.f - cw - kMarginX;
    const float y0 = 1.f - ch - kMarginY;

    RecImage(g_face, "face.png", x0, y0, cw, ch);

    int a = (int)std::lround(condition * (kArcs - 1));
    if (a < 0) a = 0;
    if (a > kArcs - 1) a = kArcs - 1;
    DrawPart(g_arc[a], x0, y0, cw, ch);

    int n = (int)std::lround(mph * kStepsPerMph);
    if (n < 0) n = 0;
    if (n > kNeedles - 1) n = kNeedles - 1;
    DrawPart(g_needle[n], x0, y0, cw, ch);

    // dial centre is at (0.5 / canvasW, 0.5) of the canvas, radius 0.47 of its height
    const float cx = x0 + cw * (0.5f / g_canvasW);
    const float textH = ch * 0.060f;
    const float headY = y0 + ch * (0.5f + 0.47f * 0.50f) - textH * 0.62f;
    RecText(heading, cx, headY, textH, 0xFFBE28FF, 1);

    // digital speed under the hub
    char num[16];
    snprintf(num, sizeof num, "%d", (int)std::lround(mph));
    const float numH = ch * 0.070f;
    const float numY = y0 + ch * (0.5f + 0.47f * 0.26f) - numH * 0.62f;
    RecText(num, cx + 0.0015f, numY + 0.0015f, numH, 0x00000090, 1);
    RecText(num, cx, numY, numH, 0xFFFFFFFF, 1);

}

static void ScriptMain() {
    logLine("Speedometer: started");
    double last = Now(), lastTry = -10, lastLog = 0;
    float pos = 0.f, vel = 0.f;              // needle spring state, in mph
    float cond = 1.f, maxHealth = 0.f;
    Vehicle lastVeh{};
    int logs = 0;
    for (;;) {
        double now = Now();
        float dt = (float)(now - last);
        last = now;
        if (dt > 0.1f) dt = 0.1f;

        if (!g_loaded && now - lastTry > 2.0) {
            lastTry = now;
            g_loaded = LoadTextures();
            // the overlay pictures are only a fallback for when SpeedoHUD.dll is not drawing: say so once, not every try
            static bool told = false;
            if (g_loaded) logLine("Speedometer: images loaded");
            else if (!told) { told = true; logLine("Speedometer: no overlay pictures in mods\\speedo (only needed without SpeedoHUD.dll)"); }
        }

        Ped me = PLAYER::PLAYER_PED_ID();
        Vehicle veh = me.valid() ? PED::GET_VEHICLE_PED_IS_USING(me, FALSE) : Vehicle{};
        bool inCar = veh.valid();
        {   // research for automatic themes: note each vehicle's model and class once, when the player gets in
            static uint64_t lastVeh = 0;
            if (!inCar) { g_vehClass = 0; g_topMph = 0; g_gears = 0; }
            uint64_t id = inCar ? ((uint64_t)veh.a ^ ((uint64_t)veh.b << 32)) : 0;
            if (id != lastVeh) {
                if (inCar && lastVeh == 0) g_entered++;
                lastVeh = id;
                if (inCar) {
                    const unsigned cls = (unsigned)vh::invoke<Hash>(0xB9A1D69F41F0839Eull, veh);   // VEHICLE::GET_VEHICLE_CLASS, the scanner's Type
                    g_vehClass = cls < 1000 ? cls + 1 : 0;
                    const float top = VEHICLE::GET_VEHICLE_ESTIMATED_MAX_SPEED(veh) * 2.23694f;          // m/s -> mph
                    const int gears = vh::invoke<int>(0x5480F51BCA4DD119ull, veh);                        // VEHICLE::_GET_NUM_AVAILABLE_VEHICLE_GEARS
                    g_topMph = std::isfinite(top) && top > 15.f && top < 500.f ? top : 0.f;
                    g_gears = gears >= 1 && gears <= 20 ? gears : 0;
                    { char l2[96]; snprintf(l2, sizeof l2, "Speedometer: top speed %.0f mph, %d gears", top, gears); logLine(l2); }
                    char line[128];
                    snprintf(line, sizeof line, "Speedometer: vehicle model %08X class %u", (unsigned)ENTITY::GET_ENTITY_MODEL(veh), cls);
                    logLine(line);
                }
            }
        }
        float speed = inCar ? ENTITY::GET_ENTITY_SPEED(veh) : 0.f;   // metres per second
        if (!std::isfinite(speed) || speed < 0) speed = 0;
        float mph = speed * 2.23694f;

        // critically damped spring: smooth, no overshoot, frame-rate independent
        const float w = 9.f;
        float acc = w * w * (mph - pos) - 2.f * w * vel;
        vel += acc * dt;
        pos += vel * dt;
        if (pos < 0) { pos = 0; vel = 0; }

        const char* heading = "";
        if (inCar) {
            if (veh != lastVeh) { lastVeh = veh; maxHealth = 0; }
            float hp = (float)ENTITY::GET_ENTITY_HEALTH(veh);
            float mx = (float)ENTITY::GET_ENTITY_MAX_HEALTH(veh, FALSE);
            if (mx > maxHealth) maxHealth = mx;
            if (hp > maxHealth) maxHealth = hp;
            float target = maxHealth > 0 ? hp / maxHealth : 1.f;
            cond += (target - cond) * (dt * 4.f > 1.f ? 1.f : dt * 4.f);
            heading = Compass(ENTITY::GET_ENTITY_HEADING(veh));

            if (g_diag && logs < 120 && now - lastLog > 1.0) {
                lastLog = now; logs++;
                char line[256];
                snprintf(line, sizeof line,
                         "Speedometer diag: %.1f mph, health %d/%d, engine %.0f, body %.0f, heading %.3f (%s), dt %.3f",
                         mph, (int)hp, (int)mx, VEHICLE::GET_VEHICLE_ENGINE_HEALTH(veh),
                         VEHICLE::GET_VEHICLE_BODY_HEALTH(veh), ENTITY::GET_ENTITY_HEADING(veh), heading, dt);
                logLine(line);
            }
        } else {
            lastVeh = Vehicle{};
            pos = 0; vel = 0;
        }

        // hand the readings to SpeedoHUD.dll (the in-game renderer); when it is drawing, the overlay stays off
        static SpeedoState* shared = OpenSpeedoState();
        static float prevMph = 0, rate = 0;
        bool hudDraws = false;
        if (shared) {
            if (dt > 0.001f) rate += ((mph - prevMph) / dt - rate) * 0.35f;
            prevMph = mph;
            // The game's own pause state (start menu, map): any flag set and the dials go away, as the game's HUD does.
            const bool paused = (vh::invoke<int>(0x720E1FEEB8C2F549ull) & 0xFF) != 0;   // MISC::_GET_PAUSE_STATE_FLAGS
            shared->inCar = inCar && !paused ? 1u : 0u;
            shared->mph = mph;
            shared->mphRate = inCar ? rate : 0.f;
            shared->condition = cond;
            float rpm; int gear;
            const uint64_t carId = (uint64_t)veh.a ^ ((uint64_t)veh.b << 32);
            bool held = false; const int real = gearbox::Gear(inCar, veh, carId, &held);
            engine::Update(inCar, carId, speed, real, held, &rpm, &gear);
            if (gear == 0 && real >= 0) gear = real == 0 || (!held && mph < 1.5f) ? -1 : real;   // the sound's object not found yet: the gear is still known
            shared->rpm = rpm;
            // The game's gear goes to 0 (reverse) under braking a little before the car has stopped. A car cannot change from
            // forwards to backwards without stopping, so until it has been below 1.5 mph the forward gear stays shown.
            static int fwdGear = 0;
            if (!inCar || mph < 1.5f) fwdGear = 0;
            else if (gear > 0) fwdGear = gear;
            else if (gear == -1 && fwdGear > 0) gear = fwdGear;
            shared->gear = gear;
            shared->vehClass = inCar ? g_vehClass : 0;
            shared->entered = g_entered;
            shared->topMph = g_topMph;
            shared->gears = g_gears;
            strncpy_s(shared->heading, heading, _TRUNCATE);
            shared->scriptTick = GetTickCount();
            shared->magic = kSpeedoMagic;
            hudDraws = GetTickCount() - shared->rendererTick < 1500;
        }
        static int hudWas = -1;
        if (hudWas != (int)hudDraws) { hudWas = hudDraws; logLine(hudDraws ? "Speedometer: SpeedoHUD.dll draws in game" : "Speedometer: drawing on the ViceHook overlay"); }

        g_frame.clear();
        if (inCar && g_loaded && !hudDraws) DrawCluster(pos, cond, heading);
        g_lastFrame.swap(g_frame);

        // Alt+F1 (NVIDIA's screenshot key): keep what is on screen for tools\shot-compose
        static bool shotDown = false;
        bool down = (GetAsyncKeyState(VK_F1) & 0x8000) && (GetAsyncKeyState(VK_MENU) & 0x8000);
        if (down && !shotDown && !hudDraws) SaveShot();
        shotDown = down;
        WAIT(0);
    }
}

// ViceHook.dll is bound late (see build.cmd), so the mod also loads on a script hook that offers only part of
// ViceHook's functions, such as VISE's stand-in. A function the hook lacks becomes one that returns 0.
static uint64_t MissingFunction() { return 0; }
static FARPROC WINAPI OnBindFailure(unsigned notify, PDelayLoadInfo) {
    return notify == dliFailGetProc ? (FARPROC)MissingFunction : nullptr;
}
extern "C" const PfnDliHook __pfnDliFailureHook2 = OnBindFailure;

static bool g_registered = false;
static HANDLE g_once = nullptr;   // the share zip puts this file where ViceHook looks and where VISE looks: only one copy runs

// The renderer lives in mods\speedo and is loaded from here, by whichever copy of this file loads first (mods\ for
// ViceHook, bin\plugins\ for VISE). A SpeedoHUD.dll left loose in mods by 1.0.8 or older is loaded by the runner
// itself before this, and then that one stays.
static void LoadRenderer(HMODULE module) {
    if (GetModuleHandleA("SpeedoHUD.dll")) return;
    char dir[MAX_PATH], path[MAX_PATH + 48];
    if (!GetModuleFileNameA(module, dir, sizeof dir)) return;
    char* slash = strrchr(dir, '\\');
    if (!slash) return;
    slash[1] = 0;
    static const char* where[] = {"speedo\\SpeedoHUD.dll", "..\\..\\mods\\speedo\\SpeedoHUD.dll"};
    for (const char* w : where) {
        snprintf(path, sizeof path, "%s%s", dir, w);
        char full[MAX_PATH];
        if (!GetFullPathNameA(path, sizeof full, full, nullptr)) continue;
        if (GetFileAttributesA(full) != INVALID_FILE_ATTRIBUTES && LoadLibraryA(full)) return;
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        LoadRenderer(module);
        // without these five the mod can't read the game: stay loaded and do nothing
        HMODULE hook = GetModuleHandleA("ViceHook.dll");
        static const char* need[] = {"scriptRegister", "scriptWait", "nativeInit", "nativePush64", "nativeCall"};
        const char* missing = hook ? nullptr : "ViceHook.dll";
        for (int i = 0; hook && i < 5; i++) if (!GetProcAddress(hook, need[i])) { missing = need[i]; break; }
        if (missing) {
            char line[160]; snprintf(line, sizeof line, "Speedometer: the script hook has no %s, the mod stays off\n", missing);
            OutputDebugStringA(line);
            if (hook && GetProcAddress(hook, "logLine")) logLine(line);
            return TRUE;
        }
        g_once = CreateMutexA(nullptr, FALSE, "Local\\LarpSpeedometerScript");
        if (g_once && GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(g_once); g_once = nullptr;
            if (GetProcAddress(hook, "logLine")) logLine("Speedometer: another copy is already running, this one stays off");
            return TRUE;
        }
        scriptRegister(module, ScriptMain);
        g_registered = true;
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_registered) scriptUnregister(module);
        if (g_once) CloseHandle(g_once);
    }
    return TRUE;
}
