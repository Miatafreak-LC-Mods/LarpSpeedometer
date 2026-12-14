// SpeedoHUD.dll - draws the speedometer into the game's own frames (Direct3D 12), instead of an
// overlay window. Loaded by larp's mods folder like any other mod; delete the file to turn it off
// (Speedometer.asi then falls back to ViceHook's overlay by itself).
//
// How: the DXGI factory's CreateSwapChain* are hooked (vtable), which gives the swap chain and the
// command queue it presents with. Present is hooked on that swap chain; each present draws the dial
// into the back buffer on that queue, so it is on every frame shown, generated ones included, and
// in every screenshot and recording. The needle is drawn by the pixel shader (no pictures per
// angle) and eased per present with a spring, with the speed predicted between script updates.
//
// Reads Speedometer.asi's values from the shared SpeedoState. Never changes game state.
// Any fault while drawing turns the drawing off for the rest of the run (log: mods\speedo\hud.log).
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "SpeedoShared.h"

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "d3dcompiler.lib")

// ---- layout (matches the overlay version) -------------------------------------------------------
static const int   kAtlasW = 1024, kAtlasH = 3072;
// seven-segment LED readouts (tools\make_hud_atlas.py): cells 0-9, r, n, all segments; then the windows for one and three digits
static const int   kLedY = 2560, kLedW = 76, kLedH = 128, kLedAdv = 58, kLedPad = 8, kLedWinY = 2704, kLedWin3X = 100;
static const int   kDigY = 2840, kDigW = 96, kDigH = 120, kDigFont = 88;   // the theme's own digits, for the speedometer's numbers
static const int   kMaxLooks = 8;
static const int   kTachY = 2048, kTach = 512;   // tachometer: plate at (0, kTachY), markings at (kTach, kTachY)
static const float kTachScale = 0.72f;           // its height, as a share of the dial's
static const int   kMarksY = 1024;               // markings layer (the plate is at y = 0)
static const int   kFaceH = 839;                 // face occupies 1024 x 839 at the top of the atlas
static const int   kGlyphY = 864, kGlyphY2 = 1888, kGlyphW = 72, kGlyphH = 96, kGlyphFont = 74;
static const float kDialH = 0.28f, kMarginX = 0.010f, kMarginY = 0.05f;

// ---- log ------------------------------------------------------------------------------------------
static char g_dir[MAX_PATH];                     // the mods/speedo folder, with a trailing slash
static int  g_logLines = 0;
static void Log(const char* fmt, ...) {
    if (g_logLines++ > 200) return;
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%shud.log", g_dir);
    FILE* f = nullptr;
    if (fopen_s(&f, path, "a") != 0 || !f) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(f, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a;
    va_start(a, fmt);
    vfprintf(f, fmt, a);
    va_end(a);
    fputc('\n', f);
    fclose(f);
}

// ---- hooks ----------------------------------------------------------------------------------------
typedef HRESULT (STDMETHODCALLTYPE* PresentFn)(IDXGISwapChain*, UINT, UINT);
typedef HRESULT (STDMETHODCALLTYPE* Present1Fn)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
typedef HRESULT (STDMETHODCALLTYPE* SetColorSpaceFn)(IDXGISwapChain3*, DXGI_COLOR_SPACE_TYPE);
typedef HRESULT (STDMETHODCALLTYPE* CreateForHwndFn)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
                                                    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
typedef HRESULT (STDMETHODCALLTYPE* CreateFn)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);

static PresentFn       g_origPresent = nullptr;
static Present1Fn      g_origPresent1 = nullptr;
static SetColorSpaceFn g_origSetColorSpace = nullptr;
static CreateForHwndFn g_origCreateForHwnd = nullptr;
static CreateFn        g_origCreate = nullptr;

struct Chain { IDXGISwapChain* sc; ID3D12CommandQueue* queue; UINT colorSpace; };
static Chain   g_chains[8];
static SRWLOCK g_chainLock = SRWLOCK_INIT;
static SRWLOCK g_drawLock = SRWLOCK_INIT;
static volatile bool g_failed = false;

// Every vtable slot is patched once only, and what was there is kept per slot. Another mod (VISE's overlay, for one)
// may put its own hook on top of ours later: its hook calls ours, so the slot must be left alone then. Patching it
// again would make "the original" their hook, and the two would call each other until the stack ran out.
struct VtSlot { void** addr; void* orig; };
static VtSlot    g_vtSlots[64];
static int     g_vtSlotCount = 0;
static SRWLOCK g_vtSlotLock = SRWLOCK_INIT;

static void* OrigOf(void* obj, int index, void* fallback) {
    void** addr = &(*(void***)obj)[index];
    void* orig = fallback;
    AcquireSRWLockShared(&g_vtSlotLock);
    for (int i = 0; i < g_vtSlotCount; i++) if (g_vtSlots[i].addr == addr) { orig = g_vtSlots[i].orig; break; }
    ReleaseSRWLockShared(&g_vtSlotLock);
    return orig;
}

static void* PatchVtbl(void* obj, int index, void* hook) {
    void** vt = *(void***)obj;
    void* orig = nullptr;
    AcquireSRWLockExclusive(&g_vtSlotLock);
    bool ours = vt[index] == hook;
    for (int i = 0; i < g_vtSlotCount && !ours; i++) ours = g_vtSlots[i].addr == &vt[index];
    DWORD old;
    if (!ours && g_vtSlotCount < 64 && VirtualProtect(&vt[index], sizeof(void*), PAGE_READWRITE, &old)) {
        orig = vt[index];
        g_vtSlots[g_vtSlotCount].addr = &vt[index];
        g_vtSlots[g_vtSlotCount].orig = orig;
        g_vtSlotCount++;
        vt[index] = hook;
        VirtualProtect(&vt[index], sizeof(void*), old, &old);
    }
    ReleaseSRWLockExclusive(&g_vtSlotLock);
    return orig;
}

static bool FindChain(IDXGISwapChain* sc, Chain* out) {
    bool found = false;
    AcquireSRWLockShared(&g_chainLock);
    for (auto& c : g_chains) if (c.sc == sc) { *out = c; found = true; break; }
    ReleaseSRWLockShared(&g_chainLock);
    return found;
}

static void Draw(IDXGISwapChain* sc);

static void SafeDraw(IDXGISwapChain* sc) {
    if (g_failed) return;
    if (!TryAcquireSRWLockExclusive(&g_drawLock)) return;
    __try {
        Draw(sc);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_failed = true;
        Log("fault while drawing (code %08lX): drawing is off for this run", GetExceptionCode());
    }
    ReleaseSRWLockExclusive(&g_drawLock);
}

static HRESULT STDMETHODCALLTYPE HkPresent(IDXGISwapChain* sc, UINT sync, UINT flags) {
    if (!(flags & DXGI_PRESENT_TEST)) SafeDraw(sc);
    return ((PresentFn)OrigOf(sc, 8, (void*)g_origPresent))(sc, sync, flags);
}
static HRESULT STDMETHODCALLTYPE HkPresent1(IDXGISwapChain1* sc, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
    if (!(flags & DXGI_PRESENT_TEST)) SafeDraw(sc);
    return ((Present1Fn)OrigOf(sc, 22, (void*)g_origPresent1))(sc, sync, flags, p);
}
static HRESULT STDMETHODCALLTYPE HkSetColorSpace(IDXGISwapChain3* sc, DXGI_COLOR_SPACE_TYPE cs) {
    HRESULT hr = ((SetColorSpaceFn)OrigOf(sc, 38, (void*)g_origSetColorSpace))(sc, cs);
    if (SUCCEEDED(hr)) {
        AcquireSRWLockExclusive(&g_chainLock);
        for (auto& c : g_chains) if (c.sc == (IDXGISwapChain*)sc) c.colorSpace = (UINT)cs;
        ReleaseSRWLockExclusive(&g_chainLock);
        Log("swap chain %p colour space %u", (void*)sc, (UINT)cs);
    }
    return hr;
}

