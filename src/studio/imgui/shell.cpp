#include "shell.hpp"

#include <windows.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <initializer_list>
#include <string>

namespace reskate::studio::imgui_ui {
namespace {

constexpr ImU32 background = IM_COL32(18, 18, 19, 255);
constexpr ImU32 panel = IM_COL32(26, 26, 26, 255);
constexpr ImU32 heading = IM_COL32(45, 45, 47, 255);
constexpr ImU32 border = IM_COL32(61, 62, 66, 255);
constexpr ImU32 field = IM_COL32(37, 37, 39, 255);
constexpr ImU32 white = IM_COL32(245, 245, 245, 255);
constexpr ImU32 muted = IM_COL32(165, 166, 172, 255);
constexpr ImU32 blue = IM_COL32(1, 131, 255, 255);
constexpr ImU32 black = IM_COL32(0, 0, 0, 255);
constexpr ImU32 amber = IM_COL32(255, 177, 11, 255);

struct Frame {
    float scale;
    ImDrawList& list;
    ImFont* regular;
    ImFont* bold;

    ImVec2 pos(float x, float y) const { return {x * scale, y * scale}; }

    void fill(float x, float y, float w, float h, ImU32 color) const {
        list.AddRectFilled(pos(x, y), pos(x + w, y + h), color);
    }

    void line(float x, float y, float end_x, float end_y, ImU32 color = border) const {
        list.AddLine(pos(x, y), pos(end_x, end_y), color, scale);
    }

    void outline(float x, float y, float w, float h, ImU32 color) const {
        list.AddRect(pos(x, y), pos(x + w, y + h), color, 0, 0, scale);
    }

    float width(const char* label, float size, ImFont* font) const {
        return font->CalcTextSizeA(size * 1.24f * scale, FLT_MAX, 0, label).x / scale;
    }

    void text(float x, float y, const char* label, float size = 14,
              ImU32 color = white, ImFont* font = nullptr) const {
        list.AddText(font ? font : regular, size * 1.24f * scale, pos(x, y - size * .12f), color, label);
    }

    void centered(float x, float y, const char* label, float size = 15,
                  ImU32 color = white, bool strong = true) const {
        ImFont* font = strong ? bold : regular;
        text(x - width(label, size, font) / 2, y, label, size, color, font);
    }

    bool button(float x, float y, float w, float h, const char* label,
                ImU32 color = field, ImU32 ink = muted, bool enabled = true) const {
        bool pressed = false;
        if (enabled) {
            ImGui::SetCursorScreenPos(pos(x, y));
            pressed = ImGui::InvisibleButton(label, pos(w, h), ImGuiButtonFlags_EnableNav);
            if (ImGui::IsItemHovered()) {
                color = color == blue ? IM_COL32(49, 158, 255, 255) : heading;
            }
        }
        fill(x, y, w, h, color);
        if (enabled && ImGui::IsItemFocused() && ImGui::GetIO().NavVisible) {
            outline(x + 1, y + 1, w - 2, h - 2, ink);
        }
        centered(x + w / 2, y + (h - 14) / 2, label, 13, ink);
        return pressed;
    }

    void section(float x, float y, float w, float h, const char* title) const {
        fill(x, y, w, h, panel);
        fill(x, y, w, 45, heading);
        outline(x, y, w, h, border);
        line(x, y + 45, x + w, y + 45);
        text(x + 15, y + 15, title, 15, white, bold);
    }

    void folder(float x, float y, float size, ImU32 color) const {
        list.AddRect(pos(x, y + size * .25f), pos(x + size, y + size * .85f),
                     color, 2 * scale, 0, 2 * scale);
        line(x, y + size * .46f, x + size, y + size * .46f, color);
        line(x + 2, y + size * .17f, x + size * .4f, y + size * .17f, color);
    }

