#include "mesh_viewport.hpp"

#include <commctrl.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <DirectXMath.h>
#include <dxgi1_4.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace reskate::studio {
namespace {

using Microsoft::WRL::ComPtr;
using namespace DirectX;

constexpr UINT buffer_count = 2;
constexpr auto color_format = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr auto depth_format = DXGI_FORMAT_D32_FLOAT;

void check(HRESULT result, const char* operation) {
    if (FAILED(result)) {
        throw std::runtime_error(operation);
    }
}

struct Vertex {
    XMFLOAT3 position;
    float light;
};

constexpr char shader[] = R"(
cbuffer Camera : register(b0) { row_major float4x4 transform; };
struct Input { float3 position : POSITION; float light : LIGHT; };
struct Output { float4 position : SV_POSITION; float light : LIGHT; };
Output vs(Input input) {
    Output output;
    output.position = mul(float4(input.position, 1.0), transform);
    output.light = input.light;
    return output;
}
float4 ps(Output input) : SV_TARGET {
    return float4(float3(0.42, 0.72, 0.90) * input.light, 1.0);
}
)";

ComPtr<ID3DBlob> compile_shader(const char* entry, const char* profile) {
    ComPtr<ID3DBlob> bytecode;
    check(D3DCompile(shader, sizeof(shader) - 1, nullptr, nullptr, nullptr, entry, profile,
                     D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &bytecode, nullptr), "Compile viewport shader");
    return bytecode;
}

D3D12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE type) {
    D3D12_HEAP_PROPERTIES properties{};
    properties.Type = type;
    properties.CreationNodeMask = properties.VisibleNodeMask = 1;
    return properties;
}

}  // namespace

