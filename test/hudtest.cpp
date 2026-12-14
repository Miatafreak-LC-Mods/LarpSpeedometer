// Test bench for SpeedoHUD.dll: a small D3D12 window that behaves like the game's present loop.
// Loads the DLL, creates a swap chain the way larp does (CreateSwapChainForHwnd, R10G10B10A2),
// feeds a fake speed through the shared state, presents some frames, then reads the last frame
// back and writes it as raw R10G10B10A2 to <out>. Prints D3D12 debug-layer messages if the layer
// is installed.   hudtest.exe <SpeedoHUD.dll> <out.raw> [hdr]
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <cstdio>
#include <cstring>
#include "../src/SpeedoShared.h"
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dxguid.lib")

#define CHECK(x) do { HRESULT _hr = (x); if (FAILED(_hr)) { printf("FAILED %s: %08lX\n", #x, _hr); return 1; } } while (0)

// LARP_TEST_FOREIGN=1: acts like another mod's overlay that hooks Present on top of the DLL's hook, after which the
// game makes one more swap chain (what happened with VISE in the game).
typedef HRESULT (STDMETHODCALLTYPE* PresentFn)(IDXGISwapChain*, UINT, UINT);
static PresentFn g_prevPresent = nullptr;
static int g_foreignCalls = 0;
static HRESULT STDMETHODCALLTYPE ForeignPresent(IDXGISwapChain* sc, UINT a, UINT b) { g_foreignCalls++; return g_prevPresent(sc, a, b); }

