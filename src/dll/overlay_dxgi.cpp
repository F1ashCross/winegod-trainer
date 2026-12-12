#include "dll/overlay_dxgi.h"

#include <Windows.h>
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <MinHook.h>

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_dx12.h>

#include <atomic>
#include <mutex>
#include <vector>

#include "dll/game_hooks.h"
#include "dll/overlay_ui.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace winegod::overlay {

namespace {

constexpr UINT kMsgCheatTick = WM_APP + 0x55;

enum class BackendKind {
    None,
    D3D11,
    D3D12,
};

using FnPresent = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags);
using FnResizeBuffers = HRESULT(STDMETHODCALLTYPE*)(
    IDXGISwapChain* pSwapChain, UINT BufferCount, UINT Width, UINT Height,
    DXGI_FORMAT NewFormat, UINT SwapChainFlags);
using FnExecuteCommandLists = void(STDMETHODCALLTYPE*)(
    ID3D12CommandQueue* pQueue, UINT NumCommandLists, ID3D12CommandList* const* ppCommandLists);

std::mutex g_renderMutex;
BackendKind g_backend = BackendKind::None;
bool g_imguiInitialized = false;
HWND g_hWnd = nullptr;
WNDPROC g_origWndProc = nullptr;

std::atomic<bool> g_tickPosted{false};
ULONGLONG g_lastTickPostMs = 0;

// Hook targets & originals
void* g_targetPresent = nullptr;
void* g_targetResizeBuffers = nullptr;
void* g_targetExecCmdLists = nullptr;

FnPresent             g_origPresent = nullptr;
FnResizeBuffers       g_origResizeBuffers = nullptr;
FnExecuteCommandLists g_origExecCmdLists = nullptr;

// D3D11 resources
ID3D11Device*           g_d3d11Device = nullptr;
ID3D11DeviceContext*    g_d3d11Context = nullptr;
ID3D11RenderTargetView* g_d3d11Rtv = nullptr;

// D3D12 resources
struct D3D12FrameCtx {
    ID3D12CommandAllocator*     allocator = nullptr;
    ID3D12Resource*             backBuffer = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle{};
};

std::atomic<ID3D12CommandQueue*> g_capturedD3D12Queue{nullptr};
ID3D12Device*              g_d3d12Device = nullptr;
ID3D12CommandQueue*        g_d3d12Queue = nullptr;
ID3D12DescriptorHeap*      g_d3d12RtvHeap = nullptr;
ID3D12DescriptorHeap*      g_d3d12SrvHeap = nullptr;
ID3D12GraphicsCommandList* g_d3d12CmdList = nullptr;
ID3D12Fence*               g_d3d12Fence = nullptr;
HANDLE                     g_d3d12FenceEvent = nullptr;
UINT64                     g_d3d12FenceValue = 0;
std::vector<D3D12FrameCtx> g_d3d12Frames;

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