static void AddChain(IDXGISwapChain* sc, IUnknown* device) {
    ID3D12CommandQueue* queue = nullptr;
    if (!device || FAILED(device->QueryInterface(IID_PPV_ARGS(&queue)))) {
        Log("swap chain %p is not on a D3D12 queue: ignored", (void*)sc);
        return;
    }
    AcquireSRWLockExclusive(&g_chainLock);
    Chain* slot = nullptr;
    for (auto& c : g_chains) if (c.sc == sc) { slot = &c; break; }
    if (!slot) for (auto& c : g_chains) if (!c.sc) { slot = &c; break; }
    if (!slot) slot = &g_chains[0];
    if (slot->queue) slot->queue->Release();
    slot->sc = sc;
    slot->queue = queue;
    slot->colorSpace = 0;
    ReleaseSRWLockExclusive(&g_chainLock);

    void* p;
    if ((p = PatchVtbl(sc, 8, (void*)HkPresent)) != nullptr) g_origPresent = (PresentFn)p;
    IDXGISwapChain3* sc3 = nullptr;
    if (SUCCEEDED(sc->QueryInterface(IID_PPV_ARGS(&sc3)))) {
        if ((p = PatchVtbl(sc3, 22, (void*)HkPresent1)) != nullptr) g_origPresent1 = (Present1Fn)p;
        if ((p = PatchVtbl(sc3, 38, (void*)HkSetColorSpace)) != nullptr) g_origSetColorSpace = (SetColorSpaceFn)p;
        sc3->Release();
    }
    Log("swap chain %p hooked (queue %p)", (void*)sc, (void*)queue);
}

static HRESULT STDMETHODCALLTYPE HkCreateForHwnd(IDXGIFactory2* f, IUnknown* dev, HWND wnd, const DXGI_SWAP_CHAIN_DESC1* d,
                                                 const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs, IDXGIOutput* out, IDXGISwapChain1** sc) {
    HRESULT hr = g_origCreateForHwnd(f, dev, wnd, d, fs, out, sc);
    if (SUCCEEDED(hr) && sc && *sc) AddChain(*sc, dev);
    return hr;
}
static HRESULT STDMETHODCALLTYPE HkCreate(IDXGIFactory* f, IUnknown* dev, DXGI_SWAP_CHAIN_DESC* d, IDXGISwapChain** sc) {
    HRESULT hr = g_origCreate(f, dev, d, sc);
    if (SUCCEEDED(hr) && sc && *sc) AddChain(*sc, dev);
    return hr;
}

// ---- renderer -------------------------------------------------------------------------------------
struct Vtx { float x, y, u, v, r, g, b, a, mode; };
static const int kSlots = 4, kMaxVerts = 1024;

struct Slot {
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12Resource* vb = nullptr;
    Vtx* verts = nullptr;
    UINT64 fenceValue = 0;
};

static ID3D12Device*         g_dev = nullptr;
static ID3D12Fence*          g_fence = nullptr;
static UINT64                g_fenceValue = 0;
static HANDLE                g_fenceEvent = nullptr;
static ID3D12DescriptorHeap* g_rtvHeap = nullptr;
static ID3D12DescriptorHeap* g_srvHeap = nullptr;
static UINT                  g_rtvStep = 0;
static ID3D12RootSignature*  g_rootSig = nullptr;
static ID3D12PipelineState*  g_pso = nullptr;
static DXGI_FORMAT           g_psoFormat = DXGI_FORMAT_UNKNOWN;
static ID3DBlob*             g_vs = nullptr;
static ID3DBlob*             g_ps = nullptr;
static Slot                  g_slots[kSlots];
static UINT                  g_slotNext = 0;
static bool                  g_ready = false;
static SpeedoState*          g_state = nullptr;
static float                 g_nits = 203.f;
static float                 g_opacity = 1.f;
static float                 g_background = 1.f;
// Each cluster (0 speedometer with its condition bar, 1 tachometer) can be moved, resized and hidden
// in game with the number pad; the result is kept in hud.ini.
struct Layout { float dx, dy, scale; bool show; };      // dx, dy: shift in screen widths / heights
static Layout                g_lay[2] = {{0, 0, 1, true}, {0, 0, 1, true}};
// A look is one set of artwork with what goes with it. Look 0 is hud.bin (its settings are in hud.ini); the others are
// themes\<name>.bin with <name>.ini, loaded for the vehicle classes (the scanner's Type) that use them.
struct Look { bool ok; char name[24]; float needle[3], tachMax, tachRed, speedMax, background; bool led;   // background: 0..1, or -1 = hud.ini's
              int speedSteps; float numSize, numR, numAdv, num[3], numRed[3], speedRed; bool numShadow; };  // the speedometer's numbers
static bool                  g_sweep = true;       // hud.ini sweep: the needles swing to the end and back when you get in
static bool                  g_shiftLight = true;  // hud.ini shift_light: a row of lamps over the tachometer that fills towards the limit
static bool                  g_autoRange = true;   // hud.ini speed_range: auto = the dial's range follows the vehicle's top speed
static Look                  g_looks[kMaxLooks];
static int                   g_lookCount = 1;
static int                   g_classLook[64];      // per vehicle class: which look, 0 = hud.bin
static int                   g_ledMode = 0;        // hud.ini led: 0 auto (the theme decides), 1 on, 2 off
static float                 g_led[3] = {1.f, 0.157f, 0.118f};
static UINT                  g_srvStep = 0;
static ID3D12Resource*       g_atlasN[kMaxLooks];
static bool                  g_edit = false;
static int                   g_sel = 0;
static const char*           kLayName[2] = {"speedo", "tach"};

static const float kLampGreen[3] = {0.25f, 0.95f, 0.30f}, kLampAmber[3] = {1.f, 0.72f, 0.10f}, kLampRed[3] = {1.f, 0.16f, 0.10f};

static const char kShader[] = R"(
cbuffer C : register(b0) { float4 c0; float4 c1; float4 c2; };   // c0: vpW vpH hdrMode nits   c1: needleAngle arcFrac tachAngle unitsPerPixel   c2: needle rgb, tach unitsPerPixel
Texture2D T : register(t0);
SamplerState S : register(s0);
struct VI { float2 p : POSITION; float2 uv : TEXCOORD0; float4 col : COLOR0; float mode : TEXCOORD1; };
struct VO { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 col : COLOR0; float mode : TEXCOORD1; };

VO vs(VI i) {
    VO o;
    o.pos = float4(i.p.x / c0.x * 2 - 1, 1 - i.p.y / c0.y * 2, 0, 1);
    o.uv = i.uv; o.col = i.col; o.mode = i.mode;
    return o;
}

// sRGB-encoded colour -> what the back buffer wants (0: as is, 1: HDR10 PQ BT.2020, 2: linear)
float3 enc(float3 c) {
    if (c0.z < 0.5) return c;
    float3 l = pow(saturate(c), 2.2);
    if (c0.z > 1.5) return l;
    float3 r = float3(dot(l, float3(0.6274, 0.3293, 0.0433)), dot(l, float3(0.0691, 0.9195, 0.0114)), dot(l, float3(0.0164, 0.0880, 0.8956)));
    float3 y = pow(max(r * c0.w / 10000.0, 0), 0.1593017578125);
    return pow((0.8359375 + 18.8515625 * y) / (1 + 18.6875 * y), 78.84375);
}

float4 over(float4 dst, float3 rgb, float a) { return float4(rgb * a + dst.rgb * (1 - a), a + dst.a * (1 - a)); }