    void document(float x, float y, ImU32 color) const {
        const std::array points{pos(x, y), pos(x + 10, y), pos(x + 17, y + 7),
            pos(x + 17, y + 26), pos(x, y + 26)};
        list.AddPolyline(points.data(), static_cast<int>(points.size()), color,
                         ImDrawFlags_Closed, 2 * scale);
        line(x + 10, y, x + 10, y + 7, color);
        line(x + 10, y + 7, x + 17, y + 7, color);
        line(x + 4, y + 12, x + 12, y + 12, color);
        line(x + 4, y + 18, x + 12, y + 18, color);
    }

    void actions(float x, float y, float w,
                 std::initializer_list<const char*> labels) const {
        line(x, y, x + w, y);
        float left = x + 11;
        for (const char* label : labels) {
            const float w_button = width(label, 13, bold) + 22;
            button(left, y + 9, w_button, 31, label, field, muted, false);
            left += w_button + 7;
        }
    }
};

constexpr std::array pages{"ASSETS", "PROJECT", "SETTINGS", "INITFS", "COSMETICS",
                           "MODS", "MAPS", "SCENE"};
constexpr std::array inspector_tabs{"Details", "Bytes", "Texture", "Audio"};
constexpr ImU32 icon = IM_COL32(119, 121, 128, 255);

void draw_title(const Frame& frame, float x, float y, float size, ImFont* font) {
    const int first = frame.list.VtxBuffer.Size;
    frame.text(x, y, "RESKATE STUDIO", size, white, font);
    const ImVec2 pivot = frame.pos(x + 115, y + size / 2);
    constexpr float sine = -.0348995f;
    constexpr float cosine = .999391f;
    for (int i = first; i < frame.list.VtxBuffer.Size; ++i) {
        auto& position = frame.list.VtxBuffer[i].pos;
        const float dx = position.x - pivot.x;
        const float dy = position.y - pivot.y;
        position = {pivot.x + cosine * dx - sine * dy, pivot.y + sine * dx + cosine * dy};
    }
}

void assets(const Frame& frame, float left, float right, float bottom, int& tab) {
    const float available = right - left;
    const float filter_scale = std::min(1.0f, available / 960);
    const float search_width = available - 418 * filter_scale - 24;
    float x = left;
    frame.fill(x, 157, search_width, 36, field);
    frame.list.AddCircle(frame.pos(x + 17, 174), 3.5f * frame.scale, muted, 12, frame.scale);
    frame.line(x + 20, 177, x + 24, 181, muted);
    frame.text(x + 35, 169, "Name or *type", 13, muted);
    x += search_width + 8;
    auto filter = [&](float w, const char* label) {
        w *= filter_scale;
        frame.fill(x, 157, w, 36, field);
        frame.text(x + 11, 169, label, 13, muted);
        frame.list.AddTriangleFilled(frame.pos(x + w - 19, 173), frame.pos(x + w - 11, 173),
                                     frame.pos(x + w - 15, 177), muted);
        x += w + 8;
    };
    filter(155, "EBX assets");
    filter(140, "All types");
    frame.fill(x, 157, right - x, 36, field);
    frame.outline(x + 11, 169, 12, 12, icon);
    frame.text(x + 33, 169, "Edited only", 13, muted);

    const float browser_width = (available - 12) * .351f;
    const float inspector_x = left + browser_width + 12;
    const float inspector_width = right - inspector_x;
    const float inspector_center = inspector_x + inspector_width / 2;
    frame.section(left, 206, browser_width, bottom - 206, "ASSET BROWSER");
    frame.section(inspector_x, 206, inspector_width, bottom - 206, "ASSET INSPECTOR");

    const float browser_center = left + browser_width / 2;
    const float browser_y = (252 + bottom) / 2;
    frame.folder(browser_center - 13, browser_y - 32, 26, icon);
    frame.centered(browser_center, browser_y + 15, "No assets loaded", 16);

    frame.fill(inspector_x + 1, 252, inspector_width - 2, 37, IM_COL32(33, 33, 34, 255));
    frame.line(inspector_x, 289, right, 289);
    x = inspector_x + 11;
    for (int i = 0; i < static_cast<int>(inspector_tabs.size()); ++i) {
        const char* label = inspector_tabs[i];
        const float w = frame.width(label, 13, frame.regular) + 24;
        if (frame.button(x, 252, w, 36, label, i == tab ? heading : IM_COL32(33, 33, 34, 255),
                         i == tab ? white : muted)) {
            tab = i;
        }
        if (i == tab) {
            frame.fill(x, 287, w, 2, blue);
        }
        x += w + 5;
    }

    const float actions_y = bottom - 49;
    const float detail_y = (289 + actions_y) / 2;
    frame.document(inspector_center - 9, detail_y - 44, icon);
    frame.centered(inspector_center, detail_y + 2, "No asset selected", 16);
    frame.centered(inspector_center, detail_y + 30, "Select an asset to inspect.", 15, muted, false);
    frame.actions(inspector_x, actions_y, inspector_width,
                  {"Export raw…", "Import EBX…", "Revert asset"});
}

struct SplitPage {
    const char* list_title;
    const char* detail_title;
    const char* list_empty;
    const char* detail_empty;
};

void draw_split_page(const Frame& frame, float left, float right, float bottom, int page) {
    constexpr SplitPage project{"MODIFIED RESOURCES", "PROJECT DETAILS",
        "No project open", "Connect a Skate installation to open or edit a project."};
    constexpr SplitPage initfs{"ARCHIVE FILES", "FILE DETAILS",
        "No archive loaded", "Connect a Skate installation to read Data/initfs_win32."};
    constexpr SplitPage cosmetics{"INSTALLED COSMETICS", "OWNABLE DETAILS",
        "No cosmetics loaded", "Connect a Skate installation to browse cosmetics."};
    constexpr SplitPage mods{"LOAD ORDER", "MOD DETAILS",
        "No mods added", "Add an FBMOD to start a load order."};
    const SplitPage& view = page == 1 ? project : page == 3 ? initfs : page == 4 ? cosmetics : mods;
    const float left_width = (right - left - 12) * .351f;
    const float detail_x = left + left_width + 12;
    const float detail_width = right - detail_x;
    const float middle = (202 + bottom - 54) / 2;
    frame.section(left, 157, left_width, bottom - 157, view.list_title);
    frame.section(detail_x, 157, detail_width, bottom - 157, view.detail_title);
    if (page == 3 || page == 4) {
        frame.fill(left + 18, 220, left_width - 36, 36, field);
        frame.text(left + 29, 231, "Filter by name", 13, muted);
    }
    frame.centered(left + left_width / 2, (page == 1 ? (202 + bottom) / 2 : middle),
                   view.list_empty, 16);
    if (page == 1) {
        constexpr std::array names{"Title", "Author", "Version"};
        constexpr std::array ratios{.55f, .28f, .17f};
        const float inner = detail_width - 52;
        float x = detail_x + 18;
        for (std::size_t i = 0; i < names.size(); ++i) {
            frame.text(x, 222, names[i], 13, muted);
            frame.fill(x, 242, inner * ratios[i], 36, field);
            frame.text(x + 10, 252, "—");
            x += inner * ratios[i] + 8;
        }
        frame.text(detail_x + 18, 298, view.detail_empty, 15, muted);
        frame.actions(detail_x, bottom - 54, detail_width, {"Export payload…", "Remove from project"});
    } else {
        frame.centered(detail_x + detail_width / 2, middle, view.detail_empty, 15, muted, false);
        if (page == 3) {
            frame.actions(left, bottom - 54, left_width, {"Read archive"});
            frame.actions(detail_x, bottom - 54, detail_width, {"Export file…", "Replace and export…"});
        } else if (page == 4) {
            frame.actions(detail_x, bottom - 54, detail_width, {"Find in Assets", "Replace EBX…"});
        } else {
            frame.actions(left, bottom - 54, left_width, {"Add FBMOD…", "Remove"});
            frame.actions(detail_x, bottom - 54, detail_width, {"Check overlaps"});
        }
    }
}

}

void Shell::load_fonts(float dpi_scale) {
    ImFontAtlas& atlas = *ImGui::GetIO().Fonts;
    atlas.Clear();
    wchar_t windows[MAX_PATH]{};
    const UINT count = GetWindowsDirectoryW(windows, MAX_PATH);
    std::string base;
    if (count && count < MAX_PATH) {
        char utf8[MAX_PATH * 3]{};
        if (WideCharToMultiByte(CP_UTF8, 0, windows, -1, utf8, sizeof(utf8), nullptr, nullptr)) {
            base = std::string(utf8) + "/Fonts/";
        }
    }
    auto load = [&](const char* filename, float size) -> ImFont* {
        static constexpr ImWchar ranges[]{0x20, 0xff, 0x2013, 0x2026, 0};
        const std::string path = base + filename;
        return base.empty() || GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES
            ? nullptr : atlas.AddFontFromFileTTF(path.c_str(), size * 1.24f * dpi_scale, nullptr, ranges);
    };
    regular_ = load("segoeui.ttf", 15);
    if (!regular_) {
        regular_ = atlas.AddFontDefault();
    }
    bold_ = load("segoeuib.ttf", 16);
    title_ = load("segoeuiz.ttf", 37);
    bold_ = bold_ ? bold_ : regular_;
    title_ = title_ ? title_ : bold_;
    ImGui::GetIO().FontDefault = regular_;
}

void Shell::draw(float dpi_scale) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::Begin("Workspace", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoBackground);
    Frame frame{dpi_scale, *ImGui::GetWindowDrawList(), regular_, bold_};
    const float width = size.x / dpi_scale;
    const float height = size.y / dpi_scale;
    const float inset = width < 920 ? 16.0f : 30.0f;
    const float right = width - inset;
    const float bottom = height - 89;
    frame.fill(0, 0, width, height, background);
    for (float y = 4; y < 96; y += 7) {
        for (float x = width * .42f; x < right; x += 7) {
            const float fade = std::clamp((x / width - .42f) * 3.5f, 0.0f, 1.0f);
            frame.list.AddCircleFilled(frame.pos(x, y), .8f * dpi_scale,
                                       IM_COL32(61, 62, 66, static_cast<int>(134 * fade)), 6);
        }
    }
    draw_title(frame, inset, 31, 37, title_);
    const std::array primary_shape{frame.pos(right - 230, 27), frame.pos(right - 156, 25),
        frame.pos(right, 26), frame.pos(right - 1, 69), frame.pos(right - 73, 71),
        frame.pos(right - 230, 70)};
    frame.list.AddConvexPolyFilled(primary_shape.data(), static_cast<int>(primary_shape.size()), blue);
    frame.folder(right - 211, 40, 16, black);
    frame.text(right - 183, 40, "OPEN GAME FOLDER…", 14, black, bold_);