void PostGameThreadTickIfNeeded(bool urgent) noexcept {
    if (!g_hWnd || !IsWindow(g_hWnd)) {
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (!urgent && (now - g_lastTickPostMs) < 100) {
        return;
    }
    bool expected = false;
    if (g_tickPosted.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        g_lastTickPostMs = now;
        if (!PostMessageW(g_hWnd, kMsgCheatTick, 0, 0)) {
            g_tickPosted.store(false, std::memory_order_release);
        }
    }
}

bool IsMouseMessage(UINT msg) noexcept {
    switch (msg) {
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_MBUTTONDBLCLK:
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
        return true;
    default:
        return false;
    }
}

bool IsKeyMessage(UINT msg) noexcept {
    return msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYDOWN ||
           msg == WM_SYSKEYUP || msg == WM_CHAR;
}

LRESULT CALLBACK HookedWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == kMsgCheatTick) {
        g_tickPosted.store(false, std::memory_order_release);
        cheats::OnGameThreadTick();
        return 0;
    }

    if (msg == WM_KEYDOWN && ((lParam & (1LL << 30)) == 0)) {
        if (wParam == VK_INSERT) {
            ui::ToggleOverlayVisible();
            return 0;
        }
        if (wParam == VK_F1) {
            cheats::ToggleInfiniteCoin();
            PostGameThreadTickIfNeeded(true);
            return 0;
        }
        if (wParam == VK_F2) {
            cheats::ToggleSuperIcicle();
            PostGameThreadTickIfNeeded(true);
            return 0;
        }
        if (wParam == VK_F3) {
            cheats::TriggerKnockoutBoss666();
            PostGameThreadTickIfNeeded(true);
            return 0;
        }
        if (wParam == VK_F4) {
            cheats::ToggleThousandCups();
            PostGameThreadTickIfNeeded(true);
            return 0;
        }
        if (wParam == VK_F5) {
            cheats::TriggerMjMode();
            PostGameThreadTickIfNeeded(true);
            return 0;
        }
        if (wParam == VK_F6) {
            cheats::CycleGameSpeed();
            return 0;
        }
        if (wParam == VK_F7) {
            cheats::PlayerSoberUp();
            PostGameThreadTickIfNeeded(true);
            return 0;
        }
        if (wParam == VK_F8) {
            cheats::ToggleGlassEsp();
            PostGameThreadTickIfNeeded(true);
            return 0;
        }
    }

    if (ui::IsOverlayVisible() && g_imguiInitialized) {
        ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam);
        if (ImGui::GetCurrentContext() != nullptr) {
            const ImGuiIO& io = ImGui::GetIO();
            if (IsMouseMessage(msg) && io.WantCaptureMouse) {
                return 1;
            }
            if (IsKeyMessage(msg) && io.WantCaptureKeyboard) {
                return 1;
            }
        }
    }

    return CallWindowProcW(g_origWndProc, hWnd, msg, wParam, lParam);
}

void InstallWndProcHook(HWND hWnd) {
    if (!hWnd || g_hWnd == hWnd) {
        return;
    }
    if (g_hWnd && g_origWndProc) {
        SetWindowLongPtrW(g_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
        g_origWndProc = nullptr;
    }
    g_hWnd = hWnd;
    g_origWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HookedWndProc)));
}

// --- D3D11 helpers ---
bool CreateD3D11RenderTarget(IDXGISwapChain* pSwapChain) {
    SafeRelease(g_d3d11Rtv);
    ID3D11Texture2D* backBuffer = nullptr;
    if (FAILED(pSwapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer))) || !backBuffer) {
        return false;
    }
    const HRESULT hr = g_d3d11Device->CreateRenderTargetView(backBuffer, nullptr, &g_d3d11Rtv);
    backBuffer->Release();
    return SUCCEEDED(hr) && g_d3d11Rtv != nullptr;
}

bool InitD3D11Backend(IDXGISwapChain* pSwapChain) {
    if (FAILED(pSwapChain->GetDevice(IID_PPV_ARGS(&g_d3d11Device))) || !g_d3d11Device) {
        return false;
    }
    g_d3d11Device->GetImmediateContext(&g_d3d11Context);
    if (!g_d3d11Context) {
        SafeRelease(g_d3d11Device);
        return false;
    }

    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(pSwapChain->GetDesc(&desc)) || !desc.OutputWindow) {
        SafeRelease(g_d3d11Context);
        SafeRelease(g_d3d11Device);
        return false;
    }

    if (!CreateD3D11RenderTarget(pSwapChain)) {
        SafeRelease(g_d3d11Context);
        SafeRelease(g_d3d11Device);
        return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ui::SetupStyleAndFonts();

    if (!ImGui_ImplWin32_Init(desc.OutputWindow) ||
        !ImGui_ImplDX11_Init(g_d3d11Device, g_d3d11Context)) {
        ImGui::DestroyContext();
        SafeRelease(g_d3d11Rtv);
        SafeRelease(g_d3d11Context);
        SafeRelease(g_d3d11Device);
        return false;
    }

    InstallWndProcHook(desc.OutputWindow);
    g_backend = BackendKind::D3D11;
    g_imguiInitialized = true;
    return true;
}