float needle(float2 p, float ang, float px, float grow) {
    float2 u = float2(cos(ang), -sin(ang));
    float2 n = float2(-u.y, u.x);
    float al = dot(p, u), ac = abs(dot(p, n));
    float t = saturate((al + 0.14) / 1.02);
    float w = lerp(0.0234, 0.0064, t) + grow;
    float d = max(ac - w, max(-0.14 - grow - al, al - 0.88 - grow));
    return saturate(0.5 - d / px);
}

float4 ps(VO i) : SV_Target {
    float3 rgb; float a;
    if (i.mode > 3.5) {                       // a round lamp; uv: 1 = its edge, the quad goes further out for the glow of a lit one (mode 5)
        float r = length(i.uv);
        bool lit = i.mode > 4.5;
        float core = saturate(0.5 - (r - 1) / max(fwidth(r), 0.0001));
        float glow = lit ? 0.5 * exp(-3.2 * max(r - 1, 0)) * saturate((2.4 - r) / 0.5) : 0;
        rgb = lit ? lerp(i.col.rgb + 0.45 * (1 - i.col.rgb), i.col.rgb, saturate(r * 1.2)) : i.col.rgb;
        a = max(core, glow) * i.col.a;
    } else if (i.mode > 2.5) {                // plain colour (the frame shown while arranging)
        rgb = i.col.rgb; a = i.col.a;
    } else if (i.mode < 0.5) {                // a piece of the atlas (premultiplied), tinted
        float4 t = T.Sample(S, i.uv);
        rgb = (t.a > 0.0001 ? t.rgb / t.a : float3(0, 0, 0)) * i.col.rgb;
        a = t.a * i.col.a;
    } else {                                  // the moving parts; uv = offset from the dial centre in dial radii
        float2 p = i.uv;
        bool tach = i.mode > 1.5;             // the tachometer: its own needle, no condition arc
        float px = tach ? c2.w : c1.w;
        float na = tach ? c1.z : c1.x;
        float4 acc = float4(0, 0, 0, 0);
        float r = length(p);
        float phi = degrees(atan2(-p.y, p.x));
        float top = -42 + 84 * c1.y;
        float dr = abs(r - 1.09) - 0.0213;
        float da = max(-42 - phi, phi - top) * 0.01745 * 1.09;
        float ca = saturate(0.5 - max(dr, da) / px) * step(0.004, c1.y) * (tach ? 0 : 1);
        float3 acol = c1.y > 0.5 ? float3(0.667, 0.902, 0.235) : (c1.y > 0.25 ? float3(0.941, 0.882, 0.157) : float3(0.922, 0.216, 0.176));
        acc = over(acc, acol, ca * 0.94);
        acc = over(acc, float3(0, 0, 0), needle(p - float2(0.012, 0.012), na, px * 6, 0.004) * 0.45);
        acc = over(acc, c2.rgb, needle(p, na, px, 0) * 0.98);
        acc = over(acc, float3(0.03, 0.03, 0.04), saturate(0.5 - (r - 0.117) / px));
        a = acc.a;
        rgb = a > 0.0001 ? acc.rgb / a : float3(0, 0, 0);
        a *= i.col.a;
    }
    return float4(enc(rgb) * a, a);
}
)";

static bool WaitFence(UINT64 value, DWORD ms) {
    if (g_fence->GetCompletedValue() >= value) return true;
    g_fence->SetEventOnCompletion(value, g_fenceEvent);
    return WaitForSingleObject(g_fenceEvent, ms) == WAIT_OBJECT_0;
}