int main(int argc, char** argv) {
    SetEnvironmentVariableA("LARP_SPEEDO_STATE", "Local\\LarpSpeedoStateTest");
    if (argc < 3) return 2;
    bool hdr = argc > 3 && !strcmp(argv[3], "hdr");
    const UINT W = 1920, H = 1080;

    ID3D12Debug* dbg = nullptr;
    bool layer = SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dbg)));
    if (layer) dbg->EnableDebugLayer();
    printf("debug layer: %s\n", layer ? "on" : "not installed");

    if (!LoadLibraryA(argv[1])) { printf("LoadLibrary failed %lu\n", GetLastError()); return 1; }
    Sleep(500);     // its hook thread

    WNDCLASSA wc = {}; wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(nullptr); wc.lpszClassName = "hudtest";
    RegisterClassA(&wc);
    HWND wnd = CreateWindowA("hudtest", "hudtest", WS_POPUP, 0, 0, W, H, nullptr, nullptr, wc.hInstance, nullptr);

    ID3D12Device* dev; CHECK(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)));
    D3D12_COMMAND_QUEUE_DESC qd = {}; qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ID3D12CommandQueue* queue; CHECK(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)));
    IDXGIFactory4* fac; CHECK(CreateDXGIFactory2(0, IID_PPV_ARGS(&fac)));
    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Width = W; sd.Height = H; sd.Format = DXGI_FORMAT_R10G10B10A2_UNORM; sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 3; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    IDXGISwapChain1* sc1; CHECK(fac->CreateSwapChainForHwnd(queue, wnd, &sd, nullptr, nullptr, &sc1));
    IDXGISwapChain3* sc; CHECK(sc1->QueryInterface(IID_PPV_ARGS(&sc)));
    if (getenv("LARP_TEST_FOREIGN")) {
        void** vt = *(void***)sc; DWORD old;
        VirtualProtect(&vt[8], sizeof(void*), PAGE_READWRITE, &old);
        g_prevPresent = (PresentFn)vt[8]; vt[8] = (void*)ForeignPresent;
        VirtualProtect(&vt[8], sizeof(void*), old, &old);
        HWND wnd2 = CreateWindowA("hudtest", "hudtest2", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
        DXGI_SWAP_CHAIN_DESC1 sd2 = sd; sd2.Width = 64; sd2.Height = 64;
        IDXGISwapChain1* extra; CHECK(fac->CreateSwapChainForHwnd(queue, wnd2, &sd2, nullptr, nullptr, &extra));
        printf("foreign Present hook on top, second swap chain made\n"); fflush(stdout);
    }
    if (hdr) printf("SetColorSpace1(HDR10): %08lX\n", sc->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020));

    ID3D12CommandAllocator* alloc; CHECK(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc)));
    ID3D12GraphicsCommandList* list; CHECK(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr, IID_PPV_ARGS(&list)));
    list->Close();
    ID3D12Fence* fence; CHECK(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    HANDLE ev = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    UINT64 fv = 0;
    D3D12_DESCRIPTOR_HEAP_DESC hd = {}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = 1;
    ID3D12DescriptorHeap* heap; CHECK(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap)));
    auto flush = [&] { queue->Signal(fence, ++fv); fence->SetEventOnCompletion(fv, ev); WaitForSingleObject(ev, 5000); };

    SpeedoState* st = OpenSpeedoState();
    if (!st) { printf("no shared state\n"); return 1; }
    st->magic = kSpeedoMagic; st->inCar = 1; st->mph = 67; st->mphRate = 6; st->condition = 0.72f; st->rpm = 1.0f; st->gear = 4;
    { char c[8]; if (GetEnvironmentVariableA("LARP_TEST_CLASS", c, sizeof c)) st->vehClass = atoi(c) + 1;
      if (GetEnvironmentVariableA("LARP_TEST_TOP", c, sizeof c)) st->topMph = (float)atof(c);
      if (GetEnvironmentVariableA("LARP_TEST_MPH", c, sizeof c)) st->mph = (float)atof(c);
      if (GetEnvironmentVariableA("LARP_TEST_RPM", c, sizeof c)) st->rpm = (float)atof(c); }
    int frames = 90, enterAt = -1;
    { char c[8]; if (GetEnvironmentVariableA("LARP_TEST_FRAMES", c, sizeof c)) frames = atoi(c);
      if (GetEnvironmentVariableA("LARP_TEST_ENTER", c, sizeof c)) enterAt = atoi(c); }
    strcpy_s(st->heading, "NE");

    UINT lastIndex = 0;
    for (int frame = 0; frame < frames; frame++) {
        if (frame == enterAt) st->entered++;
        st->scriptTick = GetTickCount();
        UINT i = sc->GetCurrentBackBufferIndex();
        ID3D12Resource* back; CHECK(sc->GetBuffer(i, IID_PPV_ARGS(&back)));
        alloc->Reset(); list->Reset(alloc, nullptr);
        D3D12_RESOURCE_BARRIER b = {}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = back;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT; b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        list->ResourceBarrier(1, &b);
        auto rtv = heap->GetCPUDescriptorHandleForHeapStart();
        dev->CreateRenderTargetView(back, nullptr, rtv);
        const float grey[4] = {0.35f, 0.38f, 0.42f, 1};
        list->ClearRenderTargetView(rtv, grey, 0, nullptr);
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET; b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        list->ResourceBarrier(1, &b);
        list->Close();
        ID3D12CommandList* l[] = {list};
        queue->ExecuteCommandLists(1, l);
        back->Release();
        lastIndex = i;
        CHECK(sc->Present(0, 0));
        flush();
        Sleep(8);
    }
    printf("renderer alive: %s\n", GetTickCount() - st->rendererTick < 1000 ? "yes" : "NO");

    // read the last presented buffer back (flip-sequential keeps it)
    ID3D12Resource* back; CHECK(sc->GetBuffer(lastIndex, IID_PPV_ARGS(&back)));
    D3D12_RESOURCE_DESC bd = back->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp; UINT64 total;
    dev->GetCopyableFootprints(&bd, 0, 1, 0, &fp, nullptr, nullptr, &total);
    D3D12_HEAP_PROPERTIES rb = {}; rb.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC buf = {}; buf.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; buf.Width = total; buf.Height = 1;
    buf.DepthOrArraySize = 1; buf.MipLevels = 1; buf.SampleDesc.Count = 1; buf.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource* read; CHECK(dev->CreateCommittedResource(&rb, D3D12_HEAP_FLAG_NONE, &buf, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&read)));
    alloc->Reset(); list->Reset(alloc, nullptr);
    D3D12_RESOURCE_BARRIER b = {}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = back;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT; b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    list->ResourceBarrier(1, &b);
    D3D12_TEXTURE_COPY_LOCATION src = {}, dst = {};
    src.pResource = back; src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.pResource = read; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint = fp;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE; b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    list->ResourceBarrier(1, &b);
    list->Close();
    ID3D12CommandList* l[] = {list};
    queue->ExecuteCommandLists(1, l);
    flush();
    uint8_t* p; CHECK(read->Map(0, nullptr, (void**)&p));
    FILE* f; fopen_s(&f, argv[2], "wb");
    for (UINT y = 0; y < H; y++) fwrite(p + fp.Offset + (size_t)y * fp.Footprint.RowPitch, 4, W, f);
    fclose(f);
    printf("wrote %ux%u\n", W, H);

    ID3D12InfoQueue* iq = nullptr;
    if (SUCCEEDED(dev->QueryInterface(IID_PPV_ARGS(&iq)))) {
        UINT64 n = iq->GetNumStoredMessages();
        printf("debug messages: %llu\n", n);
        for (UINT64 i = 0; i < n && i < 20; i++) {
            SIZE_T len = 0; iq->GetMessage(i, nullptr, &len);
            D3D12_MESSAGE* m = (D3D12_MESSAGE*)malloc(len);
            iq->GetMessage(i, m, &len);
            printf("  [%d] %s\n", (int)m->Severity, m->pDescription);
            free(m);
        }
    }
    printf("device removed reason: %08lX\n", dev->GetDeviceRemovedReason());
    if (g_prevPresent) printf("foreign hook calls: %d (no runaway)\n", g_foreignCalls);
    return 0;
}