void RenderD3D11Frame(IDXGISwapChain* pSwapChain) {
    if (!g_d3d11Rtv && !CreateD3D11RenderTarget(pSwapChain)) {
        return;
    }

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::GetIO().MouseDrawCursor = ui::IsOverlayVisible();
    ImGui::NewFrame();

    ui::RenderOverlay("D3D11");

    ImGui::Render();
    g_d3d11Context->OMSetRenderTargets(1, &g_d3d11Rtv, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}

// --- D3D12 helpers ---
void WaitD3D12GpuIdle() {
    if (!g_d3d12Queue || !g_d3d12Fence || !g_d3d12FenceEvent) {
        return;
    }
    const UINT64 val = ++g_d3d12FenceValue;
    if (SUCCEEDED(g_d3d12Queue->Signal(g_d3d12Fence, val))) {
        if (g_d3d12Fence->GetCompletedValue() < val) {
            g_d3d12Fence->SetEventOnCompletion(val, g_d3d12FenceEvent);
            WaitForSingleObject(g_d3d12FenceEvent, 2000);
        }
    }
}

void ReleaseD3D12BackBuffers() {
    WaitD3D12GpuIdle();
    for (auto& f : g_d3d12Frames) {
        SafeRelease(f.backBuffer);
        SafeRelease(f.allocator);
    }
    g_d3d12Frames.clear();
    SafeRelease(g_d3d12RtvHeap);
}

bool CreateD3D12BackBuffers(IDXGISwapChain3* pSwapChain3) {
    ReleaseD3D12BackBuffers();
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(pSwapChain3->GetDesc(&desc)) || desc.BufferCount == 0) {
        return false;
    }

    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
    rtvDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = desc.BufferCount;
    rtvDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(g_d3d12Device->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&g_d3d12RtvHeap)))) {
        return false;
    }

    const UINT rtvStep = g_d3d12Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_CPU_DESCRIPTOR_HANDLE rtvStart = g_d3d12RtvHeap->GetCPUDescriptorHandleForHeapStart();

    g_d3d12Frames.resize(desc.BufferCount);
    for (UINT i = 0; i < desc.BufferCount; ++i) {
        if (FAILED(g_d3d12Device->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g_d3d12Frames[i].allocator)))) {
            ReleaseD3D12BackBuffers();
            return false;
        }
        if (FAILED(pSwapChain3->GetBuffer(i, IID_PPV_ARGS(&g_d3d12Frames[i].backBuffer)))) {
            ReleaseD3D12BackBuffers();
            return false;
        }
        D3D12_CPU_DESCRIPTOR_HANDLE h = rtvStart;
        h.ptr += static_cast<SIZE_T>(i) * rtvStep;
        g_d3d12Frames[i].rtvHandle = h;
        g_d3d12Device->CreateRenderTargetView(g_d3d12Frames[i].backBuffer, nullptr, h);
    }
    return true;
}