static bool Init(ID3D12CommandQueue* queue) {
    HRESULT hr = queue->GetDevice(IID_PPV_ARGS(&g_dev));
    if (FAILED(hr)) { Log("GetDevice failed %08lX", hr); return false; }
    if (FAILED(g_dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence)))) return false;
    g_fenceEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr);

    D3D12_DESCRIPTOR_HEAP_DESC hd = {};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = kSlots;
    if (FAILED(g_dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&g_rtvHeap)))) return false;
    g_rtvStep = g_dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = kMaxLooks; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(g_dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&g_srvHeap)))) return false;
    g_srvStep = g_dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    D3D12_HEAP_PROPERTIES upload = {}; upload.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_HEAP_PROPERTIES def = {};    def.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC buf = {};
    buf.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; buf.Height = 1; buf.DepthOrArraySize = 1; buf.MipLevels = 1;
    buf.SampleDesc.Count = 1; buf.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    for (auto& s : g_slots) {
        if (FAILED(g_dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&s.alloc)))) return false;
        if (FAILED(g_dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, s.alloc, nullptr, IID_PPV_ARGS(&s.list)))) return false;
        s.list->Close();
        buf.Width = sizeof(Vtx) * kMaxVerts;
        if (FAILED(g_dev->CreateCommittedResource(&upload, D3D12_HEAP_FLAG_NONE, &buf, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&s.vb)))) return false;
        D3D12_RANGE none = {0, 0};
        if (FAILED(s.vb->Map(0, &none, (void**)&s.verts))) return false;
    }

    // artwork: raw premultiplied RGBA made by tools\make_hud_atlas.py, one texture per look
    auto loadLook = [&](int idx, const char* path) -> bool {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") != 0 || !f) { Log("%s not found", path); return false; }
    const size_t bytes = (size_t)kAtlasW * kAtlasH * 4;
    uint8_t* pixels = (uint8_t*)malloc(bytes + 1);
    size_t got = pixels ? fread(pixels, 1, bytes + 1, f) : 0;
    fclose(f);
    if (got != bytes) { Log("%s has the wrong size (artwork from another version of the mod?)", path); free(pixels); return false; }

    D3D12_RESOURCE_DESC td = {};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; td.Width = kAtlasW; td.Height = kAtlasH; td.DepthOrArraySize = 1;
    td.MipLevels = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1;
    if (FAILED(g_dev->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&g_atlasN[idx])))) { free(pixels); return false; }
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp; UINT64 total = 0;
    g_dev->GetCopyableFootprints(&td, 0, 1, 0, &fp, nullptr, nullptr, &total);
    ID3D12Resource* up = nullptr;
    buf.Width = total;
    if (FAILED(g_dev->CreateCommittedResource(&upload, D3D12_HEAP_FLAG_NONE, &buf, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&up)))) { free(pixels); return false; }
    uint8_t* dst = nullptr;
    up->Map(0, nullptr, (void**)&dst);
    for (int y = 0; y < kAtlasH; y++) memcpy(dst + fp.Offset + (size_t)y * fp.Footprint.RowPitch, pixels + (size_t)y * kAtlasW * 4, (size_t)kAtlasW * 4);
    up->Unmap(0, nullptr);
    free(pixels);

    Slot& s = g_slots[0];
    s.alloc->Reset();
    s.list->Reset(s.alloc, nullptr);
    D3D12_TEXTURE_COPY_LOCATION to = {}, from = {};
    to.pResource = g_atlasN[idx]; to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    from.pResource = up; from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; from.PlacedFootprint = fp;
    s.list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    D3D12_RESOURCE_BARRIER b = {};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = g_atlasN[idx];
    b.Transition.Subresource = 0; b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    s.list->ResourceBarrier(1, &b);
    s.list->Close();
    ID3D12CommandList* lists[] = {s.list};
    queue->ExecuteCommandLists(1, lists);
    queue->Signal(g_fence, ++g_fenceValue);
    s.fenceValue = g_fenceValue;
    bool done = WaitFence(g_fenceValue, 5000);
    up->Release();
    if (!done) { Log("artwork upload did not finish"); return false; }
    D3D12_CPU_DESCRIPTOR_HANDLE h = g_srvHeap->GetCPUDescriptorHandleForHeapStart();
    h.ptr += (SIZE_T)g_srvStep * idx;
    g_dev->CreateShaderResourceView(g_atlasN[idx], nullptr, h);
    return true;
    };
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%shud.bin", g_dir);
    if (!loadLook(0, path)) return false;

    ID3DBlob* err = nullptr;
    if (FAILED(D3DCompile(kShader, sizeof kShader - 1, "speedo", nullptr, nullptr, "vs", "vs_5_0", 0, 0, &g_vs, &err)) ||
        FAILED(D3DCompile(kShader, sizeof kShader - 1, "speedo", nullptr, nullptr, "ps", "ps_5_0", 0, 0, &g_ps, &err))) {
        Log("shader: %s", err ? (const char*)err->GetBufferPointer() : "compile failed");
        return false;
    }

    D3D12_DESCRIPTOR_RANGE range = {};
    range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; range.NumDescriptors = 1;
    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable.NumDescriptorRanges = 1; params[0].DescriptorTable.pDescriptorRanges = &range;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants.Num32BitValues = 12; params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_STATIC_SAMPLER_DESC samp = {};
    samp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    samp.AddressU = samp.AddressV = samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samp.MaxLOD = D3D12_FLOAT32_MAX; samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rs = {};
    rs.NumParameters = 2; rs.pParameters = params; rs.NumStaticSamplers = 1; rs.pStaticSamplers = &samp;
    rs.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ID3DBlob* sig = nullptr;
    if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err))) return false;
    hr = g_dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&g_rootSig));
    sig->Release();
    if (FAILED(hr)) return false;

    g_state = OpenSpeedoState();
    char ini[MAX_PATH];
    snprintf(ini, sizeof ini, "%shud.ini", g_dir);
    int nits = GetPrivateProfileIntA("hud", "nits", 203, ini);
    g_nits = (float)(nits < 80 ? 80 : nits > 1000 ? 1000 : nits);
    int op = GetPrivateProfileIntA("hud", "opacity", 100, ini);
    g_opacity = (op < 10 ? 10 : op > 100 ? 100 : op) / 100.f;
    for (int i = 0; i < 2; i++) {
        char key[32];
        snprintf(key, sizeof key, "%s_x", kLayName[i]);     g_lay[i].dx = (int)GetPrivateProfileIntA("hud", key, 0, ini) / 10000.f;
        snprintf(key, sizeof key, "%s_y", kLayName[i]);     g_lay[i].dy = (int)GetPrivateProfileIntA("hud", key, 0, ini) / 10000.f;
        snprintf(key, sizeof key, "%s_scale", kLayName[i]); g_lay[i].scale = GetPrivateProfileIntA("hud", key, 100, ini) / 100.f;
        if (g_lay[i].scale < 0.3f || g_lay[i].scale > 3.f) g_lay[i].scale = 1;
        g_lay[i].show = GetPrivateProfileIntA("hud", kLayName[i], 1, ini) != 0;
    }
    // what goes with a set of artwork: read from hud.ini for hud.bin, from themes\<name>.ini for a theme
    auto readLook = [&](Look& L, const char* file, bool theme) {
        char v[24];
        GetPrivateProfileStringA("hud", "needle", "F0E128", v, sizeof v, file);
        unsigned rgb = strtoul(v, nullptr, 16);
        L.needle[0] = ((rgb >> 16) & 0xFF) / 255.f; L.needle[1] = ((rgb >> 8) & 0xFF) / 255.f; L.needle[2] = (rgb & 0xFF) / 255.f;
        GetPrivateProfileStringA("hud", "tach_max", "8", v, sizeof v, file);    L.tachMax = (float)atof(v);
        GetPrivateProfileStringA("hud", "tach_red", "6.5", v, sizeof v, file);  L.tachRed = (float)atof(v);
        GetPrivateProfileStringA("hud", "speed_max", "160", v, sizeof v, file); L.speedMax = (float)atof(v);
        if (!(L.tachMax >= 2 && L.tachMax <= 20)) L.tachMax = 8;
        if (!(L.tachRed > 1 && L.tachRed < L.tachMax)) L.tachRed = L.tachMax * 0.8f;
        if (!(L.speedMax >= 40 && L.speedMax <= 400)) L.speedMax = 160;
        L.led = theme && GetPrivateProfileIntA("hud", "led", 0, file) != 0;
        auto num = [&](const char* key, const char* def) { GetPrivateProfileStringA("hud", key, def, v, sizeof v, file); return (float)atof(v); };
        auto col = [&](const char* key, const char* def, float* out) { GetPrivateProfileStringA("hud", key, def, v, sizeof v, file); unsigned c = strtoul(v, nullptr, 16);
                                                                       out[0] = ((c >> 16) & 0xFF) / 255.f; out[1] = ((c >> 8) & 0xFF) / 255.f; out[2] = (c & 0xFF) / 255.f; };
        // the defaults are those of hud.bin as shipped (the tuner look), whose settings file is the user's own hud.ini
        L.speedSteps = (int)num("speed_steps", "8"); if (L.speedSteps < 2 || L.speedSteps > 16) L.speedSteps = 8;
        L.numSize = num("num_size", "0.1612"); L.numR = num("num_r", "0.6346"); L.numAdv = num("num_advance", "0.568"); L.speedRed = num("speed_red", "0.8125");
        col("number", "AAE63C", L.num); col("number_red", "FF6E5F", L.numRed);
        L.numShadow = GetPrivateProfileIntA("hud", "number_shadow", 1, file) != 0;
        const int tb = theme ? GetPrivateProfileIntA("hud", "background", -1, file) : -1;   // a theme with a coloured face keeps it solid
        L.background = tb < 0 ? -1.f : (tb > 100 ? 100 : tb) / 100.f;
    };
    readLook(g_looks[0], ini, false);
    g_looks[0].ok = true; strcpy_s(g_looks[0].name, "hud.bin");
    char lm[8];
    g_sweep = GetPrivateProfileIntA("hud", "sweep", 1, ini) != 0;
    g_shiftLight = GetPrivateProfileIntA("hud", "shift_light", 1, ini) != 0;
    GetPrivateProfileStringA("hud", "speed_range", "auto", lm, sizeof lm, ini);
    g_autoRange = _stricmp(lm, "theme") != 0 && strcmp(lm, "0") != 0;
    GetPrivateProfileStringA("hud", "led", "auto", lm, sizeof lm, ini);
    g_ledMode = !_stricmp(lm, "on") || !strcmp(lm, "1") ? 1 : !_stricmp(lm, "off") || !strcmp(lm, "0") ? 2 : 0;
    char lc[16];
    GetPrivateProfileStringA("hud", "led_color", "FF281E", lc, sizeof lc, ini);
    unsigned lrgb = strtoul(lc, nullptr, 16);
    g_led[0] = ((lrgb >> 16) & 0xFF) / 255.f; g_led[1] = ((lrgb >> 8) & 0xFF) / 255.f; g_led[2] = (lrgb & 0xFF) / 255.f;
    // a theme per vehicle class: built-in choices, each can be changed with class_<number>=<theme> (class_<number>=none: hud.bin).
    // class_themes=0 turns it off: hud.bin for every vehicle.
    memset(g_classLook, 0, sizeof g_classLook);
    if (GetPrivateProfileIntA("hud", "class_themes", 1, ini) != 0) {
        static const struct { int cls; const char* theme; } kDefault[] = {{3, "sedan"}, {4, "suv"}, {5, "muscle"}, {6, "sport"}, {20, "truck"}, {29, "pickup"}};
        for (int c = 0; c < 64; c++) {
            char key[16], name[24] = "";
            for (const auto& d : kDefault) if (d.cls == c) strcpy_s(name, d.theme);
            snprintf(key, sizeof key, "class_%d", c);
            GetPrivateProfileStringA("hud", key, name, name, sizeof name, ini);
            if (!name[0] || !_stricmp(name, "none") || strpbrk(name, "\\/:.")) continue;
            int idx = -1;
            for (int k = 1; k < g_lookCount; k++) if (!_stricmp(g_looks[k].name, name)) idx = k;
            if (idx < 0 && g_lookCount < kMaxLooks) {
                idx = g_lookCount++;
                Look& L = g_looks[idx];
                strcpy_s(L.name, name);
                char file[MAX_PATH];
                snprintf(file, sizeof file, "%sthemes\\%s.bin", g_dir, name);
                L.ok = loadLook(idx, file);
                snprintf(file, sizeof file, "%sthemes\\%s.ini", g_dir, name);
                if (L.ok) readLook(L, file, true);
            }
            if (idx >= 0 && g_looks[idx].ok) g_classLook[c] = idx;
        }
    }
    Log("%d theme(s) loaded for vehicle classes", g_lookCount - 1);
    char e[4];
    if (GetEnvironmentVariableA("LARP_SPEEDO_EDIT", e, sizeof e)) { g_edit = true; g_sel = 1; }   // test bench only
    int bgop = GetPrivateProfileIntA("hud", "background", 100, ini);
    g_background = (bgop < 0 ? 0 : bgop > 100 ? 100 : bgop) / 100.f;
    Log("ready (HUD white %.0f nits in HDR)", g_nits);
    return g_state != nullptr;
}