    frame.fill(inset, 96, right - inset, 44, panel);
    frame.line(inset, 139, right, 139);
    frame.line(inset + 58, 96, inset + 58, 139);
    if (frame.button(inset, 96, 58, 43, "FILE", panel)) {
        ImGui::OpenPopup("File");
    }
    ImGui::SetNextWindowPos(frame.pos(inset, 140));
    ImGui::SetNextWindowSizeConstraints(frame.pos(260, 0), frame.pos(260, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, frame.pos(8, 8));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, panel);
    ImGui::PushStyleColor(ImGuiCol_Border, border);
    if (ImGui::BeginPopup("File")) {
        ImGui::MenuItem("Open Skate.exe…", nullptr, false, false);
        if (ImGui::MenuItem("Clear asset cache…")) {
            confirm_cache_ = true;
        }
        ImGui::Separator();
        ImGui::MenuItem("New project", nullptr, false, false);
        ImGui::MenuItem("Open project…", nullptr, false, false);
        ImGui::MenuItem("Save project", "Ctrl+S", false, false);
        ImGui::MenuItem("Save project as…", "Ctrl+Shift+S", false, false);
        ImGui::MenuItem("Export FBMOD…", nullptr, false, false);
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
    float x = inset + 66;
    for (int i = 0; i < static_cast<int>(pages.size()); ++i) {
        constexpr std::array widths{88, 91, 98, 75, 108, 80, 79, 73};
        const float w = widths[i] * (width < 920 ? .91f : 1.0f);
        if (frame.button(x, 96, w, 43, pages[i], i == page_ ? blue : panel, i == page_ ? black : muted)) {
            page_ = i;
        }
        x += w;
    }

    if (page_ == 0) {
        assets(frame, inset, right, bottom, inspector_tab_);
    } else if (page_ == 2) {
        frame.section(inset, 157, right - inset, 204, "INSTALLATION");
        frame.text(inset + 18, 237, "Game folder", 15, muted);
        frame.text(inset + 139, 237, "No game folder open");
        frame.text(inset + 18, 266, "Indexed assets", 15, muted);
        frame.text(inset + 139, 266, "0");
        if (frame.button(inset + 18, 297, 145, 33, "Clear asset cache…", heading, white)) {
            confirm_cache_ = true;
        }
        frame.section(inset, 361, right - inset, 96, "BACKGROUND ACTIVITY");
        frame.text(inset + 18, 424, "No background tasks", 15, muted);
    } else if (page_ >= 6) {
        frame.section(inset, 157, right - inset, 208, page_ == 6 ? "MAP SOURCE" : "SCENE SOURCE");
        frame.text(inset + 18, 226, "No scene selected", 20, white, bold_);
        frame.text(inset + 18, 269, "Choose a .blend or .fbx scene.", 15, muted);
        frame.button(inset + 18, 301, 123, 33, "Choose scene…", field, muted, false);
        if (page_ == 6) {
            frame.section(inset, 365, right - inset, 134, "MAP BUILD");
            frame.text(inset + 18, 447, "Map builds require the map compiler.", 15, muted);
        }
    } else {
        draw_split_page(frame, inset, right, bottom, page_);
    }
    frame.line(inset, bottom + 12, right, bottom + 12);
    frame.list.AddCircleFilled(frame.pos(inset + 6, bottom + 31), 3.5f * dpi_scale, amber, 12);
    frame.text(inset + 18, bottom + 24,
        page_ == 0 ? "Open a Skate installation to browse assets." : "No game folder open", 13, muted);

    if (confirm_cache_) {
        ImGui::OpenPopup("CLEAR ASSET CACHE?");
        confirm_cache_ = false;
    }
    ImGui::SetNextWindowPos({size.x / 2, size.y / 2}, ImGuiCond_Appearing, {.5f, .5f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, frame.pos(16, 14));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, frame.pos(12, 8));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, dpi_scale);
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 160));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, panel);
    ImGui::PushStyleColor(ImGuiCol_Border, border);
    ImGui::PushStyleColor(ImGuiCol_TitleBg, heading);
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, heading);
    ImGui::PushStyleColor(ImGuiCol_Button, heading);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, field);
    if (ImGui::BeginPopupModal("CLEAR ASSET CACHE?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(410 * dpi_scale);
        ImGui::TextUnformatted("Clear cached asset indexes for all game builds? Studio will rebuild them when needed.");
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled();
        ImGui::Button("Clear cache");
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(7);
    ImGui::PopStyleVar(3);
    ImGui::End();
    ImGui::PopStyleVar(2);
}

}