struct MeshViewport::Renderer {
    Renderer() {
        check(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)), "Create DXGI factory");
        if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
            ComPtr<IDXGIAdapter> warp;
            check(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)), "Find Direct3D software adapter");
            check(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)),
                  "Create Direct3D 12 device");
        }
        D3D12_COMMAND_QUEUE_DESC queue_desc{};
        queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        check(device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue)), "Create command queue");
        check(device->CreateCommandAllocator(queue_desc.Type, IID_PPV_ARGS(&allocator)), "Create command allocator");
        check(device->CreateCommandList(0, queue_desc.Type, allocator.Get(), nullptr, IID_PPV_ARGS(&commands)),
              "Create command list");
        check(commands->Close(), "Close command list");
        check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "Create GPU fence");

        D3D12_DESCRIPTOR_HEAP_DESC descriptors{};
        descriptors.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        descriptors.NumDescriptors = buffer_count;
        check(device->CreateDescriptorHeap(&descriptors, IID_PPV_ARGS(&targets)), "Create render target descriptors");
        target_stride = device->GetDescriptorHandleIncrementSize(descriptors.Type);
        descriptors.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        descriptors.NumDescriptors = 1;
        check(device->CreateDescriptorHeap(&descriptors, IID_PPV_ARGS(&depth_target)), "Create depth descriptor");

        D3D12_ROOT_PARAMETER camera{};
        camera.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        camera.Constants.Num32BitValues = 16;
        camera.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_ROOT_SIGNATURE_DESC signature{};
        signature.NumParameters = 1;
        signature.pParameters = &camera;
        signature.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        ComPtr<ID3DBlob> serialized;
        check(D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &serialized, nullptr),
              "Serialize viewport root signature");
        check(device->CreateRootSignature(0, serialized->GetBufferPointer(), serialized->GetBufferSize(),
                                          IID_PPV_ARGS(&root)), "Create viewport root signature");

        const auto vs = compile_shader("vs", "vs_5_0");
        const auto ps = compile_shader("ps", "ps_5_0");
        const D3D12_INPUT_ELEMENT_DESC layout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"LIGHT", 0, DXGI_FORMAT_R32_FLOAT, 0, offsetof(Vertex, light), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};
        state.pRootSignature = root.Get();
        state.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        state.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        state.InputLayout = {layout, 2};
        auto& blend = state.BlendState.RenderTarget[0];
        blend.SrcBlend = blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.DestBlend = blend.DestBlendAlpha = D3D12_BLEND_ZERO;
        blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        blend.LogicOp = D3D12_LOGIC_OP_NOOP;
        blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        state.SampleMask = UINT_MAX;
        state.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        state.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        state.RasterizerState.DepthClipEnable = TRUE;
        state.DepthStencilState.DepthEnable = TRUE;
        state.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        state.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        const D3D12_DEPTH_STENCILOP_DESC stencil{D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP,
                                                D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS};
        state.DepthStencilState.FrontFace = state.DepthStencilState.BackFace = stencil;
        state.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.NumRenderTargets = 1;
        state.RTVFormats[0] = color_format;
        state.DSVFormat = depth_format;
        state.SampleDesc.Count = 1;
        check(device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&pipeline)), "Create mesh pipeline");
    }

    D3D12_CPU_DESCRIPTOR_HANDLE target(UINT index) const {
        auto handle = targets->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += SIZE_T(index) * target_stride;
        return handle;
    }

    void resize(HWND window, UINT width, UINT height) {
        if (width == width_ && height == height_) {
            return;
        }
        for (auto& buffer : buffers) {
            buffer.Reset();
        }
        if (swapchain) {
            check(swapchain->ResizeBuffers(buffer_count, width, height, color_format, 0), "Resize viewport");
        } else {
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width = width;
            desc.Height = height;
            desc.Format = color_format;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = buffer_count;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            ComPtr<IDXGISwapChain1> chain;
            check(factory->CreateSwapChainForHwnd(queue.Get(), window, &desc, nullptr, nullptr, &chain),
                  "Create viewport swap chain");
            check(chain.As(&swapchain), "Get viewport swap chain");
        }
        for (UINT i = 0; i < buffer_count; ++i) {
            check(swapchain->GetBuffer(i, IID_PPV_ARGS(&buffers[i])), "Get viewport render target");
            device->CreateRenderTargetView(buffers[i].Get(), nullptr, target(i));
        }
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = depth_format;
        desc.SampleDesc.Count = 1;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE clear{};
        clear.Format = depth_format;
        clear.DepthStencil.Depth = 1;
        const auto memory = heap(D3D12_HEAP_TYPE_DEFAULT);
        check(device->CreateCommittedResource(&memory, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_DEPTH_WRITE,
                                              &clear, IID_PPV_ARGS(depth.ReleaseAndGetAddressOf())),
              "Create viewport depth buffer");
        device->CreateDepthStencilView(depth.Get(), nullptr, depth_target->GetCPUDescriptorHandleForHeapStart());
        width_ = width;
        height_ = height;
    }

    void upload(const sdk::MeshLod& mesh) {
        vertex_count = 0;
        sections.clear();
        sections.reserve(mesh.sections.size());
        vertices.Reset();
        for (const auto& section : mesh.sections) {
            if (section.indices.size() > UINT_MAX / sizeof(Vertex) - vertex_count) {
                throw std::runtime_error("Mesh exceeds viewport buffer capacity");
            }
            const auto count = static_cast<UINT>(section.indices.size());
            sections.push_back({vertex_count, count});
            vertex_count += count;
        }
        if (vertex_count == 0) {
            throw std::runtime_error("Mesh LOD contains no triangles");
        }
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = vertex_count * sizeof(Vertex);
        desc.Height = 1;
        desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        const auto memory = heap(D3D12_HEAP_TYPE_UPLOAD);
        check(device->CreateCommittedResource(&memory, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ,
                                              nullptr, IID_PPV_ARGS(&vertices)), "Allocate mesh vertices");
        const D3D12_RANGE no_reads{};
        void* mapped = nullptr;
        check(vertices->Map(0, &no_reads, &mapped), "Map mesh vertices");
        auto* output = static_cast<Vertex*>(mapped);
        const auto low = XMVectorSet(mesh.bounds_min[0], mesh.bounds_min[1], mesh.bounds_min[2], 0);
        const auto high = XMVectorSet(mesh.bounds_max[0], mesh.bounds_max[1], mesh.bounds_max[2], 0);
        const auto center = XMVectorLerp(low, high, 0.5f);
        const float radius = std::max(XMVectorGetX(XMVector3Length(high - center)), 0.0001f);
        const auto light = XMVector3Normalize(XMVectorSet(0.4f, 1.0f, -0.65f, 0));
        for (const auto& section : mesh.sections) {
            for (std::size_t i = 0; i < section.indices.size(); i += 3) {
                XMVECTOR points[3];
                for (int j = 0; j < 3; ++j) {
                    const auto& p = section.positions[section.indices[i + j]];
                    points[j] = (XMVectorSet(p[0], p[1], p[2], 0) - center) / radius;
                }
                const auto normal = XMVector3Normalize(XMVector3Cross(points[1] - points[0], points[2] - points[0]));
                const float intensity = 0.32f + 0.68f * std::max(0.0f, XMVectorGetX(XMVector3Dot(normal, light)));
                for (const auto point : points) {
                    XMStoreFloat3(&output->position, point);
                    output->light = intensity;
                    ++output;
                }
            }
        }
        vertices->Unmap(0, nullptr);
    }

    void draw(float yaw, float pitch, float distance, std::optional<std::size_t> section) {
        const UINT index = swapchain->GetCurrentBackBufferIndex();
        const auto rtv = target(index);
        const auto dsv = depth_target->GetCPUDescriptorHandleForHeapStart();
        check(allocator->Reset(), "Reset viewport allocator");
        check(commands->Reset(allocator.Get(), pipeline.Get()), "Reset viewport commands");
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {buffers[index].Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                              D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET};
        commands->ResourceBarrier(1, &barrier);
        const float background[] = {0.055f, 0.067f, 0.088f, 1.0f};
        commands->ClearRenderTargetView(rtv, background, 0, nullptr);
        commands->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        commands->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
        const D3D12_VIEWPORT viewport{0, 0, float(width_), float(height_), 0, 1};
        const D3D12_RECT scissors{0, 0, LONG(width_), LONG(height_)};
        commands->RSSetViewports(1, &viewport);
        commands->RSSetScissorRects(1, &scissors);
        const auto eye = XMVector3TransformNormal(XMVectorSet(0, 0, -distance, 0),
                                                  XMMatrixRotationRollPitchYaw(pitch, yaw, 0));
        const auto view = XMMatrixLookAtLH(eye, XMVectorZero(), XMVectorSet(0, 1, 0, 0));
        const float aspect = float(width_) / float(height_);
        const float frame = std::min(1.0f, aspect);
        const auto projection = XMMatrixPerspectiveLH(0.04f * aspect / frame, 0.04f / frame, 0.05f, 50.0f);
        XMFLOAT4X4 transform;
        XMStoreFloat4x4(&transform, view * projection);
        commands->SetGraphicsRootSignature(root.Get());
        commands->SetGraphicsRoot32BitConstants(0, 16, &transform, 0);
        const D3D12_VERTEX_BUFFER_VIEW vertex_view{vertices->GetGPUVirtualAddress(),
                                                   UINT(vertex_count * sizeof(Vertex)), sizeof(Vertex)};
        commands->IASetVertexBuffers(0, 1, &vertex_view);
        commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const auto range = section ? sections.at(*section) : SectionRange{0, vertex_count};
        commands->DrawInstanced(range.count, 1, range.first, 0);
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        commands->ResourceBarrier(1, &barrier);
        check(commands->Close(), "Close viewport frame");
        ID3D12CommandList* lists[] = {commands.Get()};
        queue->ExecuteCommandLists(1, lists);
        const auto presented = swapchain->Present(0, 0);
        check(queue->Signal(fence.Get(), ++frame_id), "Signal viewport fence");
        if (fence->GetCompletedValue() < frame_id) {
            const HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (!event) {
                throw std::runtime_error("Create viewport fence event");
            }
            const auto armed = fence->SetEventOnCompletion(frame_id, event);
            const auto waited = SUCCEEDED(armed) ? WaitForSingleObject(event, 2000) : WAIT_FAILED;
            CloseHandle(event);
            if (waited != WAIT_OBJECT_0) {
                throw std::runtime_error("Wait for viewport frame");
            }
        }
        check(presented, "Present viewport frame");
    }

    ComPtr<IDXGIFactory4> factory;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> commands;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12DescriptorHeap> targets, depth_target;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pipeline;
    ComPtr<IDXGISwapChain3> swapchain;
    ComPtr<ID3D12Resource> buffers[buffer_count], depth, vertices;
    UINT target_stride = 0, width_ = 0, height_ = 0, vertex_count = 0;
    UINT64 frame_id = 0;
    struct SectionRange {
        UINT first;
        UINT count;
    };
    std::vector<SectionRange> sections;
    std::shared_ptr<const sdk::MeshLod> uploaded;
};