// The pipeline is made on its own thread, never on the present thread: the driver can take seconds
// to compile it while the game is compiling its own shaders, and presents must not wait for that.
static volatile LONG g_psoBuilding = 0;
static DXGI_FORMAT   g_psoBuildFormat = DXGI_FORMAT_UNKNOWN;

static DWORD WINAPI BuildPso(LPVOID) {
    const DXGI_FORMAT fmt = g_psoBuildFormat;
    static const D3D12_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {};
    d.pRootSignature = g_rootSig;
    d.VS = {g_vs->GetBufferPointer(), g_vs->GetBufferSize()};
    d.PS = {g_ps->GetBufferPointer(), g_ps->GetBufferSize()};
    auto& rt = d.BlendState.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = D3D12_BLEND_ONE; rt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA; rt.BlendOp = D3D12_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D12_BLEND_ONE; rt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA; rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE;
    d.SampleMask = UINT_MAX;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.DepthClipEnable = TRUE;
    d.InputLayout = {il, 4};
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.NumRenderTargets = 1; d.RTVFormats[0] = fmt; d.SampleDesc.Count = 1;
    DWORD t0 = GetTickCount();
    ID3D12PipelineState* pso = nullptr;
    HRESULT hr = g_dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&pso));
    if (FAILED(hr)) { Log("pipeline for back buffer format %d failed %08lX: drawing is off for this run", (int)fmt, hr); g_failed = true; return 0; }
    AcquireSRWLockExclusive(&g_drawLock);          // no draw is in the middle of using the old one
    g_pso = pso;                                   // an older one (format change, rare) is left alive: lists in flight may use it
    g_psoFormat = fmt;
    ReleaseSRWLockExclusive(&g_drawLock);
    Log("pipeline made for back buffer format %d in %lu ms (off the present thread)", (int)fmt, GetTickCount() - t0);
    InterlockedExchange(&g_psoBuilding, 0);
    return 0;
}

// True when the pipeline for this format is ready; otherwise starts making it and returns false.
static bool EnsurePso(DXGI_FORMAT fmt) {
    if (g_pso && g_psoFormat == fmt) return true;
    if (InterlockedCompareExchange(&g_psoBuilding, 1, 0) == 0) {
        g_psoBuildFormat = fmt;
        HANDLE t = CreateThread(nullptr, 0, BuildPso, nullptr, 0, nullptr);
        if (t) CloseHandle(t); else InterlockedExchange(&g_psoBuilding, 0);
    }
    return false;
}
static int Quad(Vtx* v, int n, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                float r, float g, float b, float a, float mode) {
    if (n + 6 > kMaxVerts) return n;
    Vtx q[4] = {{x0, y0, u0, v0, r, g, b, a, mode}, {x1, y0, u1, v0, r, g, b, a, mode},
                {x0, y1, u0, v1, r, g, b, a, mode}, {x1, y1, u1, v1, r, g, b, a, mode}};
    v[n++] = q[0]; v[n++] = q[1]; v[n++] = q[2]; v[n++] = q[2]; v[n++] = q[1]; v[n++] = q[3];
    return n;
}

// Text from the atlas glyph row ("0123456789NESW"), centred on (cx, cy); fontH in pixels.
static int Text(Vtx* v, int n, const char* s, float cx, float cy, float fontH, float r, float g, float b, float a) {
    float total = 0;
    for (const char* p = s; *p; p++) total += fontH * (*p >= '0' && *p <= '9' ? 0.58f : 0.70f);
    float x = cx - total / 2;
    const float cellH = fontH * kGlyphH / kGlyphFont, cellW = cellH * kGlyphW / kGlyphH;
    for (const char* p = s; *p; p++) {
        int gi = *p >= '0' && *p <= '9' ? *p - '0' : *p == 'N' ? 10 : *p == 'E' ? 11 : *p == 'S' ? 12 : *p == 'W' ? 13 : *p == 'R' ? 14 : -1;
        const int gcol = gi < 14 ? gi : gi - 14, grow = gi < 14 ? kGlyphY : kGlyphY2;      // the first row holds 14, the rest are in a second row
        float adv = fontH * (*p >= '0' && *p <= '9' ? 0.58f : 0.70f);
        if (gi >= 0) {
            float gx = x + adv / 2 - cellW / 2;
            n = Quad(v, n, gx, cy - cellH / 2, gx + cellW, cy + cellH / 2,
                     (gcol * kGlyphW + 0.5f) / kAtlasW, (grow + 0.5f) / kAtlasH,
                     ((gcol + 1) * kGlyphW - 0.5f) / kAtlasW, (grow + kGlyphH - 0.5f) / kAtlasH, r, g, b, a, 0);
        }
        x += adv;
    }
    return n;
}

// A number in the theme's own digits, centred on (cx, cy). fontH is the type size; adv the width of a digit in type sizes.
static int Digits(Vtx* v, int n, const char* text, float cx, float cy, float fontH, float adv, float r, float g, float b, float a) {
    const int len = (int)strlen(text);
    const float cellW = fontH * kDigW / kDigFont, cellH = fontH * kDigH / kDigFont, step = fontH * adv;
    float x = cx - step * len / 2;
    for (int i = 0; i < len; i++, x += step) {
        const int d = text[i] - '0';
        if (d < 0 || d > 9) continue;
        const float gx = x + step / 2 - cellW / 2;
        n = Quad(v, n, gx, cy - cellH / 2, gx + cellW, cy + cellH / 2, (d * kDigW + 0.5f) / kAtlasW, (kDigY + 0.5f) / kAtlasH,
                 ((d + 1) * kDigW - 0.5f) / kAtlasW, (kDigY + kDigH - 0.5f) / kAtlasH, r, g, b, a, 0);
    }
    return n;
}

// A seven-segment LED readout: its window, every segment faintly (unlit), then the lit digits. h is the window's height on screen.
static int Led(Vtx* v, int n, const char* text, int digits, float cx, float cy, float h, float a) {
    const float sc = h / kLedH, winW = (float)(kLedW + (digits - 1) * kLedAdv + 2 * kLedPad);
    const float x0 = cx - winW * sc / 2, y0 = cy - h / 2, wu = digits == 1 ? 0.f : (float)kLedWin3X;
    n = Quad(v, n, x0, y0, x0 + winW * sc, y0 + h, wu / kAtlasW, (float)kLedWinY / kAtlasH, (wu + winW) / kAtlasW, (float)(kLedWinY + kLedH) / kAtlasH, 1, 1, 1, a, 0);
    const int len = (int)strlen(text);
    for (int i = 0; i < digits; i++) {
        const char ch = i >= digits - len ? text[i - (digits - len)] : ' ';
        const int cell = ch >= '0' && ch <= '9' ? ch - '0' : ch == 'R' ? 10 : ch == 'N' ? 11 : -1;
        const float dx = x0 + (kLedPad + i * kLedAdv) * sc;
        for (int pass = 0; pass < 2; pass++) {
            const int c = pass ? cell : 12;
            if (c < 0) continue;
            n = Quad(v, n, dx, y0, dx + kLedW * sc, y0 + h, (c * kLedW + 0.5f) / kAtlasW, (kLedY + 0.5f) / kAtlasH,
                     ((c + 1) * kLedW - 0.5f) / kAtlasW, (kLedY + kLedH - 0.5f) / kAtlasH, g_led[0], g_led[1], g_led[2], a * (pass ? 1.f : 0.10f), 0);
        }
    }
    return n;
}