bool InitD3D12Backend(IDXGISwapChain* pSwapChain) {
    ID3D12CommandQueue* capturedQueue = g_capturedD3D12Queue.load(std::memory_order_acquire);
    if (!capturedQueue) {
        return false; // Wait until ExecuteCommandLists captures the game's direct queue
    }

    IDXGISwapChain3* pSwapChain3 = nullptr;
    if (FAILED(pSwapChain->QueryInterface(IID_PPV_ARGS(&pSwapChain3))) || !pSwapChain3) {
        return false;
    }

    ID3D12Device* dev = nullptr;
    if (FAILED(pSwapChain3->GetDevice(IID_PPV_ARGS(&dev))) || !dev) {
        pSwapChain3->Release();
        return false;
    }

    // Verify captured queue belongs to this D3D12 device
    ID3D12Device* queueDev = nullptr;
    if (FAILED(capturedQueue->GetDevice(IID_PPV_ARGS(&queueDev))) || queueDev != dev) {
        SafeRelease(queueDev);
        dev->Release();
        pSwapChain3->Release();
        return false;
    }
    queueDev->Release();

    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(pSwapChain3->GetDesc(&desc)) || !desc.OutputWindow || desc.BufferCount == 0) {
        dev->Release();
        pSwapChain3->Release();
        return false;
    }

    g_d3d12Device = dev;
    g_d3d12Queue  = capturedQueue;
    g_d3d12Queue->AddRef();

    auto cleanup = [&]() {
        ReleaseD3D12BackBuffers();
        SafeRelease(g_d3d12CmdList);
        SafeRelease(g_d3d12SrvHeap);
        SafeRelease(g_d3d12Fence);
        if (g_d3d12FenceEvent) {
            CloseHandle(g_d3d12FenceEvent);
            g_d3d12FenceEvent = nullptr;
        }
        SafeRelease(g_d3d12Queue);
        SafeRelease(g_d3d12Device);
        pSwapChain3->Release();
    };

    D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
    srvDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors = 4;
    srvDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(g_d3d12Device->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&g_d3d12SrvHeap)))) {
        cleanup();
        return false;
    }

    if (FAILED(g_d3d12Device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_d3d12Fence)))) {
        cleanup();
        return false;
    }
    g_d3d12FenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_d3d12FenceEvent) {
        cleanup();
        return false;
    }

    if (!CreateD3D12BackBuffers(pSwapChain3)) {
        cleanup();
        return false;
    }

    if (FAILED(g_d3d12Device->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_d3d12Frames[0].allocator,
            nullptr, IID_PPV_ARGS(&g_d3d12CmdList)))) {
        cleanup();
        return false;
    }
    g_d3d12CmdList->Close();

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ui::SetupStyleAndFonts();

    if (!ImGui_ImplWin32_Init(desc.OutputWindow) ||
        !ImGui_ImplDX12_Init(
            g_d3d12Device,
            static_cast<int>(desc.BufferCount),
            desc.BufferDesc.Format,
            g_d3d12SrvHeap,
            g_d3d12SrvHeap->GetCPUDescriptorHandleForHeapStart(),
            g_d3d12SrvHeap->GetGPUDescriptorHandleForHeapStart())) {
        ImGui::DestroyContext();
        cleanup();
        return false;
    }

    InstallWndProcHook(desc.OutputWindow);
    pSwapChain3->Release();
    g_backend = BackendKind::D3D12;
    g_imguiInitialized = true;
    return true;
}

void RenderD3D12Frame(IDXGISwapChain* pSwapChain) {
    IDXGISwapChain3* pSwapChain3 = nullptr;
    if (FAILED(pSwapChain->QueryInterface(IID_PPV_ARGS(&pSwapChain3))) || !pSwapChain3) {
        return;
    }

    if (g_d3d12Frames.empty() && !CreateD3D12BackBuffers(pSwapChain3)) {
        pSwapChain3->Release();
        return;
    }

    const UINT idx = pSwapChain3->GetCurrentBackBufferIndex();
    pSwapChain3->Release();
    if (idx >= g_d3d12Frames.size()) {
        return;
    }

    auto& frame = g_d3d12Frames[idx];
    ImGui_ImplDX12_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::GetIO().MouseDrawCursor = ui::IsOverlayVisible();
    ImGui::NewFrame();

    ui::RenderOverlay("D3D12");

    ImGui::Render();

    WaitD3D12GpuIdle();
    if (FAILED(frame.allocator->Reset())) {
        return;
    }
    if (FAILED(g_d3d12CmdList->Reset(frame.allocator, nullptr))) {
        return;
    }

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags                  = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource   = frame.backBuffer;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
    g_d3d12CmdList->ResourceBarrier(1, &barrier);

    g_d3d12CmdList->OMSetRenderTargets(1, &frame.rtvHandle, FALSE, nullptr);
    g_d3d12CmdList->SetDescriptorHeaps(1, &g_d3d12SrvHeap);
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), g_d3d12CmdList);

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
    g_d3d12CmdList->ResourceBarrier(1, &barrier);
    g_d3d12CmdList->Close();

    ID3D12CommandList* lists[] = { g_d3d12CmdList };
    g_origExecCmdLists(g_d3d12Queue, 1, lists);
}

