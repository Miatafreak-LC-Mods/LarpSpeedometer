// Shared between Speedometer.asi (reads the game, on the script thread) and SpeedoHUD.dll (draws
// into the frame, on the present thread). A named file mapping, so it survives a plugin reload.
#pragma once
#include <windows.h>
#include <cstdint>

struct SpeedoState {
    uint32_t magic;          // kSpeedoMagic once the script has written
    uint32_t rendererTick;   // GetTickCount() of the renderer's last present; stale = renderer not drawing
    uint32_t scriptTick;     // GetTickCount() of the script's last update
    uint32_t inCar;
    float    mph;            // current speed
    float    mphRate;        // mph per second, smoothed (lets the renderer predict between script ticks)
    float    condition;      // 0..1 vehicle health
    float    rpm;            // 0..1 rev ratio, or -1 when not known
    char     heading[8];     // "N", "NE", ...
    int32_t  gear;           // current gear (1..), -1 for reverse, or 0 when not known
    uint32_t vehClass;       // the game's vehicle class + 1 (the scanner's Type), or 0 when not known
    float    topMph;         // the game's estimate of this vehicle's top speed, or 0 when not known
    int32_t  gears;          // how many forward gears this vehicle has, or 0 when not known
    uint32_t entered;        // counts up each time the player gets into a vehicle from on foot (the needles' start-up sweep)
};
static const uint32_t kSpeedoMagic = 0x53504430;   // 'SPD0'

inline SpeedoState* OpenSpeedoState() {
    char name[64] = "Local\\LarpSpeedoState";
    GetEnvironmentVariableA("LARP_SPEEDO_STATE", name, sizeof name);   // the test bench uses its own, so it cannot disturb a running game
    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(SpeedoState), name);
    if (!h) return nullptr;
    return (SpeedoState*)MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SpeedoState));
}