MeshViewport::MeshViewport() = default;
MeshViewport::~MeshViewport() {
    if (window_) {
        RemoveWindowSubclass(window_, dispatch, 0);
    }
}

bool MeshViewport::attach(HWND window) {
    if (!window || !SetWindowSubclass(window, dispatch, 0, reinterpret_cast<DWORD_PTR>(this))) {
        return false;
    }
    window_ = window;
    return true;
}

void MeshViewport::set_mesh(std::shared_ptr<const sdk::MeshLod> mesh, bool reset_camera) {
    if (mesh_ != mesh) {
        mesh_ = std::move(mesh);
        section_.reset();
        error_.clear();
    }
    if (reset_camera) {
        yaw_ = 0.65f;
        pitch_ = 0.35f;
        distance_ = 3.2f;
    }
    InvalidateRect(window_, nullptr, FALSE);
}

void MeshViewport::set_section(std::optional<std::size_t> section) {
    if (section && (!mesh_ || *section >= mesh_->sections.size())) {
        return;
    }
    section_ = section;
    InvalidateRect(window_, nullptr, FALSE);
}

void MeshViewport::paint() {
    PAINTSTRUCT paint{};
    const auto dc = BeginPaint(window_, &paint);
    RECT area{};
    GetClientRect(window_, &area);
    if (mesh_ && error_.empty() && area.right > 0 && area.bottom > 0) {
        try {
            if (!renderer_) {
                renderer_ = std::make_unique<Renderer>();
            }
            renderer_->resize(window_, area.right, area.bottom);
            if (renderer_->uploaded != mesh_) {
                renderer_->upload(*mesh_);
                renderer_->uploaded = mesh_;
            }
            renderer_->draw(yaw_, pitch_, distance_, section_);
        } catch (const std::exception& exception) {
            const std::string message = exception.what();
            error_.assign(message.begin(), message.end());
            renderer_.reset();
        }
    }
    if (!mesh_ || !error_.empty()) {
        renderer_.reset();
        FillRect(dc, &area, GetSysColorBrush(COLOR_WINDOW));
        if (!error_.empty()) {
            SetBkMode(dc, TRANSPARENT);
            const auto text = L"DirectX 12 preview failed. " + error_;
            InflateRect(&area, -8, -8);
            DrawTextW(dc, text.c_str(), -1, &area, DT_NOPREFIX | DT_WORDBREAK);
        }
    }
    EndPaint(window_, &paint);
}

