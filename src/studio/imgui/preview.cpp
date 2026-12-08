#include "shell.hpp"

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {

using Microsoft::WRL::ComPtr;

struct Preview {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain> swap;
    ComPtr<ID3D11RenderTargetView> target;
    UINT width = 0;
    UINT height = 0;
    bool resized = false;
    bool minimized = false;
    float dpi = 0;
    reskate::studio::imgui_ui::Shell shell;

    bool initialize(HWND window) {
        DXGI_SWAP_CHAIN_DESC desc{};
        desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.OutputWindow = window;
        desc.Windowed = TRUE;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        auto create = [&](D3D_DRIVER_TYPE driver) {
            return D3D11CreateDeviceAndSwapChain(nullptr, driver, nullptr, 0, nullptr, 0,
                D3D11_SDK_VERSION, &desc, swap.ReleaseAndGetAddressOf(),
                device.ReleaseAndGetAddressOf(), nullptr, context.ReleaseAndGetAddressOf());
        };
        return SUCCEEDED(create(D3D_DRIVER_TYPE_HARDWARE)) ||
               SUCCEEDED(create(D3D_DRIVER_TYPE_WARP));
    }

    bool draw(HWND window) {
        if (resized) {
            context->OMSetRenderTargets(0, nullptr, nullptr);
            target.Reset();
            if (FAILED(swap->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0))) {
                return false;
            }
            resized = false;
        }
        if (!target) {
            ComPtr<ID3D11Texture2D> back_buffer;
            if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(back_buffer.GetAddressOf()))) ||
                FAILED(device->CreateRenderTargetView(back_buffer.Get(), nullptr, target.GetAddressOf()))) {
                return false;
            }
        }
        const float scale = GetDpiForWindow(window) / 96.0f;
        if (dpi != scale) {
            dpi = scale;
            ImGui_ImplDX11_InvalidateDeviceObjects();
            shell.load_fonts(dpi);
        }
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        shell.draw(dpi);
        ImGui::Render();
        constexpr float clear[]{18/255.0f, 18/255.0f, 19/255.0f, 1.0f};
        context->OMSetRenderTargets(1, target.GetAddressOf(), nullptr);
        context->ClearRenderTargetView(target.Get(), clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        const HRESULT displayed = swap->Present(1, 0);
        if (displayed == DXGI_STATUS_OCCLUDED) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
        }
        return SUCCEEDED(displayed);
    }
};

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* preview = reinterpret_cast<Preview*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam)) {
        return 1;
    }
    switch (message) {
    case WM_SIZE:
        if (preview) {
            preview->minimized = wparam == SIZE_MINIMIZED;
            if (!preview->minimized) {
                preview->width = LOWORD(lparam);
                preview->height = HIWORD(lparam);
                preview->resized = preview->width != 0 && preview->height != 0;
            }
        }
        return 0;
    case WM_DPICHANGED: {
        const auto& rect = *reinterpret_cast<const RECT*>(lparam);
        SetWindowPos(window, nullptr, rect.left, rect.top, rect.right - rect.left,
                     rect.bottom - rect.top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto& limits = *reinterpret_cast<MINMAXINFO*>(lparam);
        const UINT dpi = GetDpiForWindow(window);
        limits.ptMinTrackSize = {MulDiv(805, dpi ? dpi : 96, 96), MulDiv(625, dpi ? dpi : 96, 96)};
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    ImGui_ImplWin32_EnableDpiAwareness();
    constexpr wchar_t window_class[] = L"ReSkateStudioPreview";
    WNDCLASSW wc{};
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.lpszClassName = window_class;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&wc)) {
        return 1;
    }

    constexpr DWORD style = WS_OVERLAPPEDWINDOW;
    const UINT dpi = GetDpiForSystem();
    RECT rect{0, 0, MulDiv(1180, dpi, 96), MulDiv(700, dpi, 96)};
    AdjustWindowRectExForDpi(&rect, style, FALSE, 0, dpi);
    Preview preview;
    HWND window = CreateWindowW(window_class, L"ReSkate Studio - ImGui Preview", style,
        CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
        nullptr, nullptr, instance, &preview);
    if (!window) {
        return 1;
    }
    if (!preview.initialize(window)) {
        DestroyWindow(window);
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    const bool platform_ready = ImGui_ImplWin32_Init(window);
    const bool renderer_ready = platform_ready &&
        ImGui_ImplDX11_Init(preview.device.Get(), preview.context.Get());
    int result = renderer_ready ? 0 : 1;
    if (renderer_ready) {
        ShowWindow(window, show);
        bool running = true;
        while (running) {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    running = false;
                    break;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (!running) {
                break;
            }
            if (preview.minimized) {
                WaitMessage();
            } else if (!preview.draw(window)) {
                result = 1;
                break;
            }
        }
        ImGui_ImplDX11_Shutdown();
    }
    if (platform_ready) {
        ImGui_ImplWin32_Shutdown();
    }
    ImGui::DestroyContext();
    if (IsWindow(window)) {
        DestroyWindow(window);
    }
    return result;
}