static double Qpc() {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)freq.QuadPart;
}

static void SaveLayout() {
    char ini[MAX_PATH], key[32], val[32];
    snprintf(ini, sizeof ini, "%shud.ini", g_dir);
    for (int i = 0; i < 2; i++) {
        snprintf(key, sizeof key, "%s_x", kLayName[i]);     snprintf(val, sizeof val, "%d", (int)lroundf(g_lay[i].dx * 10000)); WritePrivateProfileStringA("hud", key, val, ini);
        snprintf(key, sizeof key, "%s_y", kLayName[i]);     snprintf(val, sizeof val, "%d", (int)lroundf(g_lay[i].dy * 10000)); WritePrivateProfileStringA("hud", key, val, ini);
        snprintf(key, sizeof key, "%s_scale", kLayName[i]); snprintf(val, sizeof val, "%d", (int)lroundf(g_lay[i].scale * 100)); WritePrivateProfileStringA("hud", key, val, ini);
        WritePrivateProfileStringA("hud", kLayName[i], g_lay[i].show ? "1" : "0", ini);
    }
    Log("layout saved: speedo %+.3f %+.3f x%.2f %s, tach %+.3f %+.3f x%.2f %s", g_lay[0].dx, g_lay[0].dy, g_lay[0].scale, g_lay[0].show ? "on" : "off",
        g_lay[1].dx, g_lay[1].dy, g_lay[1].scale, g_lay[1].show ? "on" : "off");
}

// Number pad, only while the game window is in front:
//   *  arrange on / off (saved when turned off)      /  next cluster
//   8 4 6 2  move      + -  bigger / smaller      5  back to its default      0  show / hide the cluster
static void EditKeys(float dt) {
    static bool was[6];
    static const int once[6] = {VK_MULTIPLY, VK_DIVIDE, VK_NUMPAD5, VK_NUMPAD0, 0, 0};
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid != GetCurrentProcessId()) return;
    bool hit[4];
    for (int i = 0; i < 4; i++) { bool d = (GetAsyncKeyState(once[i]) & 0x8000) != 0; hit[i] = d && !was[i]; was[i] = d; }
    if (hit[0]) { g_edit = !g_edit; if (!g_edit) SaveLayout(); }
    if (!g_edit) return;
    if (hit[1]) g_sel ^= 1;
    Layout& l = g_lay[g_sel];
    if (hit[2]) { l.dx = 0; l.dy = 0; l.scale = 1; }
    if (hit[3]) l.show = !l.show;
    auto down = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    const float move = 0.12f * dt, grow = 0.6f * dt;
    if (down(VK_NUMPAD4)) l.dx -= move;
    if (down(VK_NUMPAD6)) l.dx += move;
    if (down(VK_NUMPAD8)) l.dy -= move * 16.f / 9.f;
    if (down(VK_NUMPAD2)) l.dy += move * 16.f / 9.f;
    if (down(VK_ADD)) l.scale *= 1 + grow;
    if (down(VK_SUBTRACT)) l.scale /= 1 + grow;
    l.scale = l.scale < 0.3f ? 0.3f : l.scale > 3.f ? 3.f : l.scale;
    l.dx = l.dx < -1 ? -1 : l.dx > 1 ? 1 : l.dx;
    l.dy = l.dy < -1 ? -1 : l.dy > 1 ? 1 : l.dy;
}