LRESULT CALLBACK MeshViewport::dispatch(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                        UINT_PTR id, DWORD_PTR data) {
    auto& self = *reinterpret_cast<MeshViewport*>(data);
    switch (message) {
    case WM_PAINT:
        self.paint();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        InvalidateRect(window, nullptr, FALSE);
        break;
    case WM_LBUTTONDOWN:
        SetFocus(window);
        SetCapture(window);
        self.previous_ = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == window && (wparam & MK_LBUTTON)) {
            const POINT now{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            self.yaw_ += (now.x - self.previous_.x) * 0.012f;
            self.pitch_ = std::clamp(self.pitch_ + (now.y - self.previous_.y) * 0.012f, -1.5f, 1.5f);
            self.previous_ = now;
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == window) {
            ReleaseCapture();
        }
        return 0;
    case WM_MOUSEWHEEL:
        self.distance_ = std::clamp(self.distance_ * std::pow(0.85f, float(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA),
                                    0.3f, 25.0f);
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTCHARS | DLGC_WANTARROWS;
    case WM_KEYDOWN:
        switch (wparam) {
        case 'F':
            self.set_mesh(self.mesh_, true);
            return 0;
        case VK_LEFT: self.yaw_ -= 0.12f; break;
        case VK_RIGHT: self.yaw_ += 0.12f; break;
        case VK_UP: self.pitch_ = std::min(1.5f, self.pitch_ + 0.12f); break;
        case VK_DOWN: self.pitch_ = std::max(-1.5f, self.pitch_ - 0.12f); break;
        default: return DefSubclassProc(window, message, wparam, lparam);
        }
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_NCDESTROY:
        RemoveWindowSubclass(window, dispatch, id);
        self.window_ = nullptr;
        break;
    }
    return DefSubclassProc(window, message, wparam, lparam);
}

}  // namespace reskate::studio