void STDMETHODCALLTYPE HookedExecuteCommandLists(
    ID3D12CommandQueue* pQueue, UINT NumCommandLists, ID3D12CommandList* const* ppCommandLists) {
    if (pQueue && g_capturedD3D12Queue.load(std::memory_order_relaxed) == nullptr) {
        if (pQueue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
            g_capturedD3D12Queue.store(pQueue, std::memory_order_release);
        }
    }
    g_origExecCmdLists(pQueue, NumCommandLists, ppCommandLists);
}

HRESULT STDMETHODCALLTYPE HookedPresent(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags) {
    {
        std::lock_guard<std::mutex> lock(g_renderMutex);
        if (!g_imguiInitialized) {
            if (!InitD3D11Backend(pSwapChain)) {
                InitD3D12Backend(pSwapChain);
            }
        }

        if (g_imguiInitialized) {
            const auto& cfg = cheats::Config();
            const bool urgent = cfg.reqApplyCoinNow.load(std::memory_order_relaxed) ||
                                cfg.reqSyncPlayerMaxNow.load(std::memory_order_relaxed) ||
                                cfg.reqKnockoutBossNow.load(std::memory_order_relaxed) ||
                                cfg.reqApplyMjModeNow.load(std::memory_order_relaxed);
            PostGameThreadTickIfNeeded(urgent);

            if (g_backend == BackendKind::D3D11) {
                RenderD3D11Frame(pSwapChain);
            } else if (g_backend == BackendKind::D3D12) {
                RenderD3D12Frame(pSwapChain);
            }
        }
    }
    return g_origPresent(pSwapChain, SyncInterval, Flags);
}

HRESULT STDMETHODCALLTYPE HookedResizeBuffers(
    IDXGISwapChain* pSwapChain, UINT BufferCount, UINT Width, UINT Height,
    DXGI_FORMAT NewFormat, UINT SwapChainFlags) {
    {
        std::lock_guard<std::mutex> lock(g_renderMutex);
        if (g_backend == BackendKind::D3D11) {
            SafeRelease(g_d3d11Rtv);
        } else if (g_backend == BackendKind::D3D12) {
            ReleaseD3D12BackBuffers();
        }
    }
    return g_origResizeBuffers(pSwapChain, BufferCount, Width, Height, NewFormat, SwapChainFlags);
}

bool ResolveDxgiVtableTargets() {
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = DefWindowProcW;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"WineGodDummyDxgiClass";
    RegisterClassExW(&wc);

    HWND dummyWnd = CreateWindowExW(
        0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW,
        0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
    if (!dummyWnd) {
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return false;
    }

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount       = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage       = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow      = dummyWnd;
    sd.SampleDesc.Count  = 1;
    sd.Windowed          = TRUE;
    sd.SwapEffect        = DXGI_SWAP_EFFECT_DISCARD;

    ID3D11Device*        dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain*      sc  = nullptr;
    D3D_FEATURE_LEVEL    fl  = D3D_FEATURE_LEVEL_11_0;

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, &fl, &ctx);
    if (FAILED(hr)) {
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
            nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, &fl, &ctx);
    }

    if (SUCCEEDED(hr) && sc) {
        void** vtbl = *reinterpret_cast<void***>(sc);
        g_targetPresent       = vtbl[8];
        g_targetResizeBuffers = vtbl[13];
    }

    SafeRelease(sc);
    SafeRelease(ctx);
    SafeRelease(dev);
    DestroyWindow(dummyWnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    // Optional D3D12 ExecuteCommandLists probe (only if d3d12.dll can create a device).
    if (GetModuleHandleW(L"d3d12.dll") != nullptr) {
        ID3D12Device* d12 = nullptr;
        if (SUCCEEDED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&d12))) && d12) {
            D3D12_COMMAND_QUEUE_DESC qd{};
            qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            ID3D12CommandQueue* q = nullptr;
            if (SUCCEEDED(d12->CreateCommandQueue(&qd, IID_PPV_ARGS(&q))) && q) {
                void** qVtbl = *reinterpret_cast<void***>(q);
                g_targetExecCmdLists = qVtbl[10];
                q->Release();
            }
            d12->Release();
        }
    }

    return g_targetPresent != nullptr && g_targetResizeBuffers != nullptr;
}

} // namespace