static void Draw(IDXGISwapChain* sc) {
    Chain c;
    if (!FindChain(sc, &c)) return;
    if (!g_ready) {
        if (!Init(c.queue)) { g_failed = true; Log("setup failed: drawing is off for this run"); return; }
        g_ready = true;
    }
    if (!g_pso) {                              // get it made early, while the game is still loading
        DXGI_SWAP_CHAIN_DESC scd;
        if (SUCCEEDED(sc->GetDesc(&scd))) EnsurePso(scd.BufferDesc.Format);
    }
    SpeedoState* st = g_state;
    DWORD nowMs = GetTickCount();
    st->rendererTick = nowMs;

    // ---- animation: per present, so it is as smooth as the picture itself ----
    static double last = 0;
    static float pos = 0, vel = 0, alpha = 0, cond = 1;
    double now = Qpc();
    float dt = last > 0 ? (float)(now - last) : 0.f;
    last = now;
    if (dt > 0.05f) dt = 0.05f;

    DWORD age = nowMs - st->scriptTick;
    bool want = st->magic == kSpeedoMagic && st->inCar && age < 700;
    EditKeys(dt);
    // the start-up sweep: when the player gets in, both needles swing to the end of the scale and back, as a real cluster's
    // self-test does. sw is how far along the scale that puts them (0..1); a needle never reads less than its real value.
    static uint32_t seenEnter = st->entered;
    static float sweepT = 99.f;
    if (st->entered != seenEnter) { seenEnter = st->entered; if (g_sweep && st->magic == kSpeedoMagic) sweepT = 0; }
    sweepT += dt;
    float sw = 0;
    {
        const float wait = 0.18f, up = 0.50f, hold = 0.06f, down = 0.62f;
        auto ease = [](float x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); };
        const float t = sweepT - wait;
        if (t > 0 && t < up + hold + down) sw = t < up ? ease(t / up) : t < up + hold ? 1.f : 1.f - ease((t - up - hold) / down);
    }
    alpha += (want || g_edit ? dt : -dt) / 0.2f;       // while arranging, the dials show on foot too
    if (alpha > 1) alpha = 1;
    if (alpha <= 0) { alpha = 0; pos = 0; vel = 0; return; }

    float ahead = (age > 150 ? 150 : age) / 1000.f;                  // predict between script updates
    float target = want ? st->mph + st->mphRate * ahead : pos;
    if (target < 0) target = 0;
    const float w = 14.f;                                            // critically damped spring
    vel += (w * w * (target - pos) - 2.f * w * vel) * dt;
    pos += vel * dt;
    if (pos < 0) { pos = 0; vel = 0; }
    if (want) cond += (st->condition - cond) * (dt * 6.f > 1.f ? 1.f : dt * 6.f);

    // ---- tachometer ----
    // rpm as a share of the dial (0..1 = 0..8000). The game's own value is used when the script has
    // one (st->rpm: 0 idle .. 1 limit); otherwise it is worked out from speed with a six-gear model.
    static float rpmPos = 0.1f, rpmVel = 0;
    static int gear = 1;
    // idle sits at 800 rpm on the theme's scale; the rev limit a third of the way into its red zone
    const int vc = (int)st->vehClass - 1;
    static int look = 0;                              // kept while the dials fade out after getting out
    if (want) look = vc >= 0 && vc < 64 ? g_classLook[vc] : 0;
    const Look& L = g_looks[look];
    const bool led = g_ledMode == 1 || (g_ledMode == 0 && L.led);
    const float bgOp = L.background >= 0 ? L.background : g_background;
    // The speedometer's range: the theme's own, or with speed_range=auto the smallest whole step that leaves the vehicle's
    // top speed (the game's estimate) a little room. The marks stay where they are; only the numbers change.
    static float range = 160;
    if (want) {
        range = L.speedMax;
        if (g_autoRange && st->topMph > 15.f) {
            static const float kStep[] = {5, 10, 15, 20, 25, 30, 40, 50};
            for (float stp : kStep) if (L.speedSteps * stp >= st->topMph * 1.08f) { range = L.speedSteps * stp; break; }
        }
    }
    const float shown = pos > range ? range : pos;
    const float tMax = L.tachMax, tRed = L.tachRed;
    const float kIdle = (tMax <= 4 ? 0.6f : 0.8f) / tMax, kShift = (tRed + (tMax - tRed) * 0.33f) / tMax;
    float rpmTarget = kIdle;
    bool gearKnown = false;
    int shownGear = 0;
    if (want && st->rpm >= 0) {
        rpmTarget = kIdle + (st->rpm > 1 ? 1 : st->rpm) * (kShift - kIdle);
        shownGear = st->gear;
        gearKnown = (shownGear >= 1 && shownGear <= 9) || shownGear == -1;                    // -1: reverse
        gear = shownGear >= 1 ? (shownGear > 6 ? 6 : shownGear) : 1;      // so the simulation carries on from here if the value goes away
    } else if (want) {
        static const float top[6] = {32, 55, 80, 106, 133, 170};     // mph at the shift point in each gear
        float load = st->mphRate / 9.f;                              // how hard it is accelerating, 0..1
        load = load < 0 ? 0 : load > 1 ? 1 : load;
        float ratio = pos / top[gear - 1];
        if (gear < 6 && ratio > 0.55f + 0.45f * load) gear++;        // easy driving shifts early
        else if (gear > 1 && pos / top[gear - 2] < 0.42f + 0.30f * load) gear--;
        rpmTarget = kShift * pos / top[gear - 1];
        if (gear == 1 && pos > 0.5f) { float slip = kIdle + 0.22f * load; if (rpmTarget < slip) rpmTarget = slip; }   // pulling away
        if (rpmTarget < kIdle) rpmTarget = kIdle;
        if (rpmTarget > kShift + 0.04f) rpmTarget = kShift + 0.04f;
        gearKnown = true;
        shownGear = gear;
    } else { gear = 1; }
    const float wr = 16.f;
    rpmVel += (wr * wr * (rpmTarget - rpmPos) - 2.f * wr * rpmVel) * dt;
    rpmPos += rpmVel * dt;
    if (rpmPos < 0) { rpmPos = 0; rpmVel = 0; }
    if (rpmPos > 1) { rpmPos = 1; rpmVel = 0; }

    // ---- the frame ----
    IDXGISwapChain3* sc3 = nullptr;
    if (FAILED(sc->QueryInterface(IID_PPV_ARGS(&sc3)))) return;
    UINT index = sc3->GetCurrentBackBufferIndex();
    sc3->Release();
    ID3D12Resource* back = nullptr;
    if (FAILED(sc->GetBuffer(index, IID_PPV_ARGS(&back)))) return;
    D3D12_RESOURCE_DESC bd = back->GetDesc();
    if (!EnsurePso(bd.Format)) { back->Release(); return; }

    Slot& s = g_slots[g_slotNext++ % kSlots];
    if (!WaitFence(s.fenceValue, 200)) { back->Release(); return; }

    const float W = (float)bd.Width, H = (float)bd.Height;
    // default places: speedometer bottom right, tachometer to its left; each then shifted and scaled about its own bottom edge
    const float ch0 = kDialH * H, cw0 = ch0 * kAtlasW / kFaceH;
    const float bx0 = W - cw0 - kMarginX * W, bottom = H - kMarginY * H;
    const float ch = ch0 * g_lay[0].scale, cw = ch * kAtlasW / kFaceH;
    const float x0 = bx0 + ch0 * 0.5f - ch * 0.5f + g_lay[0].dx * W, y0 = bottom - ch + g_lay[0].dy * H;   // the dial's centre line stays put when resized
    const float cx = x0 + ch * 0.5f, cy = y0 + ch * 0.5f, R = 0.47f * ch;

    const float baseAlpha = alpha * g_opacity;        // hud.ini: opacity
    const float shownAlpha = baseAlpha * (g_lay[0].show ? 1.f : g_edit ? 0.3f : 0.f);
    const float tachAlpha = baseAlpha * (g_lay[1].show ? 1.f : g_edit ? 0.3f : 0.f);
    int n = 0;
    Vtx* v = s.verts;
    if (shownAlpha > 0) {
    if (bgOp > 0.004f)
        n = Quad(v, n, x0, y0, x0 + cw, y0 + ch, 0, 0, 1, (float)kFaceH / kAtlasH, 1, 1, 1, shownAlpha * bgOp, 0);
    n = Quad(v, n, x0, y0, x0 + cw, y0 + ch, 0, (float)kMarksY / kAtlasH, 1, (float)(kMarksY + kFaceH) / kAtlasH, 1, 1, 1, shownAlpha, 0);
    for (int i = 0; i <= L.speedSteps; i++) {           // the numbers round the dial, in the theme's own digits
        char t[8]; snprintf(t, sizeof t, "%d", (int)lroundf(range * i / L.speedSteps));
        const float a = (225.f - 270.f * i / L.speedSteps) * 0.01745329f, nx = cx + R * L.numR * cosf(a), ny = cy - R * L.numR * sinf(a);
        const bool red = (float)i / L.speedSteps >= L.speedRed - 0.001f;
        const float* c = red ? L.numRed : L.num;
        const float so = 0.0045f * R;
        if (L.numShadow) n = Digits(v, n, t, nx + so, ny + so, R * L.numSize, L.numAdv, 0, 0, 0, 0.6f * shownAlpha);
        n = Digits(v, n, t, nx, ny, R * L.numSize, L.numAdv, c[0], c[1], c[2], shownAlpha);
    }
    n = Quad(v, n, x0, y0, x0 + cw, y0 + ch, (x0 - cx) / R, (y0 - cy) / R, (x0 + cw - cx) / R, (y0 + ch - cy) / R, 1, 1, 1, shownAlpha, 1);
    }
    const float th0 = kTachScale * ch0, th = th0 * g_lay[1].scale, Rt = 0.47f * th;
    const float tcx = bx0 - th0 * 0.93f + th0 * 0.5f + g_lay[1].dx * W, tx0 = tcx - th * 0.5f, ty0 = bottom - th + g_lay[1].dy * H, tcy = ty0 + th * 0.5f;
    if (tachAlpha > 0) {
        const float tv0 = (float)kTachY / kAtlasH, tv1 = (float)(kTachY + kTach) / kAtlasH;
        if (bgOp > 0.004f)
            n = Quad(v, n, tx0, ty0, tx0 + th, ty0 + th, 0, tv0, 0.5f, tv1, 1, 1, 1, tachAlpha * bgOp, 0);
        n = Quad(v, n, tx0, ty0, tx0 + th, ty0 + th, 0.5f, tv0, 1, tv1, 1, 1, 1, tachAlpha, 0);
        n = Quad(v, n, tx0, ty0, tx0 + th, ty0 + th, (tx0 - tcx) / Rt, (ty0 - tcy) / Rt, (tx0 + th - tcx) / Rt, (ty0 + th - tcy) / Rt, 1, 1, 1, tachAlpha, 2);
        if (g_shiftLight) {
            // the shift light: seven lamps in an arc over the dial, lit one after another over the last third of the revs
            // (green, amber, red); at the limit all of them flash red. The sweep lights them too.
            float rev = (rpmPos - kIdle) / (kShift - kIdle);
            const bool limit = want && rev >= 0.965f && sw < 0.01f;
            if (sw > rev) rev = sw;
            const bool flashOn = fmod(now, 0.14) < 0.07;
            const float d = 0.044f * Rt;
            for (int i = 0; i < 7; i++) {
                const float a = (117.f - 9.f * i) * 0.01745329f, lx = tcx + 1.13f * Rt * cosf(a), ly = tcy - 1.13f * Rt * sinf(a);
                const bool on = limit ? flashOn : rev >= 0.62f + 0.05f * i;
                const float* c = limit || i >= 5 ? kLampRed : i >= 3 ? kLampAmber : kLampGreen;
                if (on) n = Quad(v, n, lx - 2.4f * d, ly - 2.4f * d, lx + 2.4f * d, ly + 2.4f * d, -2.4f, -2.4f, 2.4f, 2.4f, c[0], c[1], c[2], tachAlpha, 5);
                else    n = Quad(v, n, lx - 1.2f * d, ly - 1.2f * d, lx + 1.2f * d, ly + 1.2f * d, -1.2f, -1.2f, 1.2f, 1.2f, 0.05f, 0.05f, 0.06f, tachAlpha * (0.30f + 0.45f * bgOp), 4);
            }
        }
        if (gearKnown) {
            // the game holds reverse while the car stands on the brake: that reads as N, and as R once it moves
            char g[2] = {shownGear == -1 ? (st->mph < 1.5f ? 'N' : 'R') : (char)('0' + shownGear), 0};
            const float gh = 0.11f * th, goff = 0.0015f * H;
            if (led) n = Led(v, n, g, 1, tcx, tcy + 0.40f * Rt, 0.34f * Rt, tachAlpha);
            else {
            n = Text(v, n, g, tcx + goff, tcy + 0.36f * Rt + goff, gh, 0, 0, 0, 0.56f * tachAlpha);
            n = Text(v, n, g, tcx, tcy + 0.36f * Rt, gh, 1, 1, 1, tachAlpha);
            }
        }
    }
    if (shownAlpha > 0) {
    char num[8];
    snprintf(num, sizeof num, "%d", (int)lroundf(pos));
    const float numH = 0.070f * ch, off = 0.0015f * H;
    if (led) n = Led(v, n, num, 3, cx, cy + 0.27f * R, 0.24f * R, shownAlpha);
    else {
    n = Text(v, n, num, cx + off, cy + 0.26f * R + off, numH, 0, 0, 0, 0.56f * shownAlpha);
    n = Text(v, n, num, cx, cy + 0.26f * R, numH, 1, 1, 1, shownAlpha);
    }
    char head[8];
    memcpy(head, st->heading, sizeof head);
    head[7] = 0;
    n = Text(v, n, head, cx, cy + 0.50f * R, 0.060f * ch, 1.0f, 0.745f, 0.157f, shownAlpha);
    }
    if (g_edit) {                              // a frame round the cluster being arranged
        const float fx0 = g_sel ? tx0 : x0, fy0 = g_sel ? ty0 : y0, fx1 = g_sel ? tx0 + th : x0 + cw, fy1 = g_sel ? ty0 + th : y0 + ch;
        const float t = H * 0.003f < 2 ? 2 : H * 0.003f;
        n = Quad(v, n, fx0, fy0, fx1, fy0 + t, 0, 0, 0, 0, 1, 0.8f, 0.1f, 0.9f * alpha, 3);
        n = Quad(v, n, fx0, fy1 - t, fx1, fy1, 0, 0, 0, 0, 1, 0.8f, 0.1f, 0.9f * alpha, 3);
        n = Quad(v, n, fx0, fy0, fx0 + t, fy1, 0, 0, 0, 0, 1, 0.8f, 0.1f, 0.9f * alpha, 3);
        n = Quad(v, n, fx1 - t, fy0, fx1, fy1, 0, 0, 0, 0, 1, 0.8f, 0.1f, 0.9f * alpha, 3);
    }

    const bool hdr = c.colorSpace == (UINT)DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
    const bool srgbTarget = bd.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || bd.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    const float shownFrac = shown / range > sw ? shown / range : sw, rpmFrac = rpmPos > sw ? rpmPos : sw;
    const float angle = (225.f - 270.f * shownFrac) * 0.01745329f;
    float consts[12] = {W, H, hdr ? 1.f : srgbTarget ? 2.f : 0.f, g_nits,
                        angle, cond < 0 ? 0 : cond > 1 ? 1 : cond, (225.f - 270.f * rpmFrac) * 0.01745329f, 1.f / R,
                        L.needle[0], L.needle[1], L.needle[2], 1.f / Rt};

    s.alloc->Reset();
    s.list->Reset(s.alloc, g_pso);
    D3D12_RESOURCE_BARRIER b = {};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = back;
    b.Transition.Subresource = 0; b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    s.list->ResourceBarrier(1, &b);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = g_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += (SIZE_T)g_rtvStep * (UINT)(&s - g_slots);
    g_dev->CreateRenderTargetView(back, nullptr, rtv);
    s.list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    D3D12_VIEWPORT vp = {0, 0, W, H, 0, 1};
    D3D12_RECT sr = {0, 0, (LONG)bd.Width, (LONG)bd.Height};
    s.list->RSSetViewports(1, &vp);
    s.list->RSSetScissorRects(1, &sr);
    s.list->SetGraphicsRootSignature(g_rootSig);
    s.list->SetDescriptorHeaps(1, &g_srvHeap);
    D3D12_GPU_DESCRIPTOR_HANDLE tex = g_srvHeap->GetGPUDescriptorHandleForHeapStart();
    tex.ptr += (UINT64)g_srvStep * look;
    s.list->SetGraphicsRootDescriptorTable(0, tex);
    s.list->SetGraphicsRoot32BitConstants(1, 12, consts, 0);
    D3D12_VERTEX_BUFFER_VIEW vbv = {s.vb->GetGPUVirtualAddress(), (UINT)(sizeof(Vtx) * n), sizeof(Vtx)};
    s.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    s.list->IASetVertexBuffers(0, 1, &vbv);
    s.list->DrawInstanced(n, 1, 0, 0);
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    s.list->ResourceBarrier(1, &b);
    s.list->Close();
    ID3D12CommandList* lists[] = {s.list};
    c.queue->ExecuteCommandLists(1, lists);
    c.queue->Signal(g_fence, ++g_fenceValue);
    s.fenceValue = g_fenceValue;
    back->Release();

    static bool first = true;
    if (first) { first = false; Log("drawing: %ux%u, format %d, %s", (UINT)bd.Width, bd.Height, (int)bd.Format, hdr ? "HDR10" : "SDR"); }
}

