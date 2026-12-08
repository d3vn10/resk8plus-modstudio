#pragma once

struct ImFont;

namespace reskate::studio::imgui_ui {

struct Shell {
    void load_fonts(float dpi_scale);
    void draw(float dpi_scale);

private:
    ImFont* regular_ = nullptr;
    ImFont* bold_ = nullptr;
    ImFont* title_ = nullptr;
    int page_ = 0;
    int inspector_tab_ = 0;
    bool confirm_cache_ = false;
};

}
