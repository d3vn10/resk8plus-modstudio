#pragma once

#include "reskate/sdk/mesh.hpp"

#include <windows.h>
#include <memory>
#include <optional>
#include <string>

namespace reskate::studio {

class MeshViewport {
public:
    MeshViewport();
    ~MeshViewport();
    bool attach(HWND window);
    void set_mesh(std::shared_ptr<const sdk::MeshLod> mesh, bool reset_camera);
    void set_section(std::optional<std::size_t> section);

private:
    struct Renderer;
    static LRESULT CALLBACK dispatch(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void paint();

    HWND window_ = nullptr;
    std::unique_ptr<Renderer> renderer_;
    std::shared_ptr<const sdk::MeshLod> mesh_;
    std::optional<std::size_t> section_;
    std::wstring error_;
    POINT previous_{};
    float yaw_ = 0.65f;
    float pitch_ = 0.35f;
    float distance_ = 3.2f;
};

}  // namespace reskate::studio