// ---- start ----------------------------------------------------------------------------------------
static DWORD WINAPI Start(LPVOID) {
    IDXGIFactory2* f = nullptr;
    HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&f));
    if (FAILED(hr)) { Log("no DXGI factory (%08lX): nothing hooked", hr); return 0; }
    void* p;
    if ((p = PatchVtbl(f, 15, (void*)HkCreateForHwnd)) != nullptr) g_origCreateForHwnd = (CreateForHwndFn)p;
    if ((p = PatchVtbl(f, 10, (void*)HkCreate)) != nullptr) g_origCreate = (CreateFn)p;
    f->Release();
    Log("SpeedoHUD loaded: waiting for the game's swap chain");
    return 0;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        // stay loaded: the hooks point into this module
        HMODULE pin;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCSTR)&DllMain, &pin);
        GetModuleFileNameA(module, g_dir, sizeof g_dir);
        char* slash = strrchr(g_dir, '\\');
        char path[MAX_PATH];
        // the files are beside this DLL (mods\speedo, where Speedometer.asi loads it from), or, as up to 1.0.8,
        // in speedo\ below it (loose in mods, loaded by the runner)
        if (slash) {
            slash[1] = 0;
            snprintf(path, sizeof path, "%shud.bin", g_dir);
            if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) strcpy_s(slash + 1, g_dir + sizeof g_dir - (slash + 1), "speedo\\");
        }
        snprintf(path, sizeof path, "%shud.log", g_dir);
        DeleteFileA(path);
        HANDLE t = CreateThread(nullptr, 0, Start, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