bool Initialize() {
    if (!ResolveDxgiVtableTargets()) {
        return false;
    }

    bool cPresent = false, cResize = false, cExec = false;
    bool ePresent = false, eResize = false, eExec = false;

    auto rollback = [&]() {
        if (eExec)    MH_DisableHook(g_targetExecCmdLists);
        if (eResize)  MH_DisableHook(g_targetResizeBuffers);
        if (ePresent) MH_DisableHook(g_targetPresent);
        if (cExec)    MH_RemoveHook(g_targetExecCmdLists);
        if (cResize)  MH_RemoveHook(g_targetResizeBuffers);
        if (cPresent) MH_RemoveHook(g_targetPresent);
    };

    if (MH_CreateHook(g_targetPresent, &HookedPresent,
                      reinterpret_cast<void**>(&g_origPresent)) != MH_OK) {
        rollback();
        return false;
    }
    cPresent = true;

    if (MH_CreateHook(g_targetResizeBuffers, &HookedResizeBuffers,
                      reinterpret_cast<void**>(&g_origResizeBuffers)) != MH_OK) {
        rollback();
        return false;
    }
    cResize = true;

    if (g_targetExecCmdLists) {
        if (MH_CreateHook(g_targetExecCmdLists, &HookedExecuteCommandLists,
                          reinterpret_cast<void**>(&g_origExecCmdLists)) == MH_OK) {
            cExec = true;
        }
    }

    if (MH_EnableHook(g_targetPresent) != MH_OK) {
        rollback();
        return false;
    }
    ePresent = true;

    if (MH_EnableHook(g_targetResizeBuffers) != MH_OK) {
        rollback();
        return false;
    }
    eResize = true;

    if (cExec) {
        if (MH_EnableHook(g_targetExecCmdLists) == MH_OK) {
            eExec = true;
        } else {
            MH_RemoveHook(g_targetExecCmdLists);
            cExec = false;
        }
    }

    return true;
}

void Shutdown() {
    if (g_targetExecCmdLists)  MH_DisableHook(g_targetExecCmdLists);
    if (g_targetResizeBuffers) MH_DisableHook(g_targetResizeBuffers);
    if (g_targetPresent)       MH_DisableHook(g_targetPresent);

    std::lock_guard<std::mutex> lock(g_renderMutex);
    if (g_hWnd && g_origWndProc) {
        SetWindowLongPtrW(g_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
        g_origWndProc = nullptr;
    }
    if (g_imguiInitialized) {
        if (g_backend == BackendKind::D3D11) {
            ImGui_ImplDX11_Shutdown();
        } else if (g_backend == BackendKind::D3D12) {
            WaitD3D12GpuIdle();
            ImGui_ImplDX12_Shutdown();
        }
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        g_imguiInitialized = false;
    }

    SafeRelease(g_d3d11Rtv);
    SafeRelease(g_d3d11Context);
    SafeRelease(g_d3d11Device);

    ReleaseD3D12BackBuffers();
    SafeRelease(g_d3d12CmdList);
    SafeRelease(g_d3d12SrvHeap);
    SafeRelease(g_d3d12Fence);
    if (g_d3d12FenceEvent) {
        CloseHandle(g_d3d12FenceEvent);
        g_d3d12FenceEvent = nullptr;
    }
    SafeRelease(g_d3d12Queue);
    SafeRelease(g_d3d12Device);
    g_backend = BackendKind::None;
}

} // namespace winegod::overlay
