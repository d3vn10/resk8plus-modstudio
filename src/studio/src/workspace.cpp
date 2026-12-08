#include "reskate/studio/workspace.hpp"
#include "audio_preview.hpp"
#include "mesh_viewport.hpp"

#include "reskate/core/async.hpp"
#include "reskate/modding/project.hpp"
#include "reskate/sdk/asset_cache.hpp"
#include "reskate/sdk/ebx.hpp"
#include "reskate/sdk/initfs.hpp"
#include "reskate/sdk/mesh.hpp"
#include "reskate/sdk/sdk.hpp"
#include "reskate/sdk/texture.hpp"
#include "reskate/studio/asset_browser.hpp"

#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <sstream>

namespace reskate::studio {
namespace {

constexpr wchar_t window_class[] = L"ReSkateStudioWorkspace";
constexpr UINT_PTR task_timer = 1;
constexpr UINT_PTR search_timer = 2;
constexpr UINT_PTR inspection_timer = 3;
constexpr COLORREF workspace_background = RGB(237, 242, 247);
constexpr COLORREF workspace_ink = RGB(31, 49, 69);

bool high_contrast_enabled() {
    HIGHCONTRASTW settings{};
    settings.cbSize = sizeof(settings);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(settings), &settings, 0) &&
        (settings.dwFlags & HCF_HIGHCONTRASTON);
}

enum ControlId {
    open_game = 100, search_assets, filter_kind, export_asset, import_ebx, revert_asset,
    filter_edited, open_project, save_project, filter_type, export_mod, open_game_exe, clear_cache,
    navigate, page_list, page_filter, page_primary, page_secondary, page_up, page_down, page_overlaps,
    initfs_replace,
    project_title, project_author, project_version, project_save, project_new,
    overlap_target, overlap_winner, texture_preview, audio_play, audio_pause, audio_stop,
    mesh_lod_picker, mesh_section_picker
};

enum class Page { Assets, Project, Settings, InitFs, Cosmetics, Mods, Maps, Scene };
constexpr std::array page_names{
    L"Assets", L"Project", L"Settings", L"InitFS", L"Cosmetics", L"Mods", L"Maps", L"Scene"
};

constexpr std::array kinds{sdk::AssetKind::Ebx, sdk::AssetKind::Resource, sdk::AssetKind::Chunk};
constexpr std::array browser_kinds{AssetKind::Ebx, AssetKind::Resource, AssetKind::Chunk};
constexpr std::array kind_labels{L"EBX", L"Resource", L"Chunk"};
constexpr std::array asset_extensions{L"ebx", L"res", L"chunk"};
constexpr std::array<COMDLG_FILTERSPEC, kinds.size()> export_file_types{{
    {L"EBX asset (*.ebx)", L"*.ebx"},
    {L"Resource (*.res)", L"*.res"},
    {L"Chunk (*.chunk)", L"*.chunk"},
}};

using modding::EditBytes;

struct ProjectSession {
    modding::EbxProject project;
    std::filesystem::path saved_path;
    bool dirty = false;

    bool can_export() const {
        return !dirty && !saved_path.empty() && (!project.edits.empty() || !project.other_resources.empty());
    }
};

std::wstring widen(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const auto size = static_cast<int>(text.size());
    std::wstring result(MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), size, result.data(), static_cast<int>(result.size()));
    return result;
}

std::string format_byte_preview(std::span<const char> bytes) {
    constexpr std::size_t preview_limit = 256;
    constexpr std::size_t row_size = 8;
    const auto preview = bytes.first(std::min(bytes.size(), preview_limit));
    std::ostringstream text;
    text << "Showing " << preview.size() << " of " << bytes.size() << " decoded bytes\r\n";
    text << std::hex << std::setfill('0');
    for (std::size_t offset = 0; offset < preview.size(); offset += row_size) {
        const auto row = preview.subspan(offset, std::min(row_size, preview.size() - offset));
        text << "\r\n" << std::setw(8) << offset << "  ";
        for (const unsigned char byte : row) {
            text << std::setw(2) << static_cast<unsigned int>(byte) << ' ';
        }
        text << std::string((row_size - row.size()) * 3, ' ') << " |";
        for (const unsigned char byte : row) {
            text << (byte >= 0x20 && byte <= 0x7e ? static_cast<char>(byte) : '.');
        }
        text << '|';
    }
    return text.str();
}

struct InspectionViews {
    std::wstring details = L"Select an asset to inspect.";
    std::wstring bytes = details;
    std::wstring texture_caption = L"Select a texture asset to preview.";
    std::optional<sdk::TexturePreview> texture;
    std::wstring audio_caption = L"Select a NewWave or LocalizedWave asset.";
    std::shared_ptr<AudioPreview> audio;
    std::wstring mesh_caption = L"Select a mesh EBX or MeshSet resource to preview.";
    std::shared_ptr<const sdk::MeshLod> mesh;
    std::size_t mesh_lod = 0;
    std::size_t mesh_lod_count = 0;
    int mesh_section_choice = 0;
};

std::string search_text(HWND edit) {
    const int length = GetWindowTextLengthW(edit);
    if (length == 0) {
        return {};
    }
    std::wstring text(length + 1, L'\0');
    const int copied = GetWindowTextW(edit, text.data(), length + 1);
    std::string result(WideCharToMultiByte(CP_UTF8, 0, text.data(), copied, nullptr, 0, nullptr, nullptr), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), copied, result.data(), static_cast<int>(result.size()),
                        nullptr, nullptr);
    return result;
}

struct Workspace {
    HWND window = nullptr;
    HWND open = nullptr;
    HWND workspace_heading = nullptr;
    HWND browser_heading = nullptr;
    HWND inspector_heading = nullptr;
    HWND search_label = nullptr;
    HWND search = nullptr;
    HWND kind = nullptr;
    HWND type_filter = nullptr;
    HWND tree = nullptr;
    HWND inspector = nullptr;
    HWND inspector_tabs = nullptr;
    HWND texture_panel = nullptr;
    HWND mesh_panel = nullptr;
    HWND mesh_caption = nullptr;
    HWND mesh_picker = nullptr;
    HWND mesh_sections = nullptr;
    MeshViewport mesh_viewport;
    HWND audio_caption = nullptr;
    HWND play_button = nullptr;
    HWND pause_button = nullptr;
    HWND stop_button = nullptr;
    AudioPlayer audio_player;
    InspectionViews inspection;
    HWND export_button = nullptr;
    HWND import_button = nullptr;
    HWND revert_button = nullptr;
    HWND edited_only = nullptr;
    HWND status = nullptr;
    HWND navigation = nullptr;
    HWND page_listbox = nullptr;
    HWND page_search = nullptr;
    HWND page_detail = nullptr;
    HWND primary = nullptr;
    HWND secondary = nullptr;
    HWND replace_initfs = nullptr;
    HWND move_up = nullptr;
    HWND move_down = nullptr;
    HWND check_overlaps = nullptr;
    HWND overlap_targets = nullptr;
    HWND overlap_winners = nullptr;
    std::array<HWND, 3> metadata_labels{};
    std::array<HWND, 3> metadata_edits{};
    Page page = Page::Assets;
    bool populating_page = false;
    bool initfs_ready = false;
    std::vector<sdk::InitFsEntry> initfs_entries;
    using ResourceKey = std::pair<modding::ProjectResourceKind, std::string>;
    std::vector<ResourceKey> project_rows;
    struct ModEntry {
        std::filesystem::path path;
        bool enabled = true;
    };
    std::vector<ModEntry> mod_order;
    std::wstring mod_overlap_report;
    std::vector<std::filesystem::path> overlap_paths;
    std::vector<modding::ModOverlap> mod_overlaps;
    std::vector<std::size_t> conflict_rows;
    std::map<std::size_t, std::size_t> selected_winners;
    std::size_t mod_order_revision = 0;
    std::filesystem::path scene_source;
    HFONT ui_font = nullptr;
    HFONT heading_font = nullptr;
    std::filesystem::path game_path;
    sdk::AssetIndex index;
    std::vector<AssetBrowserEntry> entries;
    std::vector<std::string_view> asset_types;
    AssetFolder folders;
    std::map<std::filesystem::path, ProjectSession> projects_by_game;
    ProjectSession* session = nullptr;
    bool loaded = false;
    bool high_contrast = high_contrast_enabled();
    bool cancelling = false;
    std::uint64_t scan_id = 0;
    bool asset_io_pending = false;
    LPARAM selection = 0;
    std::uint64_t inspection_id = 0;
    std::uint64_t inspection_generation = 0;
    core::TaskQueue tasks{1, 1};

    ~Workspace() {
        if (heading_font) {
            DeleteObject(heading_font);
        }
        if (ui_font) {
            DeleteObject(ui_font);
        }
    }

    HWND control(const wchar_t* type, const wchar_t* label, DWORD style, int id = 0, DWORD ex = 0) const {
        const auto child = CreateWindowExW(ex, type, label, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0,
            window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
        const auto font = ui_font ? ui_font : GetStockObject(DEFAULT_GUI_FONT);
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return child;
    }

    bool create_controls() {
        NONCLIENTMETRICSW metrics{};
        metrics.cbSize = sizeof(metrics);
        if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0)) {
            ui_font = CreateFontIndirectW(&metrics.lfMessageFont);
            metrics.lfMessageFont.lfWeight = FW_SEMIBOLD;
            heading_font = CreateFontIndirectW(&metrics.lfMessageFont);
        }
        workspace_heading = control(L"STATIC", L"Asset Workspace", SS_CENTERIMAGE);
        open = control(L"BUTTON", L"Open game folder…", WS_TABSTOP, open_game);
        browser_heading = control(L"STATIC", L"Asset Browser", SS_CENTERIMAGE);
        inspector_heading = control(L"STATIC", L"Asset Inspector", SS_CENTERIMAGE);
        if (heading_font) {
            for (const auto heading : {workspace_heading, browser_heading, inspector_heading}) {
                SendMessageW(heading, WM_SETFONT, reinterpret_cast<WPARAM>(heading_font), TRUE);
            }
        }
        search_label = control(L"STATIC", L"Search", SS_CENTERIMAGE);
        search = control(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, search_assets, WS_EX_CLIENTEDGE);
        kind = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, filter_kind);
        type_filter = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, filter_type);
        tree = control(WC_TREEVIEWW, L"", WS_TABSTOP | TVS_HASBUTTONS | TVS_HASLINES |
                       TVS_LINESATROOT | TVS_SHOWSELALWAYS, 0, WS_EX_CLIENTEDGE);
        inspector_tabs = control(WC_TABCONTROLW, L"", WS_TABSTOP | TCS_BUTTONS, 0);
        for (auto* label : {L"Details", L"Bytes", L"Texture", L"Audio", L"Mesh"}) {
            TCITEMW item{};
            item.mask = TCIF_TEXT;
            item.pszText = const_cast<wchar_t*>(label);
            TabCtrl_InsertItem(inspector_tabs, TabCtrl_GetItemCount(inspector_tabs), &item);
        }
        inspector = control(L"EDIT", L"Select an asset to inspect.",
                            ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP,
                            0, WS_EX_CLIENTEDGE);
        texture_panel = control(L"STATIC", L"", SS_OWNERDRAW, texture_preview, WS_EX_CLIENTEDGE);
        ShowWindow(texture_panel, SW_HIDE);
        mesh_panel = control(L"STATIC", L"", WS_CLIPSIBLINGS | WS_TABSTOP | SS_NOTIFY, 0, WS_EX_CLIENTEDGE);
        mesh_picker = control(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, mesh_lod_picker);
        mesh_sections = control(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                mesh_section_picker);
        mesh_caption = control(L"STATIC", L"", SS_CENTERIMAGE);
        for (const auto child : {mesh_panel, mesh_picker, mesh_sections, mesh_caption}) {
            ShowWindow(child, SW_HIDE);
        }
        audio_caption = control(L"STATIC", L"", SS_LEFT);
        play_button = control(L"BUTTON", L"Play", WS_TABSTOP, audio_play);
        pause_button = control(L"BUTTON", L"Pause", WS_TABSTOP, audio_pause);
        stop_button = control(L"BUTTON", L"Stop", WS_TABSTOP, audio_stop);
        for (const auto child : {audio_caption, play_button, pause_button, stop_button}) {
            ShowWindow(child, SW_HIDE);
        }
        export_button = control(L"BUTTON", L"Export raw…", WS_TABSTOP, export_asset);
        import_button = control(L"BUTTON", L"Import EBX…", WS_TABSTOP, import_ebx);
        revert_button = control(L"BUTTON", L"Revert asset", WS_TABSTOP, revert_asset);
        edited_only = control(L"BUTTON", L"Edited only", WS_TABSTOP | BS_AUTOCHECKBOX, filter_edited);
        status = control(L"STATIC", L"Open a Skate installation to browse assets.", SS_NOPREFIX | SS_CENTERIMAGE);
        navigation = control(WC_TABCONTROLW, L"", WS_TABSTOP, navigate);
        for (std::size_t i = 0; i < page_names.size(); ++i) {
            TCITEMW item{};
            item.mask = TCIF_TEXT;
            item.pszText = const_cast<wchar_t*>(page_names[i]);
            TabCtrl_InsertItem(navigation, static_cast<int>(i), &item);
        }
        page_listbox = control(L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL |
                               WS_HSCROLL | WS_TABSTOP, page_list, WS_EX_CLIENTEDGE);
        page_search = control(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, page_filter, WS_EX_CLIENTEDGE);
        SendMessageW(page_search, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"Filter by name"));
        page_detail = control(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL |
                              WS_TABSTOP, 0, WS_EX_CLIENTEDGE);
        primary = control(L"BUTTON", L"", WS_TABSTOP, page_primary);
        secondary = control(L"BUTTON", L"", WS_TABSTOP, page_secondary);
        replace_initfs = control(L"BUTTON", L"Replace and export…", WS_TABSTOP, initfs_replace);
        move_up = control(L"BUTTON", L"Move up", WS_TABSTOP, page_up);
        move_down = control(L"BUTTON", L"Move down", WS_TABSTOP, page_down);
        check_overlaps = control(L"BUTTON", L"Check overlaps", WS_TABSTOP, page_overlaps);
        overlap_targets = control(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                                  overlap_target);
        overlap_winners = control(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                                  overlap_winner);
        constexpr std::array labels{L"Title", L"Author", L"Version"};
        for (std::size_t i = 0; i < labels.size(); ++i) {
            metadata_labels[i] = control(L"STATIC", labels[i], SS_CENTERIMAGE);
            metadata_edits[i] = control(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL,
                                       project_title + static_cast<int>(i), WS_EX_CLIENTEDGE);
        }
        if (!workspace_heading || !browser_heading || !inspector_heading ||
            !open || !search_label || !search || !kind || !type_filter || !tree || !inspector || !inspector_tabs ||
            !texture_panel || !mesh_picker || !mesh_sections || !mesh_caption || !mesh_viewport.attach(mesh_panel) ||
            !audio_caption || !play_button || !pause_button || !stop_button ||
            !export_button || !import_button || !revert_button || !edited_only || !status ||
            !navigation || !page_listbox || !page_search || !page_detail || !primary || !secondary ||
            !replace_initfs || !move_up || !move_down || !check_overlaps || !overlap_targets || !overlap_winners ||
            std::ranges::find(metadata_labels, nullptr) != metadata_labels.end() ||
            std::ranges::find(metadata_edits, nullptr) != metadata_edits.end()) {
            return false;
        }
        SendMessageW(search, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"Name or *type"));
        SendMessageW(type_filter, CB_SETDROPPEDWIDTH, 260, 0);
        EnableWindow(type_filter, FALSE);
        SendMessageW(search, EM_SETLIMITTEXT, 1024, 0);
        SendMessageW(inspector, EM_SETLIMITTEXT, 0, 0);
        for (const auto* label : {L"EBX assets", L"Resources", L"Chunks"}) {
            SendMessageW(kind, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        }
        SendMessageW(kind, CB_SETCURSEL, 0, 0);
        EnableWindow(search, FALSE);
        EnableWindow(kind, FALSE);
        EnableWindow(edited_only, FALSE);
        update_asset_buttons();
        show_page(Page::Assets);
        return true;
    }

    void resize(int width, int height) const {
        constexpr int padding = 16;
        constexpr int gap = 8;
        constexpr int row_height = 28;
        constexpr int filter_y = 90;
        constexpr int headings_y = 128;
        constexpr int panels_y = headings_y + row_height;
        constexpr int kind_width = 128;
        constexpr int type_width = 150;
        constexpr int edited_width = 104;
        constexpr int action_width = 96;
        const int content_right = width - padding;
        const int browser_width = std::clamp(width / 3, 238, 480);
        const int inspector_x = padding * 2 + browser_width;
        const int status_y = std::max(panels_y, height - row_height);
        const int actions_y = std::max(panels_y, status_y - row_height - gap);
        const int edited_x = content_right - edited_width;
        const int type_x = edited_x - gap - type_width;
        const int kind_x = type_x - gap - kind_width;
        constexpr int search_x = padding + 56;

        MoveWindow(workspace_heading, padding, 12, 164, row_height, TRUE);
        MoveWindow(open, content_right - 164, 12, 164, row_height, TRUE);
        MoveWindow(navigation, padding, 52, content_right - padding, 30, TRUE);
        MoveWindow(search_label, padding, filter_y, 52, row_height, TRUE);
        MoveWindow(search, search_x, filter_y, std::max(0, kind_x - gap - search_x), row_height, TRUE);
        MoveWindow(kind, kind_x, filter_y, kind_width, 160, TRUE);
        MoveWindow(type_filter, type_x, filter_y, type_width, 280, TRUE);
        MoveWindow(edited_only, edited_x, filter_y, edited_width, row_height, TRUE);
        MoveWindow(browser_heading, padding, headings_y, browser_width, row_height, TRUE);
        MoveWindow(inspector_heading, inspector_x, headings_y, 160, row_height, TRUE);
        MoveWindow(tree, padding, panels_y, browser_width, std::max(0, status_y - gap - panels_y), TRUE);
        const int inspector_width = std::max(0, content_right - inspector_x);
        MoveWindow(inspector_tabs, inspector_x, panels_y, inspector_width, row_height, TRUE);
        MoveWindow(audio_caption, inspector_x, panels_y + row_height + gap, inspector_width, row_height * 2, TRUE);
        MoveWindow(play_button, inspector_x, panels_y + row_height * 3 + gap, action_width, row_height, TRUE);
        MoveWindow(pause_button, inspector_x + action_width + gap, panels_y + row_height * 3 + gap, action_width, row_height, TRUE);
        MoveWindow(stop_button, inspector_x + (action_width + gap) * 2, panels_y + row_height * 3 + gap, action_width, row_height, TRUE);
        const int mesh_toolbar_y = panels_y + row_height + gap;
        const int mesh_caption_y = mesh_toolbar_y + row_height + gap;
        const int mesh_top = mesh_caption_y + row_height + gap;
        MoveWindow(mesh_picker, inspector_x, mesh_toolbar_y, action_width, row_height * 7, TRUE);
        MoveWindow(mesh_sections, inspector_x + action_width + gap, mesh_toolbar_y,
                   std::max(0, inspector_width - action_width - gap), row_height * 10, TRUE);
        MoveWindow(mesh_caption, inspector_x, mesh_caption_y, inspector_width, row_height, TRUE);
        MoveWindow(mesh_panel, inspector_x, mesh_top, inspector_width, std::max(0, actions_y - mesh_top - gap), TRUE);
        for (const auto panel : {inspector, texture_panel}) {
            MoveWindow(panel, inspector_x, panels_y + row_height, inspector_width,
                       std::max(0, actions_y - gap - panels_y - row_height), TRUE);
        }
        MoveWindow(export_button, inspector_x, actions_y, action_width, row_height, TRUE);
        MoveWindow(import_button, inspector_x + action_width + gap, actions_y, action_width, row_height, TRUE);
        MoveWindow(revert_button, inspector_x + (action_width + gap) * 2, actions_y, action_width, row_height, TRUE);
        MoveWindow(status, padding, status_y, std::max(0, content_right - padding), row_height, TRUE);
        const bool project = page == Page::Project;
        const bool split = project || page == Page::InitFs || page == Page::Cosmetics || page == Page::Mods;
        const int detail_x = split ? inspector_x : padding;
        const int page_body_y = project ? filter_y + 42 : filter_y + 36;
        MoveWindow(page_search, padding + 1, filter_y, browser_width, row_height, TRUE);
        MoveWindow(page_listbox, padding, page_body_y, browser_width, std::max(0, actions_y - gap - page_body_y), TRUE);
        MoveWindow(page_detail, detail_x, page_body_y, content_right - detail_x,
                   std::max(0, actions_y - gap - page_body_y), TRUE);
        MoveWindow(primary, padding, actions_y, 148, row_height, TRUE);
        MoveWindow(secondary, padding + 156, actions_y, 144, row_height, TRUE);
        MoveWindow(replace_initfs, padding + 308, actions_y, 170, row_height, TRUE);
        MoveWindow(move_up, padding + 308, actions_y, 92, row_height, TRUE);
        MoveWindow(move_down, padding + 408, actions_y, 92, row_height, TRUE);
        MoveWindow(check_overlaps, padding + 508, actions_y, 128, row_height, TRUE);
        MoveWindow(overlap_targets, padding, filter_y, browser_width, 230, TRUE);
        MoveWindow(overlap_winners, inspector_x, filter_y, content_right - inspector_x, 230, TRUE);
        const int field_width = (content_right - padding) / 3;
        for (int i = 0; i < 3; ++i) {
            const int x = padding + field_width * i;
            MoveWindow(metadata_labels[i], x, filter_y, 54, row_height, TRUE);
            MoveWindow(metadata_edits[i], x + 58, filter_y, field_width - 66, row_height, TRUE);
        }
    }

    bool project_available() const {
        return session && !scan_id && !asset_io_pending;
    }

    void show_page(Page target) {
        page = target;
        const bool assets = page == Page::Assets;
        const bool project = page == Page::Project;
        const bool mods = page == Page::Mods;
        for (const auto child : {browser_heading, inspector_heading, search_label, search, kind,
                                type_filter, tree, inspector_tabs, export_button, import_button, revert_button,
                                edited_only}) {
            ShowWindow(child, assets ? SW_SHOW : SW_HIDE);
        }
        show_inspection_view();
        for (std::size_t i = 0; i < metadata_edits.size(); ++i) {
            ShowWindow(metadata_labels[i], project ? SW_SHOW : SW_HIDE);
            ShowWindow(metadata_edits[i], project ? SW_SHOW : SW_HIDE);
        }
        const bool filter = page == Page::InitFs || page == Page::Cosmetics;
        ShowWindow(page_search, filter ? SW_SHOW : SW_HIDE);
        ShowWindow(page_listbox, project || filter || mods ? SW_SHOW : SW_HIDE);
        ShowWindow(page_detail, assets ? SW_HIDE : SW_SHOW);
        ShowWindow(primary, assets ? SW_HIDE : SW_SHOW);
        ShowWindow(secondary, project || filter || mods || page == Page::Scene ? SW_SHOW : SW_HIDE);
        ShowWindow(replace_initfs, page == Page::InitFs ? SW_SHOW : SW_HIDE);
        ShowWindow(move_up, mods ? SW_SHOW : SW_HIDE);
        ShowWindow(move_down, mods ? SW_SHOW : SW_HIDE);
        ShowWindow(check_overlaps, mods ? SW_SHOW : SW_HIDE);
        ShowWindow(overlap_targets, mods && !conflict_rows.empty() ? SW_SHOW : SW_HIDE);
        ShowWindow(overlap_winners, mods && !conflict_rows.empty() ? SW_SHOW : SW_HIDE);
        SetWindowTextW(workspace_heading, page_names[static_cast<std::size_t>(page)]);
        populating_page = true;
        SetWindowTextW(page_search, L"");
        populating_page = false;
        RECT bounds{};
        GetClientRect(window, &bounds);
        resize(bounds.right, bounds.bottom);
        update_page();
    }

    void add_page_row(const std::wstring& label, std::size_t item_index) const {
        const auto row = SendMessageW(page_listbox, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        if (row >= 0) {
            SendMessageW(page_listbox, LB_SETITEMDATA, row, static_cast<LPARAM>(item_index));
        }
    }

    void update_page(int selected = 0) {
        if (page == Page::Assets) {
            return;
        }
        populating_page = true;
        SendMessageW(page_listbox, WM_SETREDRAW, FALSE, 0);
        SendMessageW(page_listbox, LB_RESETCONTENT, 0, 0);
        SendMessageW(page_listbox, LB_SETHORIZONTALEXTENT, 1100, 0);
        const auto query = widen(search_text(page_search));
        const auto matches = [&query](const std::wstring& name) {
            if (query.empty()) {
                return true;
            }
            return FindStringOrdinal(FIND_FROMSTART, name.c_str(), static_cast<int>(name.size()),
                                     query.c_str(), static_cast<int>(query.size()), TRUE) >= 0;
        };
        switch (page) {
        case Page::Project: {
            project_rows.clear();
            const std::array fields{
                session ? session->project.title : std::string{},
                session ? session->project.author : std::string{},
                session ? session->project.version : std::string{}
            };
            for (std::size_t i = 0; i < fields.size(); ++i) {
                const auto value = widen(fields[i]);
                if (search_text(metadata_edits[i]) != fields[i]) {
                    SetWindowTextW(metadata_edits[i], value.c_str());
                }
                EnableWindow(metadata_edits[i], project_available());
            }
            if (session) {
                for (const auto& [name, edit] : session->project.edits) {
                    add_page_row(L"EBX  " + widen(name), project_rows.size());
                    project_rows.emplace_back(modding::ProjectResourceKind::Ebx, name);
                }
                for (const auto& [key, edit] : session->project.other_resources) {
                    const auto prefix = key.first == modding::ProjectResourceKind::Res ? L"RES  " : L"Chunk  ";
                    add_page_row(prefix + widen(key.second), project_rows.size());
                    project_rows.push_back(key);
                }
            }
            break;
        }
        case Page::InitFs:
            for (std::size_t i = 0; i < initfs_entries.size(); ++i) {
                const auto name = widen(initfs_entries[i].name);
                if (matches(name)) {
                    add_page_row(name, i);
                }
            }
            break;
        case Page::Cosmetics:
            for (std::size_t i = 0; i < index.records.size(); ++i) {
                const auto& asset = index.records[i];
                const std::string_view name = asset.name;
                if (asset.kind == sdk::AssetKind::Ebx && name.starts_with("items/") &&
                    name.substr(name.rfind('/') + 1).starts_with("own_")) {
                    const auto display = widen(name);
                    if (matches(display)) {
                        add_page_row(display, i);
                    }
                }
            }
            break;
        case Page::Mods:
            for (std::size_t i = 0; i < mod_order.size(); ++i) {
                const auto& mod = mod_order[i];
                add_page_row((mod.enabled ? L"On   " : L"Off   ") + mod.path.filename().wstring(), i);
            }
            break;
        default:
            break;
        }
        const auto count = SendMessageW(page_listbox, LB_GETCOUNT, 0, 0);
        if (count > 0) {
            SendMessageW(page_listbox, LB_SETCURSEL, std::clamp<LRESULT>(selected, 0, count - 1), 0);
        }
        SendMessageW(page_listbox, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(page_listbox, nullptr, TRUE);
        populating_page = false;
        update_page_detail();
    }

    LRESULT page_selection() const {
        const auto row = SendMessageW(page_listbox, LB_GETCURSEL, 0, 0);
        return row == LB_ERR ? LB_ERR : SendMessageW(page_listbox, LB_GETITEMDATA, row, 0);
    }

    const modding::ProjectEdit& project_edit(const ResourceKey& key) const {
        return key.first == modding::ProjectResourceKind::Ebx
            ? session->project.edits.at(key.second) : session->project.other_resources.at(key);
    }

    void update_page_detail() const {
        const auto selected = page_selection();
        const bool has_selection = selected >= 0;
        std::wstring detail;
        const wchar_t* first = L"";
        const wchar_t* second = L"";
        bool first_enabled = false;
        bool second_enabled = false;
        switch (page) {
        case Page::Project:
            first = L"Export payload…";
            second = L"Remove from project";
            detail = session ? (session->saved_path.empty() ? L"Untitled project" : session->saved_path.wstring())
                             : L"Connect a Skate installation to open or edit a project.";
            if (session) {
                detail += session->dirty ? L"\r\nUnsaved changes" : L"";
                detail += L"\r\n" + std::to_wstring(project_rows.size()) + L" modified resources";
            }
            if (has_selection) {
                const auto& key = project_rows[selected];
                const auto& edit = project_edit(key);
                detail += L"\r\n\r\n" + widen(key.second) + L"\r\nPayload: " +
                    std::to_wstring(edit.bytes ? edit.bytes->size() : 0) + L" bytes\r\nBundles: " +
                    std::to_wstring(edit.bundles.size()) + L"\r\nAdded: " + (edit.added ? L"Yes" : L"No");
                if (key.first == modding::ProjectResourceKind::Res) {
                    detail += L"\r\nResource type: " + std::to_wstring(edit.res_type) +
                              L"\r\nResource ID: " + std::to_wstring(edit.res_id);
                }
                first_enabled = project_available() && static_cast<bool>(edit.bytes);
                second_enabled = project_available();
            }
            break;
        case Page::Settings: {
            first = L"Clear asset cache…";
            first_enabled = !scan_id && !asset_io_pending;
            detail = loaded ? game_path.wstring() + L"\r\n" + std::to_wstring(index.records.size()) +
                L" indexed assets" : L"Open a game folder to connect a Skate installation.";
            detail += L"\r\n\r\nBackground activity";
            constexpr std::array states{L"Queued", L"Running", L"Completed", L"Cancelled", L"Failed"};
            const auto jobs = tasks.snapshots();
            for (const auto& job : jobs | std::views::drop(jobs.size() > 12 ? jobs.size() - 12 : 0)) {
                detail += L"\r\n" + widen(job.name) + L" — " + states[static_cast<std::size_t>(job.state)];
                if (job.progress >= 0) {
                    detail += L" (" + std::to_wstring(static_cast<int>(job.progress * 100)) + L"%)";
                }
            }
            break;
        }
        case Page::InitFs:
            first = L"Read archive";
            second = L"Export file…";
            first_enabled = project_available();
            second_enabled = project_available() && has_selection;
            EnableWindow(replace_initfs, second_enabled);
            detail = initfs_ready ? std::to_wstring(initfs_entries.size()) + L" files in Data/initfs_win32"
                                  : L"Read Data/initfs_win32 from the connected installation.";
            if (has_selection) {
                const auto& entry = initfs_entries[selected];
                detail += L"\r\n\r\n" + widen(entry.name) + L"\r\n" +
                          std::to_wstring(entry.payload.size()) + L" bytes";
            }
            break;
        case Page::Cosmetics:
            first = L"Find in Assets";
            second = L"Replace EBX…";
            first_enabled = has_selection && project_available();
            second_enabled = first_enabled;
            detail = loaded ? L"Select an installed cosmetic to browse or replace its ownable EBX."
                            : L"Connect a Skate installation to browse cosmetics.";
            if (has_selection) {
                const auto& asset = index.records[selected];
                detail += L"\r\n\r\n" + widen(asset.name) + L"\r\n" + widen(asset.type);
                if (session && session->project.edits.contains(asset.name)) {
                    detail += L"\r\nReplacement staged in project";
                }
            }
            break;
        case Page::Mods:
            first = L"Add FBMOD…";
            second = L"Remove";
            first_enabled = true;
            second_enabled = has_selection;
            EnableWindow(move_up, selected > 0);
            EnableWindow(move_down, has_selection && static_cast<std::size_t>(selected + 1) < mod_order.size());
            EnableWindow(check_overlaps, !scan_id && !asset_io_pending && std::ranges::count(mod_order, true,
                         &ModEntry::enabled) >= 2);
            detail = L"Double-click a mod to enable or disable it.";
            if (!conflict_rows.empty()) {
                detail += L"\r\nChoose a conflicting resource and its preview winner above.";
            }
            if (has_selection) {
                detail += L"\r\n\r\n" + mod_order[selected].path.wstring();
            }
            if (!mod_overlap_report.empty()) {
                detail += L"\r\n\r\n" + mod_overlap_report;
            }
            break;
        case Page::Maps:
        case Page::Scene:
            first = L"Choose scene…";
            first_enabled = true;
            detail = scene_source.empty() ? L"Choose a .blend or .fbx scene." : scene_source.wstring();
            if (page == Page::Maps) {
                detail += L"\r\nMap builds require the map compiler.";
            } else {
                second = L"Open Blender scene";
                second_enabled = _wcsicmp(scene_source.extension().c_str(), L".blend") == 0;
                if (!scene_source.empty() && !second_enabled) {
                    detail += L"\r\nOpen a .blend file directly, or import this .fbx from Blender.";
                }
            }
            break;
        case Page::Assets:
            return;
        }
        if (GetWindowTextLengthW(page_detail) != static_cast<int>(detail.size()) || detail != page_detail_text) {
            SetWindowTextW(page_detail, detail.c_str());
            page_detail_text = std::move(detail);
        }
        SetWindowTextW(primary, first);
        SetWindowTextW(secondary, second);
        EnableWindow(primary, first_enabled);
        EnableWindow(secondary, second_enabled);
    }

    mutable std::wstring page_detail_text;

    std::optional<std::filesystem::path> pick_file(const wchar_t* title, COMDLG_FILTERSPEC filter,
                                                   const wchar_t* suggested_name = nullptr,
                                                   const wchar_t* extension = nullptr,
                                                   bool new_file_only = false) const {
        const bool save = suggested_name != nullptr;
        Microsoft::WRL::ComPtr<IFileDialog> dialog;
        if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr,
                                    CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.GetAddressOf()))) ||
            FAILED(dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                                      (save ? (new_file_only ? 0 : FOS_OVERWRITEPROMPT) : FOS_FILEMUSTEXIST))) ||
            FAILED(dialog->SetFileTypes(1, &filter)) || FAILED(dialog->SetTitle(title)) ||
            (save && *suggested_name && FAILED(dialog->SetFileName(suggested_name))) ||
            (extension && FAILED(dialog->SetDefaultExtension(extension)))) {
            SetWindowTextW(status, L"Could not open the file picker.");
            return std::nullopt;
        }
        const auto shown = dialog->Show(window);
        if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            return std::nullopt;
        }
        Microsoft::WRL::ComPtr<IShellItem> item;
        PWSTR path = nullptr;
        if (FAILED(shown) || FAILED(dialog->GetResult(item.GetAddressOf())) ||
            FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            SetWindowTextW(status, L"Could not read the selected path.");
            return std::nullopt;
        }
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned_path(path, &CoTaskMemFree);
        return std::filesystem::path(owned_path.get());
    }

    std::wstring overlap_label(const modding::ModOverlap& overlap) const {
        return std::wstring(kind_labels[static_cast<std::size_t>(overlap.kind) - 1]) +
               L" " + widen(overlap.name);
    }

    std::wstring overlap_owner_label(std::size_t owner) const {
        return std::to_wstring(owner + 1) + L". " + overlap_paths[owner].filename().wstring();
    }

    void render_overlap_report() {
        mod_overlap_report = mod_overlaps.empty() ? L"No resource overlaps found."
            : L"Shared resources (" + std::to_wstring(mod_overlaps.size()) + L")";
        for (std::size_t row = 0; row < mod_overlaps.size(); ++row) {
            const auto& overlap = mod_overlaps[row];
            mod_overlap_report += L"\r\n\r\n" + overlap_label(overlap) +
                                  (overlap.same_payload ? L" (identical payloads, "
                                                        : L" (different payloads, ") +
                                  (overlap.same_metadata ? L"identical metadata)"
                                                         : L"different metadata)");
            for (const auto owner : overlap.mod_indices) {
                mod_overlap_report += L"\r\n  " + overlap_owner_label(owner);
            }
            const auto override = selected_winners.find(row);
            if (override != selected_winners.end()) {
                mod_overlap_report += L"\r\n  Preview (selected mod): " +
                                      overlap_owner_label(override->second);
            } else {
                const bool identical = overlap.default_resolution() ==
                                       modding::ModOverlapResolution::Identical;
                mod_overlap_report += identical ? L"\r\n  Preview (identical): "
                                                : L"\r\n  Preview (load order): ";
                mod_overlap_report += overlap_owner_label(overlap.winning_mod_index());
            }
        }
    }

    void update_overlap_winners() {
        SendMessageW(overlap_winners, CB_RESETCONTENT, 0, 0);
        const auto target = SendMessageW(overlap_targets, CB_GETCURSEL, 0, 0);
        if (target == CB_ERR) {
            return;
        }
        const auto row = conflict_rows[target];
        const auto& overlap = mod_overlaps[row];
        const auto fallback = L"Use load order (" + overlap_owner_label(overlap.winning_mod_index()) + L")";
        if (SendMessageW(overlap_winners, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(fallback.c_str())) < 0) {
            return;
        }
        const auto override = selected_winners.find(row);
        std::size_t selected = 0;
        for (std::size_t i = 0; i < overlap.mod_indices.size(); ++i) {
            const auto owner = overlap.mod_indices[i];
            const auto label = overlap_owner_label(owner);
            if (SendMessageW(overlap_winners, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())) < 0) {
                SendMessageW(overlap_winners, CB_RESETCONTENT, 0, 0);
                return;
            }
            if (override != selected_winners.end() && override->second == owner) {
                selected = i + 1;
            }
        }
        SendMessageW(overlap_winners, CB_SETCURSEL, selected, 0);
    }

    void select_overlap_winner() {
        const auto target = SendMessageW(overlap_targets, CB_GETCURSEL, 0, 0);
        const auto winner = SendMessageW(overlap_winners, CB_GETCURSEL, 0, 0);
        if (target == CB_ERR || winner == CB_ERR) {
            return;
        }
        const auto row = conflict_rows[target];
        if (winner == 0) {
            selected_winners.erase(row);
        } else {
            selected_winners[row] = mod_overlaps[row].mod_indices[winner - 1];
        }
        render_overlap_report();
        update_page_detail();
    }

    void clear_overlap_results() {
        mod_overlap_report.clear();
        overlap_paths.clear();
        mod_overlaps.clear();
        conflict_rows.clear();
        selected_winners.clear();
        SendMessageW(overlap_targets, CB_RESETCONTENT, 0, 0);
        SendMessageW(overlap_winners, CB_RESETCONTENT, 0, 0);
        ShowWindow(overlap_targets, SW_HIDE);
        ShowWindow(overlap_winners, SW_HIDE);
    }

    void scan_mod_overlaps() {
        if (scan_id || asset_io_pending) {
            return;
        }
        std::vector<std::filesystem::path> paths;
        for (const auto& mod : mod_order) {
            if (mod.enabled) {
                paths.push_back(mod.path);
            }
        }
        if (paths.size() < 2) {
            return;
        }
        using Overlaps = core::Result<std::vector<modding::ModOverlap>>;
        auto result = std::make_shared<Overlaps>(core::Status::Error("Could not check mod overlaps."));
        const auto revision = mod_order_revision;
        clear_overlap_results();
        mod_overlap_report = L"Checking enabled FBMODs…";
        asset_io_pending = true;
        EnableWindow(open, FALSE);
        update_asset_buttons();
        update_page_detail();
        tasks.enqueue("Check mod overlaps", core::TaskLane::Io,
            [paths, result](core::TaskContext&) {
                *result = modding::find_mod_overlaps(paths);
                return result->ok();
            },
            [this, paths, revision, result](bool succeeded) {
                KillTimer(window, task_timer);
                asset_io_pending = false;
                EnableWindow(open, TRUE);
                update_asset_buttons();
                if (revision == mod_order_revision) {
                    if (succeeded) {
                        overlap_paths = paths;
                        mod_overlaps = std::move(*result).value();
                        for (std::size_t row = 0; row < mod_overlaps.size(); ++row) {
                            const auto& overlap = mod_overlaps[row];
                            if (overlap.default_resolution() == modding::ModOverlapResolution::Identical) {
                                continue;
                            }
                            const auto label = overlap_label(overlap);
                            if (SendMessageW(overlap_targets, CB_ADDSTRING, 0,
                                             reinterpret_cast<LPARAM>(label.c_str())) >= 0) {
                                conflict_rows.push_back(row);
                            }
                        }
                        if (!conflict_rows.empty()) {
                            SendMessageW(overlap_targets, CB_SETCURSEL, 0, 0);
                            update_overlap_winners();
                            if (page == Page::Mods) {
                                ShowWindow(overlap_targets, SW_SHOW);
                                ShowWindow(overlap_winners, SW_SHOW);
                            }
                        }
                        render_overlap_report();
                    } else {
                        mod_overlap_report = L"Overlap check failed. " + widen(result->status().message);
                    }
                }
            });
        SetTimer(window, task_timer, 50, nullptr);
    }

    void mod_order_changed(int selected) {
        ++mod_order_revision;
        clear_overlap_results();
        update_page(selected);
    }

    void read_initfs() {
        using Archive = core::Result<std::vector<sdk::InitFsEntry>>;
        auto archive = std::make_shared<Archive>(core::Status::Error("Could not read InitFS."));
        asset_io_pending = true;
        EnableWindow(open, FALSE);
        update_asset_buttons();
        update_page_detail();
        SetWindowTextW(status, L"Reading InitFS…");
        tasks.enqueue("Read InitFS", core::TaskLane::Io,
            [root = game_path, archive](core::TaskContext&) {
                *archive = sdk::read_game_initfs(root);
                return archive->ok();
            },
            [this, archive](bool succeeded) {
                KillTimer(window, task_timer);
                asset_io_pending = false;
                EnableWindow(open, TRUE);
                update_asset_buttons();
                if (succeeded) {
                    initfs_entries = std::move(*archive).value();
                    initfs_ready = true;
                }
                if (page == Page::InitFs) {
                    update_page();
                }
                SetWindowTextW(status, succeeded ? L"InitFS loaded." : widen(archive->status().message).c_str());
            });
        SetTimer(window, task_timer, 50, nullptr);
    }

    void export_initfs_replacement(std::string name) {
        const auto input_path = pick_file(L"Choose replacement payload", {L"All files", L"*.*"});
        if (!input_path) {
            return;
        }
        const auto output_path = pick_file(L"Save new InitFS archive", {L"All files", L"*.*"},
                                           L"initfs_win32.edited", nullptr, true);
        if (!output_path) {
            return;
        }
        auto result = std::make_shared<core::Status>(core::Status::Error("Could not read the replacement file."));
        asset_io_pending = true;
        EnableWindow(open, FALSE);
        update_asset_buttons();
        update_page_detail();
        SetWindowTextW(status, L"Rebuilding InitFS…");
        tasks.enqueue("Export edited InitFS", core::TaskLane::Io,
            [root = game_path, name = std::move(name), input_path = *input_path,
             output_path = *output_path, result](core::TaskContext&) {
                std::ifstream input(input_path, std::ios::binary | std::ios::ate);
                const auto size = static_cast<std::streamoff>(input.tellg());
                constexpr auto max_payload_size = 64 * 1024 * 1024;
                if (size < 0 || size > max_payload_size) {
                    *result = core::Status::Error("Could not read the replacement file or it exceeds 64 MiB.");
                    return false;
                }
                std::vector<std::uint8_t> payload(static_cast<std::size_t>(size));
                input.seekg(0);
                if (!payload.empty() && !input.read(reinterpret_cast<char*>(payload.data()), size)) {
                    return false;
                }
                const auto archive = sdk::replace_game_initfs_entry(root, name, payload);
                if (!archive) {
                    *result = archive.status();
                    return false;
                }
                const auto output = CreateFileW(output_path.c_str(), GENERIC_WRITE, 0, nullptr,
                                                CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (output == INVALID_HANDLE_VALUE) {
                    *result = core::Status::Error("Could not create the archive. Choose a new output file.");
                    return false;
                }
                const auto& bytes = archive.value();
                const auto byte_count = static_cast<DWORD>(bytes.size());
                DWORD written = 0;
                const bool complete = WriteFile(output, bytes.data(), byte_count, &written, nullptr) &&
                                      written == byte_count && FlushFileBuffers(output);
                CloseHandle(output);
                if (!complete) {
                    DeleteFileW(output_path.c_str());
                    *result = core::Status::Error("Could not write the InitFS archive.");
                    return false;
                }
                *result = core::Status::Ok();
                return true;
            },
            [this, result](bool succeeded) {
                KillTimer(window, task_timer);
                asset_io_pending = false;
                EnableWindow(open, TRUE);
                update_asset_buttons();
                update_page_detail();
                SetWindowTextW(status, succeeded ? L"Edited InitFS archive exported." :
                                                   widen(result->message).c_str());
            });
        SetTimer(window, task_timer, 50, nullptr);
    }

    void export_payload(std::wstring name, std::span<const std::byte> bytes) {
        const auto file = std::filesystem::path(name).filename();
        const auto path = pick_file(L"Export payload", {L"All files", L"*.*"}, file.c_str());
        if (!path) {
            return;
        }
        auto buffer = std::make_shared<std::vector<std::byte>>(bytes.begin(), bytes.end());
        auto result = std::make_shared<core::Status>(core::Status::Error("Could not write the payload."));
        asset_io_pending = true;
        EnableWindow(open, FALSE);
        update_asset_buttons();
        update_page_detail();
        SetWindowTextW(status, L"Exporting payload…");
        tasks.enqueue("Export payload", core::TaskLane::Io,
            [path = *path, buffer, result](core::TaskContext&) {
                std::ofstream output(path, std::ios::binary);
                if (!buffer->empty()) {
                    output.write(reinterpret_cast<const char*>(buffer->data()),
                                 static_cast<std::streamsize>(buffer->size()));
                }
                output.close();
                if (output) {
                    *result = core::Status::Ok();
                }
                return result->ok;
            },
            [this, result](bool succeeded) {
                KillTimer(window, task_timer);
                asset_io_pending = false;
                EnableWindow(open, TRUE);
                update_asset_buttons();
                update_page_detail();
                SetWindowTextW(status, succeeded ? L"Payload exported." : widen(result->message).c_str());
            });
        SetTimer(window, task_timer, 50, nullptr);
    }

    void update_project_overlay() {
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const auto& asset = index.records[i];
            entries[i].edited = asset.kind == sdk::AssetKind::Ebx && session->project.edits.contains(asset.name);
        }
        refresh();
        update_page();
    }

    void update_metadata(int field) {
        if (populating_page || !project_available()) {
            return;
        }
        auto& project = session->project;
        const std::array fields{&project.title, &project.author, &project.version};
        *fields[field] = search_text(metadata_edits[field]);
        session->dirty = true;
        update_page_detail();
    }

    void new_project() {
        if (!project_available()) {
            return;
        }
        if (session->dirty) {
            SetWindowTextW(status, L"Save the current project before creating another.");
            return;
        }
        *session = ProjectSession{};
        update_project_overlay();
        SetWindowTextW(status, L"New project.");
    }

    void page_action(ControlId action) {
        const auto selected = page_selection();
        const bool has_selection = selected >= 0;
        const bool first = action == page_primary;
        switch (page) {
        case Page::Project:
            if (project_available() && has_selection) {
                const auto key = project_rows[selected];
                if (first) {
                    const auto& payload = project_edit(key).bytes;
                    if (payload) {
                        const auto extension = asset_extensions[static_cast<std::size_t>(key.first) - 1];
                        export_payload(widen(key.second) + L"." + extension, std::as_bytes(std::span(*payload)));
                    }
                } else {
                    if (key.first == modding::ProjectResourceKind::Ebx) {
                        session->project.edits.erase(key.second);
                    } else {
                        session->project.other_resources.erase(key);
                    }
                    session->dirty = true;
                    update_project_overlay();
                    SetWindowTextW(status, L"Resource removed from the project.");
                }
            }
            break;
        case Page::Settings:
            if (first && !asset_io_pending) {
                clear_cached_assets();
            }
            break;
        case Page::InitFs:
            if (project_available() && first) {
                read_initfs();
            } else if (project_available() && has_selection) {
                const auto& entry = initfs_entries[selected];
                if (action == initfs_replace) {
                    export_initfs_replacement(entry.name);
                } else if (action == page_secondary) {
                    export_payload(widen(entry.name), std::as_bytes(std::span(entry.payload)));
                }
            }
            break;
        case Page::Cosmetics:
            if (!project_available() || !has_selection) {
                break;
            }
            if (action == page_secondary) {
                stage_ebx_replacement(static_cast<std::size_t>(selected), true);
            } else if (first) {
                const auto name = widen(index.records[selected].name);
                TabCtrl_SetCurSel(navigation, static_cast<int>(Page::Assets));
                show_page(Page::Assets);
                SendMessageW(kind, CB_SETCURSEL, 0, 0);
                SendMessageW(type_filter, CB_SETCURSEL, 0, 0);
                SendMessageW(edited_only, BM_SETCHECK, BST_UNCHECKED, 0);
                SetWindowTextW(search, name.c_str());
                KillTimer(window, search_timer);
                refresh();
            }
            break;
        case Page::Mods:
            if (action == page_overlaps) {
                scan_mod_overlaps();
            } else if (first) {
                const auto path = pick_file(L"Add mod", {L"Frosty mod (*.fbmod)", L"*.fbmod"});
                if (!path) {
                    return;
                }
                std::ifstream input(*path, std::ios::binary);
                constexpr std::array magic{'F', 'R', 'O', 'S', 'T', 'Y', '\0', '\1'};
                std::array<char, magic.size()> header{};
                if (!input.read(header.data(), header.size()) || header != magic) {
                    SetWindowTextW(status, L"The selected file does not have a Frosty mod header.");
                    return;
                }
                const auto duplicate = std::ranges::any_of(mod_order, [&path](const ModEntry& mod) {
                    std::error_code error;
                    return std::filesystem::equivalent(mod.path, *path, error);
                });
                if (!duplicate) {
                    mod_order.push_back({*path});
                    mod_order_changed(static_cast<int>(mod_order.size() - 1));
                }
            } else if (has_selection) {
                auto next = selected;
                if (action == page_secondary) {
                    mod_order.erase(mod_order.begin() + selected);
                } else {
                    next += action == page_up ? -1 : 1;
                    if (next < 0 || static_cast<std::size_t>(next) >= mod_order.size()) {
                        return;
                    }
                    std::swap(mod_order[selected], mod_order[next]);
                }
                mod_order_changed(static_cast<int>(next));
            }
            break;
        case Page::Maps:
        case Page::Scene:
            if (first) {
                if (auto path = pick_file(L"Choose scene", {L"Blender or FBX scene", L"*.blend;*.fbx"})) {
                    scene_source = std::move(*path);
                    update_page_detail();
                }
            } else if (page == Page::Scene && _wcsicmp(scene_source.extension().c_str(), L".blend") == 0) {
                const auto result = ShellExecuteW(window, L"open", scene_source.c_str(), nullptr, nullptr,
                                                  SW_SHOWNORMAL);
                if (reinterpret_cast<INT_PTR>(result) <= 32) {
                    SetWindowTextW(status, L"Could not open the scene. Check the Windows .blend file association.");
                }
            }
            break;
        case Page::Assets:
            break;
        }
    }

    void insert_item(HTREEITEM parent, std::wstring label, LPARAM data, bool has_children) const {
        TVINSERTSTRUCTW item{};
        item.hParent = parent;
        item.hInsertAfter = TVI_FIRST;
        item.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
        item.item.pszText = label.data();
        item.item.lParam = data;
        item.item.cChildren = has_children;
        TreeView_InsertItem(tree, &item);
    }

    void populate(HTREEITEM parent, const AssetFolder& folder) const {
        for (auto it = folder.assets.rbegin(); it != folder.assets.rend(); ++it) {
            const auto name = entries[*it].name;
            const auto label = name.substr(name.rfind('/') + 1);
            // Odd item data identifies an asset index. Folder objects are aligned.
            insert_item(parent, widen(label), static_cast<LPARAM>(*it * 2 + 1), false);
        }
        for (auto it = folder.folders.rbegin(); it != folder.folders.rend(); ++it) {
            const auto& [name, child] = *it;
            insert_item(parent, widen(name) + L" (" + std::to_wstring(child.asset_count) + L")",
                        reinterpret_cast<LPARAM>(&child), true);
        }
    }

    void refresh() {
        const auto selected = SendMessageW(kind, CB_GETCURSEL, 0, 0);
        if (!loaded || selected < 0) {
            return;
        }
        const auto query = search_text(search);
        const bool can_filter_type = browser_kinds[selected] == AssetKind::Ebx && !asset_types.empty();
        EnableWindow(type_filter, can_filter_type);
        const auto type = SendMessageW(type_filter, CB_GETCURSEL, 0, 0);
        auto filtered = build_asset_tree(entries, {
            .search = query,
            .type = can_filter_type && type > 0 ? asset_types[type - 1] : std::string_view{},
            .kind = browser_kinds[selected],
            .edited_only = SendMessageW(edited_only, BM_GETCHECK, 0, 0) == BST_CHECKED,
        });
        SendMessageW(tree, WM_SETREDRAW, FALSE, 0);
        TreeView_DeleteAllItems(tree);
        folders = std::move(filtered);
        populate(TVI_ROOT, folders);
        SendMessageW(tree, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(tree, nullptr, TRUE);
        inspect(0);
        if (!scan_id && !asset_io_pending) {
            const auto count = folders.asset_count;
            const auto summary = count == 0 ? std::wstring(L"No matching assets.") :
                std::to_wstring(count) + (count == 1 ? L" asset" : L" assets");
            SetWindowTextW(status, summary.c_str());
        }
    }

    void update_asset_buttons() const {
        const bool enabled = (selection & 1) && !scan_id && !asset_io_pending;
        const auto selected = static_cast<std::size_t>(selection) / 2;
        EnableWindow(export_button, enabled);
        EnableWindow(import_button, enabled && index.records[selected].kind == sdk::AssetKind::Ebx);
        EnableWindow(revert_button, enabled && entries[selected].edited);
        if (page == Page::Project) {
            for (const auto edit : metadata_edits) {
                EnableWindow(edit, project_available());
            }
        }
    }

    void audio_action(ControlId action) {
        if (!inspection.audio || page != Page::Assets || TabCtrl_GetCurSel(inspector_tabs) != 3) {
            return;
        }
        MMRESULT error = MMSYSERR_NOERROR;
        switch (action) {
        case audio_play:
            error = audio_player.play(*inspection.audio);
            break;
        case audio_pause:
            error = audio_player.pause();
            break;
        case audio_stop:
            audio_player.stop();
            break;
        }
        wchar_t message[256]{};
        if (error && waveOutGetErrorTextW(error, message, static_cast<UINT>(std::size(message))) == MMSYSERR_NOERROR) {
            SetWindowTextW(audio_caption, message);
        } else {
            SetWindowTextW(audio_caption, inspection.audio_caption.c_str());
        }
    }

    void show_inspection_view() {
        const int tab = TabCtrl_GetCurSel(inspector_tabs);
        const bool show_texture = tab == 2;
        const bool show_audio = page == Page::Assets && tab == 3;
        const bool show_mesh = page == Page::Assets && tab == 4;
        for (const auto child : {mesh_panel, mesh_picker, mesh_sections, mesh_caption}) {
            ShowWindow(child, show_mesh ? SW_SHOW : SW_HIDE);
        }
        if (show_mesh) {
            SetWindowTextW(mesh_caption, inspection.mesh_caption.c_str());
            ComboBox_ResetContent(mesh_picker);
            if (inspection.mesh_lod_count) {
                for (std::size_t i = 0; i < inspection.mesh_lod_count; ++i) {
                    const auto label = L"LOD " + std::to_wstring(i);
                    ComboBox_AddString(mesh_picker, label.c_str());
                }
                ComboBox_SetCurSel(mesh_picker, static_cast<int>(inspection.mesh_lod));
            }
            EnableWindow(mesh_picker, inspection.mesh_lod_count > 1);
            ComboBox_ResetContent(mesh_sections);
            ComboBox_AddString(mesh_sections, L"All sections");
            if (inspection.mesh) {
                const auto& sections = inspection.mesh->sections;
                for (std::size_t i = 0; i < sections.size(); ++i) {
                    auto label = L"Section " + std::to_wstring(i + 1);
                    if (!sections[i].material_name.empty()) {
                        label += L" · " + widen(sections[i].material_name);
                    }
                    ComboBox_AddString(mesh_sections, label.c_str());
                }
            }
            ComboBox_SetCurSel(mesh_sections, inspection.mesh_section_choice);
            EnableWindow(mesh_sections, inspection.mesh && !inspection.mesh->sections.empty());
        }
        mesh_viewport.set_mesh(inspection.mesh, false);
        for (const auto child : {audio_caption, play_button, pause_button, stop_button}) {
            ShowWindow(child, show_audio ? SW_SHOW : SW_HIDE);
        }
        if (show_audio) {
            SetWindowTextW(audio_caption, inspection.audio_caption.c_str());
            for (const auto button : {play_button, pause_button, stop_button}) {
                EnableWindow(button, inspection.audio != nullptr);
            }
        } else {
            audio_player.stop();
        }
        ShowWindow(inspector, page == Page::Assets && !show_texture && !show_audio && !show_mesh ? SW_SHOW : SW_HIDE);
        ShowWindow(texture_panel, page == Page::Assets && show_texture ? SW_SHOW : SW_HIDE);
        if (show_texture) {
            SetWindowTextW(texture_panel, inspection.texture_caption.c_str());
            InvalidateRect(texture_panel, nullptr, FALSE);
            return;
        }
        const bool show_bytes = tab == 1;
        const auto font = show_bytes ? GetStockObject(ANSI_FIXED_FONT)
                                     : ui_font ? ui_font : GetStockObject(DEFAULT_GUI_FONT);
        SendMessageW(inspector, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SetWindowTextW(inspector, (show_bytes ? inspection.bytes : inspection.details).c_str());
    }

    void draw_texture(const DRAWITEMSTRUCT& item) const {
        const auto dc = item.hDC;
        RECT area = item.rcItem;
        FillRect(dc, &area, GetSysColorBrush(COLOR_WINDOW));
        InflateRect(&area, -10, -8);
        if (area.right <= area.left || area.bottom <= area.top) {
            return;
        }
        const auto saved = SaveDC(dc);
        if (saved == 0) {
            return;
        }
        SelectObject(dc, ui_font ? ui_font : GetStockObject(DEFAULT_GUI_FONT));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
        const auto& caption = inspection.texture_caption;
        RECT text_area = area;
        const auto text_flags = DT_NOPREFIX | DT_WORDBREAK;
        DrawTextW(dc, caption.c_str(), -1, &text_area, text_flags | DT_CALCRECT);
        DrawTextW(dc, caption.c_str(), -1, &area, text_flags);
        area.top = text_area.bottom + 8;

        if (inspection.texture && area.bottom > area.top) {
            const auto& image = *inspection.texture;
            const auto scale = std::min({1.0, static_cast<double>(area.right - area.left) / image.width,
                                              static_cast<double>(area.bottom - area.top) / image.height});
            const int width = std::max(1, static_cast<int>(image.width * scale));
            const int height = std::max(1, static_cast<int>(image.height * scale));
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(info.bmiHeader);
            info.bmiHeader.biWidth = image.width;
            info.bmiHeader.biHeight = -image.height;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, nullptr);
            StretchDIBits(dc, area.left + (area.right - area.left - width) / 2,
                          area.top + (area.bottom - area.top - height) / 2, width, height,
                          0, 0, image.width, image.height, image.bgra.data(), &info, DIB_RGB_COLORS, SRCCOPY);
        }
        RestoreDC(dc, saved);
    }

    void inspect(LPARAM data, std::size_t lod = 0, std::size_t known_lod_count = 0) {
        audio_player.stop();
        if (!known_lod_count) {
            mesh_viewport.set_mesh({}, true);
        }
        const auto generation = ++inspection_generation;
        if (inspection_id) {
            tasks.cancel(inspection_id);
            inspection_id = 0;
            KillTimer(window, inspection_timer);
        }
        selection = data;
        update_asset_buttons();
        if (!(data & 1)) {
            inspection = {};
            show_inspection_view();
            return;
        }
        const auto& asset = index.records[static_cast<std::size_t>(data) / 2];
        const auto it = std::ranges::find(kinds, asset.kind);
        auto heading = widen(asset.name) + L"\r\n\r\n" + kind_labels[it - kinds.begin()] + L"\r\n";
        if (!asset.type.empty()) {
            heading += widen(asset.type) + L"\r\n";
        }
        const bool is_ebx = asset.kind == sdk::AssetKind::Ebx;
        const auto& edits = session->project.edits;
        const auto edit = edits.find(asset.name);
        const auto replacement = !is_ebx || edit == edits.end() ? EditBytes{} : edit->second.bytes;
        if (replacement) {
            heading += L"Source: Project replacement\r\n";
        }
        inspection = {heading + L"\r\nLoading…", L"Loading…", L"Loading…", {}};
        inspection.audio_caption = L"Loading…";
        inspection.mesh_caption = L"Loading…";
        show_inspection_view();

        auto result = std::make_shared<InspectionViews>(InspectionViews{
            heading + L"\r\nCould not read asset.", L"Could not read asset.", L"Could not read asset.", {}});
        result->mesh_lod = lod;
        result->mesh_lod_count = known_lod_count;
        result->mesh_caption = L"Could not read asset.";
        inspection_id = tasks.enqueue("Inspect asset", core::TaskLane::Io,
            [root = game_path, name = asset.name, kind = asset.kind, is_ebx, replacement, lod,
             heading = std::move(heading), result](core::TaskContext& context) mutable {
                sdk::ExtractedAsset native;
                sdk::FrostbiteAssetManager manager;
                if (!replacement) {
                    const auto loaded = manager.load(root);
                    if (!loaded) {
                        result->bytes = widen(loaded.message);
                        result->details = heading + L"\r\n" + result->bytes;
                        result->texture_caption = result->bytes;
                        result->audio_caption = result->bytes;
                        result->mesh_caption = result->bytes;
                        return false;
                    }
                    if (context.is_cancelled()) {
                        return false;
                    }
                    auto extracted = manager.read_asset(kind, name);
                    if (!extracted) {
                        result->bytes = widen(extracted.status().message);
                        result->details = heading + L"\r\n" + result->bytes;
                        result->texture_caption = result->bytes;
                        result->audio_caption = result->bytes;
                        result->mesh_caption = result->bytes;
                        return false;
                    }
                    native = std::move(extracted).value();
                    heading += std::to_wstring(native.encoded_size) + L" encoded bytes\r\n";
                    heading += L"Superbundle: " + widen(native.superbundle) + L"\r\n";
                    if (!native.bundle.empty()) {
                        heading += L"Bundle: " + widen(native.bundle) + L"\r\n";
                    }
                }
                if (context.is_cancelled()) {
                    return false;
                }
                const auto& bytes = replacement ? *replacement : native.bytes;
                result->details = heading + std::to_wstring(bytes.size()) + L" decoded bytes\r\n";
                result->bytes = widen(format_byte_preview(bytes));
                result->texture_caption = L"Select a texture asset to preview.";
                result->mesh_caption = L"Select a mesh EBX or MeshSet resource to preview.";
                const auto preview = [&](const sdk::ExtractedAsset& resource) {
                    if (resource.resource_type != sdk::texture_resource_type) {
                        return;
                    }
                    auto decoded = sdk::read_texture_preview(manager, resource, context.stop_token());
                    if (!decoded) {
                        result->texture_caption = widen(decoded.status().message);
                        return;
                    }
                    auto& image = decoded.value();
                    result->texture_caption = std::to_wstring(image.source_width) + L" × " +
                        std::to_wstring(image.source_height) + L"  ·  " + widen(image.format) +
                        L"  ·  Mip " + std::to_wstring(image.mip + 1) + L" of " + std::to_wstring(image.mip_count);
                    if (image.slices > 1) {
                        result->texture_caption += L"  ·  Slice 1 of " + std::to_wstring(image.slices);
                    }
                    result->texture = std::move(image);
                };
                const auto preview_mesh = [&](const sdk::ExtractedAsset& resource) {
                    auto decoded = sdk::read_mesh_lod(manager, resource, lod, context.stop_token());
                    if (!decoded) {
                        result->mesh_caption = widen(decoded.status().message);
                        return;
                    }
                    result->mesh_lod_count = decoded.value().lod_count;
                    result->mesh_caption = L"Drag to orbit · Wheel to zoom · F to fit";
                    result->mesh = std::make_shared<sdk::MeshLod>(std::move(decoded).value());
                };
                if (kind == sdk::AssetKind::Resource) {
                    preview(native);
                    if (native.resource_type == sdk::mesh_set_resource_type && !context.is_cancelled()) {
                        preview_mesh(native);
                    }
                }
                if (!is_ebx) {
                    return true;
                }
                const auto type = sdk::read_ebx_root_type(bytes);
                if ((type == "NewWaveAsset" || type == "LocalizedWaveAsset") && !context.is_cancelled()) {
                    const auto loaded = replacement ? manager.load(root) : core::Status::Ok();
                    if (loaded) {
                        auto audio = decode_audio_preview(manager, bytes, context.stop_token());
                        if (audio) {
                            result->audio = std::move(audio).value();
                            result->audio_caption = L"Audio preview ready.";
                        } else {
                            result->audio_caption = widen(audio.status().message);
                        }
                    } else {
                        result->audio_caption = widen(loaded.message);
                    }
                }
                if (const auto rid = sdk::read_ebx_texture_resource(bytes); rid && !context.is_cancelled()) {
                    const auto loaded = replacement ? manager.load(root) : core::Status::Ok();
                    if (loaded) {
                        const auto resource = manager.read_resource(*rid);
                        if (resource) {
                            preview(resource.value());
                        } else {
                            result->texture_caption = widen(resource.status().message);
                        }
                    } else {
                        result->texture_caption = widen(loaded.message);
                    }
                }

                if (const auto rid = sdk::read_ebx_mesh_resource(bytes); rid && !context.is_cancelled()) {
                    const auto loaded = replacement ? manager.load(root) : core::Status::Ok();
                    if (!loaded) {
                        result->mesh_caption = widen(loaded.message);
                    } else if (!context.is_cancelled()) {
                        const auto resource = manager.read_resource(*rid);
                        if (resource) {
                            preview_mesh(resource.value());
                        } else {
                            result->mesh_caption = widen(resource.status().message);
                        }
                    }
                }

                result->details += L"\r\nProperties\r\n";
                const auto properties = sdk::describe_ebx_properties(bytes);
                for (const wchar_t character : widen(properties ? properties.value() : properties.status().message)) {
                    if (character == L'\n') {
                        result->details += L'\r';
                    }
                    result->details += character;
                }
                return properties.ok();
            },
            [this, generation, result](bool) {
                if (generation != inspection_generation) {
                    return;
                }
                inspection_id = 0;
                KillTimer(window, inspection_timer);
                inspection = std::move(*result);
                show_inspection_view();
            });
        SetTimer(window, inspection_timer, 50, nullptr);
    }

    void export_selected() {
        if (!IsWindowEnabled(export_button)) {
            return;
        }
        const auto asset = index.records[static_cast<std::size_t>(selection) / 2];
        const auto& edits = session->project.edits;
        const auto edit = asset.kind == sdk::AssetKind::Ebx ? edits.find(asset.name) : edits.end();
        const auto replacement = edit == edits.end() ? EditBytes{} : edit->second.bytes;
        const auto filename = widen(asset.name.substr(asset.name.rfind('/') + 1));
        const auto kind_index = std::ranges::find(kinds, asset.kind) - kinds.begin();
        const auto* extension = asset_extensions[kind_index];
        const COMDLG_FILTERSPEC file_types[]{export_file_types[kind_index], {L"All files (*.*)", L"*.*"}};
        Microsoft::WRL::ComPtr<IFileSaveDialog> dialog;
        if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(dialog.GetAddressOf()))) ||
            FAILED(dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_OVERWRITEPROMPT)) ||
            FAILED(dialog->SetTitle(L"Export raw asset")) ||
            FAILED(dialog->SetFileTypes(static_cast<UINT>(std::size(file_types)), file_types)) ||
            FAILED(dialog->SetDefaultExtension(extension)) ||
            FAILED(dialog->SetFileName((filename + L"." + extension).c_str()))) {
            SetWindowTextW(status, L"Could not open the save dialog.");
            return;
        }
        const auto shown = dialog->Show(window);
        if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            return;
        }
        Microsoft::WRL::ComPtr<IShellItem> destination;
        PWSTR path = nullptr;
        if (FAILED(shown) || FAILED(dialog->GetResult(destination.GetAddressOf())) ||
            FAILED(destination->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            SetWindowTextW(status, L"Could not read the export destination.");
            return;
        }
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned_path(path, &CoTaskMemFree);
        auto result = std::make_shared<core::Status>(core::Status::Error("Could not export the asset."));
        asset_io_pending = true;
        update_asset_buttons();
        EnableWindow(open, FALSE);
        SetWindowTextW(status, L"Exporting raw asset…");
        tasks.enqueue("Export raw asset", core::TaskLane::Io,
            [root = game_path, asset, replacement, output_path = std::filesystem::path(owned_path.get()), result]
            (core::TaskContext&) {
                try {
                    std::vector<char> native;
                    if (!replacement) {
                        sdk::FrostbiteAssetManager manager;
                        *result = manager.load(root);
                        if (!*result) {
                            return false;
                        }
                        auto extracted = manager.read_asset(asset.kind, asset.name);
                        if (!extracted) {
                            *result = extracted.status();
                            return false;
                        }
                        native = std::move(extracted).value().bytes;
                    }
                    const auto& bytes = replacement ? *replacement : native;
                    std::ofstream output(output_path, std::ios::binary);
                    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                    output.close();
                    *result = output ? core::Status::Ok() : core::Status::Error("Could not write the export file.");
                } catch (const std::exception& error) {
                    *result = core::Status::Error(error.what());
                }
                return result->ok;
            },
            [this, result, name = widen(asset.name)](bool succeeded) {
                KillTimer(window, task_timer);
                asset_io_pending = false;
                update_asset_buttons();
                EnableWindow(open, TRUE);
                const auto message = succeeded ? L"Exported " + name : widen(result->message);
                SetWindowTextW(status, message.c_str());
            });
        SetTimer(window, task_timer, 50, nullptr);
    }

    void import_selected() {
        if (IsWindowEnabled(import_button)) {
            stage_ebx_replacement(static_cast<std::size_t>(selection) / 2, false);
        }
    }

    void stage_ebx_replacement(std::size_t selected, bool verify_installed_partition) {
        Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
        const COMDLG_FILTERSPEC filter{L"EBX files", L"*.ebx"};
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(dialog.GetAddressOf()))) ||
            FAILED(dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST)) ||
            FAILED(dialog->SetFileTypes(1, &filter)) || FAILED(dialog->SetTitle(L"Import EBX"))) {
            SetWindowTextW(status, L"Could not open the EBX picker.");
            return;
        }
        const auto shown = dialog->Show(window);
        if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            return;
        }
        Microsoft::WRL::ComPtr<IShellItem> source;
        PWSTR path = nullptr;
        if (FAILED(shown) || FAILED(dialog->GetResult(source.GetAddressOf())) ||
            FAILED(source->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            SetWindowTextW(status, L"Could not read the selected EBX path.");
            return;
        }
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned_path(path, &CoTaskMemFree);
        using ImportResult = core::Result<EditBytes>;
        auto result = std::make_shared<ImportResult>(core::Status::Error("Could not read the EBX file."));
        asset_io_pending = true;
        update_asset_buttons();
        update_page_detail();
        EnableWindow(open, FALSE);
        SetWindowTextW(status, L"Importing EBX…");
        tasks.enqueue("Import EBX", core::TaskLane::Io,
            [input_path = std::filesystem::path(owned_path.get()), result, root = game_path,
             name = index.records[selected].name, verify_installed_partition](core::TaskContext&) {
                try {
                    std::ifstream input(input_path, std::ios::binary | std::ios::ate);
                    const auto size = static_cast<std::streamoff>(input.tellg());
                    if (size < 0) {
                        return false;
                    }
                    constexpr auto max_riff_size = std::uint64_t{std::numeric_limits<std::uint32_t>::max()} + 8;
                    if (size < 12 || static_cast<std::uint64_t>(size) > max_riff_size) {
                        *result = core::Status::Error("Invalid EBX file size.");
                        return false;
                    }
                    auto bytes = std::make_shared<std::vector<char>>(static_cast<std::size_t>(size));
                    input.seekg(0);
                    if (!input.read(bytes->data(), size)) {
                        return false;
                    }
                    const auto inspection = sdk::inspect_ebx(*bytes);
                    if (!inspection) {
                        *result = inspection.status();
                        return false;
                    }
                    if (verify_installed_partition) {
                        const auto replacement = sdk::read_ebx_partition_guid(*bytes);
                        if (!replacement) {
                            *result = replacement.status();
                            return false;
                        }
                        sdk::FrostbiteAssetManager manager;
                        const auto loaded = manager.load(root);
                        if (!loaded) {
                            *result = loaded;
                            return false;
                        }
                        const auto original = manager.read_asset(sdk::AssetKind::Ebx, name);
                        if (!original) {
                            *result = original.status();
                            return false;
                        }
                        const auto installed = sdk::read_ebx_partition_guid(original.value().bytes);
                        if (!installed) {
                            *result = installed.status();
                            return false;
                        }
                        if (!std::ranges::equal(replacement.value(), installed.value())) {
                            *result = core::Status::Error("The EBX partition GUID does not match the selected cosmetic.");
                            return false;
                        }
                    }
                    *result = EditBytes(std::move(bytes));
                    return true;
                } catch (const std::exception& error) {
                    *result = core::Status::Error(error.what());
                    return false;
                }
            },
            [this, result, selected](bool succeeded) {
                KillTimer(window, task_timer);
                asset_io_pending = false;
                EnableWindow(open, TRUE);
                if (!succeeded) {
                    update_asset_buttons();
                    update_page_detail();
                    SetWindowTextW(status, widen(result->status().message).c_str());
                    return;
                }
                const auto& name = index.records[selected].name;
                session->project.edits[name].bytes = std::move(*result).value();
                session->dirty = true;
                const bool refresh_edited_tree = !entries[selected].edited &&
                    SendMessageW(edited_only, BM_GETCHECK, 0, 0) == BST_CHECKED;
                entries[selected].edited = true;
                if (refresh_edited_tree) {
                    refresh();
                } else {
                    inspect(selection);
                }
                if (page == Page::Project) {
                    update_page();
                } else {
                    update_page_detail();
                }
                SetWindowTextW(status, (L"Imported " + widen(name)).c_str());
            });
        SetTimer(window, task_timer, 50, nullptr);
    }

    void revert_selected() {
        if (!IsWindowEnabled(revert_button)) {
            return;
        }
        const auto selected = static_cast<std::size_t>(selection) / 2;
        const auto& name = index.records[selected].name;
        session->project.edits.erase(name);
        session->dirty = true;
        entries[selected].edited = false;
        if (SendMessageW(edited_only, BM_GETCHECK, 0, 0) == BST_CHECKED) {
            refresh();
        } else {
            inspect(selection);
        }
        SetWindowTextW(status, (L"Reverted " + widen(name)).c_str());
    }

    void start_scan(std::filesystem::path path) {
        using ScanResult = core::Result<sdk::AssetIndex>;
        auto result = std::make_shared<ScanResult>(core::Status::Error("Could not index the installation."));
        SetWindowTextW(open, L"Cancel scan");
        SetWindowTextW(status, L"Loading game assets and EBX types…");
        scan_id = tasks.enqueue("Index game assets", core::TaskLane::Io,
            [path, result](core::TaskContext& context) {
                try {
                    *result = sdk::load_asset_index(path, true, sdk::AssetIndexDetail::EbxTypes, context.stop_token());
                } catch (const std::exception& error) {
                    *result = core::Status::Error(error.what());
                }
                return result->ok();
            },
            [this, result, path](bool succeeded) {
                KillTimer(window, task_timer);
                scan_id = 0;
                update_asset_buttons();
                SetWindowTextW(open, L"Open game folder…");
                EnableWindow(open, TRUE);
                if (cancelling) {
                    cancelling = false;
                    SetWindowTextW(status, L"Scan cancelled.");
                    return;
                }
                if (!succeeded) {
                    SetWindowTextW(status, widen(result->status().message).c_str());
                    return;
                }
                TreeView_DeleteAllItems(tree);
                entries.clear();
                asset_types.clear();
                index = std::move(*result).value();
                if (path != game_path) {
                    initfs_entries.clear();
                    initfs_ready = false;
                }
                game_path = path;
                std::error_code path_error;
                const auto edit_key = std::filesystem::weakly_canonical(path, path_error);
                session = &projects_by_game[path_error ? path.lexically_normal() : edit_key];
                entries.reserve(index.records.size());
                for (const auto& asset : index.records) {
                    const auto it = std::ranges::find(kinds, asset.kind);
                    if (!asset.type.empty()) {
                        asset_types.push_back(asset.type);
                    }
                    entries.push_back({asset.name, asset.type, browser_kinds[it - kinds.begin()],
                                       asset.kind == sdk::AssetKind::Ebx && session->project.edits.contains(asset.name)});
                }
                std::ranges::sort(asset_types);
                const auto duplicates = std::ranges::unique(asset_types);
                asset_types.erase(duplicates.begin(), duplicates.end());
                SendMessageW(type_filter, CB_RESETCONTENT, 0, 0);
                SendMessageW(type_filter, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"All types"));
                for (const auto type : asset_types) {
                    SendMessageW(type_filter, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(widen(type).c_str()));
                }
                SendMessageW(type_filter, CB_SETCURSEL, 0, 0);
                loaded = true;
                EnableWindow(search, TRUE);
                EnableWindow(kind, TRUE);
                EnableWindow(edited_only, TRUE);
                refresh();
            });
        update_asset_buttons();
        SetTimer(window, task_timer, 50, nullptr);
    }

    void project_dialog(ControlId operation) {
        if (!loaded || scan_id || asset_io_pending) {
            return;
        }
        const bool exporting = operation == export_mod;
        const bool save = operation == save_project || operation == project_save;
        if (exporting && !session->can_export()) {
            return;
        }
        if (operation == open_project && session->dirty) {
            SetWindowTextW(status, L"Save the current project before opening another.");
            return;
        }

        std::filesystem::path path = operation == project_save ? session->saved_path : std::filesystem::path{};
        if (path.empty()) {
            const COMDLG_FILTERSPEC filter = exporting ? COMDLG_FILTERSPEC{L"Frosty mod (*.fbmod)", L"*.fbmod"}
                : COMDLG_FILTERSPEC{L"ReSkate Studio project (*.fbproject)", L"*.fbproject"};
            auto selected = pick_file(exporting ? L"Export FBMOD" : save ? L"Save project" : L"Open project",
                                      filter, save || exporting ? L"" : nullptr,
                                      exporting ? L"fbmod" : L"fbproject");
            if (!selected) {
                return;
            }
            path = std::move(*selected);
        }
        std::error_code path_error;
        if (exporting && std::filesystem::equivalent(path, session->saved_path, path_error)) {
            SetWindowTextW(status, L"Choose an output file different from the saved project.");
            return;
        }
        auto project = std::make_shared<modding::EbxProject>();
        if (save || exporting) {
            *project = session->project;
        }
        auto result = std::make_shared<core::Status>(core::Status::Error("Project operation failed."));
        asset_io_pending = true;
        EnableWindow(open, FALSE);
        update_asset_buttons();
        SetWindowTextW(status, exporting ? L"Exporting FBMOD…" : save ? L"Saving project…" : L"Opening project…");
        tasks.enqueue("Project file", core::TaskLane::Io,
            [save, exporting, root = game_path, path, project, result](core::TaskContext&) {
                if (exporting) {
                    *result = modding::export_ebx_fbmod(path, root, *project);
                } else if (save) {
                    if (project->title.empty()) {
                        const auto title = path.stem().u8string();
                        project->title.assign(title.begin(), title.end());
                    }
                    if (project->head == 0) {
                        const auto layout = sdk::read_game_layout(root);
                        if (layout) {
                            project->head = layout.value().patch && layout.value().patch->head
                                ? *layout.value().patch->head : layout.value().base.head.value_or(0);
                        }
                    }
                    *result = modding::write_ebx_project(path, *project);
                } else {
                    auto opened = modding::read_ebx_project(path);
                    *result = opened.status();
                    if (opened) {
                        *project = std::move(opened).value();
                    }
                }
                return result->ok;
            },
            [this, save, exporting, path, project, result](bool succeeded) {
                KillTimer(window, task_timer);
                asset_io_pending = false;
                EnableWindow(open, TRUE);
                if (!succeeded) {
                    update_asset_buttons();
                    SetWindowTextW(status, widen(result->message).c_str());
                    return;
                }
                if (exporting) {
                    update_asset_buttons();
                    SetWindowTextW(status, (L"Exported " + path.filename().wstring()).c_str());
                    return;
                }
                session->project = std::move(*project);
                session->saved_path = path;
                session->dirty = false;
                std::size_t matched = 0;
                for (std::size_t i = 0; i < entries.size(); ++i) {
                    const auto& asset = index.records[i];
                    entries[i].edited = asset.kind == sdk::AssetKind::Ebx &&
                        session->project.edits.contains(asset.name);
                    matched += entries[i].edited;
                }
                if (!save) {
                    refresh();
                }
                update_asset_buttons();
                const auto missing = session->project.edits.size() - matched;
                auto message = (save ? L"Saved " : L"Opened ") + path.filename().wstring();
                if (!save && missing) {
                    message += L" (" + std::to_wstring(missing) + L" assets absent from this installation)";
                }
                SetWindowTextW(status, message.c_str());
            });
        SetTimer(window, task_timer, 50, nullptr);
    }

    void clear_cached_assets() {
        if (scan_id || MessageBoxW(window,
            L"Clear cached asset indexes for all game builds? Studio will rebuild them when needed.",
            L"Clear asset cache", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) {
            return;
        }
        const auto result = sdk::clear_asset_cache();
        SetWindowTextW(status, result ? L"Asset cache cleared." : widen(result.message).c_str());
    }

    void choose_game(bool executable = false) {
        if (scan_id) {
            cancelling = true;
            tasks.cancel(scan_id);
            EnableWindow(open, FALSE);
            SetWindowTextW(status, L"Cancelling scan…");
            return;
        }
        Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
        constexpr COMDLG_FILTERSPEC filter{L"Skate executable", L"Skate.exe"};
        const auto options = FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
            (executable ? FOS_FILEMUSTEXIST : FOS_PICKFOLDERS);
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(dialog.GetAddressOf()))) ||
            FAILED(dialog->SetOptions(options)) ||
            (executable && FAILED(dialog->SetFileTypes(1, &filter)))) {
            SetWindowTextW(status, L"Could not open the game picker.");
            return;
        }
        dialog->SetTitle(executable ? L"Select Skate.exe" : L"Select the Skate installation folder");
        const auto shown = dialog->Show(window);
        if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            return;
        }
        Microsoft::WRL::ComPtr<IShellItem> selected;
        PWSTR path = nullptr;
        if (FAILED(shown) || FAILED(dialog->GetResult(selected.GetAddressOf())) ||
            FAILED(selected->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            SetWindowTextW(status, L"Could not read the selected path.");
            return;
        }
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned_path(path, &CoTaskMemFree);
        const std::filesystem::path selected_path(owned_path.get());
        if (executable && _wcsicmp(selected_path.filename().c_str(), L"Skate.exe") != 0) {
            SetWindowTextW(status, L"Select a file named Skate.exe.");
            return;
        }
        start_scan(executable ? selected_path.parent_path() : selected_path);
    }
};

LRESULT CALLBACK workspace_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* state = reinterpret_cast<Workspace*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    switch (message) {
    case WM_NCCREATE:
        state = static_cast<Workspace*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        state->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        break;
    case WM_CREATE: {
        if (!state->create_controls()) {
            return -1;
        }
        const auto bar = CreateMenu();
        const auto file = CreatePopupMenu();
        AppendMenuW(file, MF_STRING, open_game_exe, L"Open Skate.exe…");
        AppendMenuW(file, MF_STRING, clear_cache, L"Clear asset cache…");
        AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(file, MF_STRING, project_new, L"New project");
        AppendMenuW(file, MF_STRING, open_project, L"Open project…");
        AppendMenuW(file, MF_STRING, project_save, L"Save project\tCtrl+S");
        AppendMenuW(file, MF_STRING, save_project, L"Save project as…");
        AppendMenuW(file, MF_STRING, export_mod, L"Export FBMOD…");
        AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(file), L"File");
        SetMenu(window, bar);
        return 0;
    }
    case WM_INITMENUPOPUP: {
        const auto menu = reinterpret_cast<HMENU>(wparam);
        const auto flags = state->loaded && !state->scan_id && !state->asset_io_pending ? MF_ENABLED : MF_GRAYED;
        EnableMenuItem(menu, open_game_exe, MF_BYCOMMAND |
            (state->scan_id || state->asset_io_pending ? MF_GRAYED : MF_ENABLED));
        EnableMenuItem(menu, clear_cache, MF_BYCOMMAND | (state->scan_id ? MF_GRAYED : MF_ENABLED));
        EnableMenuItem(menu, open_project, MF_BYCOMMAND | flags);
        EnableMenuItem(menu, save_project, MF_BYCOMMAND | flags);
        EnableMenuItem(menu, project_save, MF_BYCOMMAND | flags);
        EnableMenuItem(menu, project_new, MF_BYCOMMAND | flags);
        EnableMenuItem(menu, export_mod, MF_BYCOMMAND |
            (flags == MF_ENABLED && state->session->can_export() ? MF_ENABLED : MF_GRAYED));
        return 0;
    }
    case WM_SIZE:
        state->resize(LOWORD(lparam), HIWORD(lparam));
        return 0;
    case WM_DRAWITEM:
        if (wparam == texture_preview) {
            state->draw_texture(*reinterpret_cast<const DRAWITEMSTRUCT*>(lparam));
            return TRUE;
        }
        break;
    case WM_SETTINGCHANGE:
        state->high_contrast = high_contrast_enabled();
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        break;
    case WM_ERASEBKGND:
        if (!state->high_contrast) {
            const auto dc = reinterpret_cast<HDC>(wparam);
            RECT area{};
            GetClientRect(window, &area);
            const auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
            const auto previous = SetDCBrushColor(dc, workspace_background);
            FillRect(dc, &area, brush);
            SetDCBrushColor(dc, RGB(214, 224, 234));
            const RECT header{0, 0, area.right, 48};
            FillRect(dc, &header, brush);
            SetDCBrushColor(dc, previous);
            return 1;
        }
        break;
    case WM_CTLCOLORSTATIC:
        if (!state->high_contrast && reinterpret_cast<HWND>(lparam) != state->inspector &&
            reinterpret_cast<HWND>(lparam) != state->search) {
            const auto dc = reinterpret_cast<HDC>(wparam);
            SetTextColor(dc, workspace_ink);
            SetBkMode(dc, TRANSPARENT);
            SetDCBrushColor(dc, reinterpret_cast<HWND>(lparam) == state->workspace_heading
                ? RGB(214, 224, 234) : workspace_background);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        break;
    case WM_GETMINMAXINFO: {
        auto& info = *reinterpret_cast<MINMAXINFO*>(lparam);
        info.ptMinTrackSize = {720, 330};
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case open_game_exe:
            if (!state->scan_id && !state->asset_io_pending) {
                state->choose_game(true);
            }
            break;
        case clear_cache:
            state->clear_cached_assets();
            break;
        case open_project:
        case save_project:
        case project_save:
        case export_mod:
            state->project_dialog(static_cast<ControlId>(LOWORD(wparam)));
            break;
        case project_new:
            state->new_project();
            break;
        case audio_play:
        case audio_pause:
        case audio_stop:
            if (HIWORD(wparam) == BN_CLICKED) {
                state->audio_action(static_cast<ControlId>(LOWORD(wparam)));
            }
            break;
        case project_title:
        case project_author:
        case project_version:
            if (HIWORD(wparam) == EN_CHANGE) {
                state->update_metadata(LOWORD(wparam) - project_title);
            }
            break;
        case page_filter:
            if (HIWORD(wparam) == EN_CHANGE && !state->populating_page) {
                state->update_page();
            }
            break;
        case page_list:
            if (HIWORD(wparam) == LBN_SELCHANGE) {
                state->update_page_detail();
            } else if (HIWORD(wparam) == LBN_DBLCLK && state->page == Page::Mods) {
                const auto selected = state->page_selection();
                if (selected >= 0) {
                    auto& mod = state->mod_order[selected];
                    mod.enabled = !mod.enabled;
                    state->mod_order_changed(static_cast<int>(selected));
                }
            }
            break;
        case page_primary:
        case page_secondary:
        case initfs_replace:
        case page_up:
        case page_down:
        case page_overlaps:
            if (HIWORD(wparam) == BN_CLICKED) {
                state->page_action(static_cast<ControlId>(LOWORD(wparam)));
            }
            break;
        case overlap_target:
            if (HIWORD(wparam) == CBN_SELCHANGE) {
                state->update_overlap_winners();
            }
            break;
        case overlap_winner:
            if (HIWORD(wparam) == CBN_SELCHANGE) {
                state->select_overlap_winner();
            }
            break;
        case export_asset:
            if (HIWORD(wparam) == BN_CLICKED) {
                state->export_selected();
            }
            break;
        case import_ebx:
            if (HIWORD(wparam) == BN_CLICKED) {
                state->import_selected();
            }
            break;
        case revert_asset:
            if (HIWORD(wparam) == BN_CLICKED) {
                state->revert_selected();
            }
            break;
        case filter_edited:
            if (HIWORD(wparam) == BN_CLICKED) {
                KillTimer(window, search_timer);
                state->refresh();
            }
            break;
        case open_game:
            if (HIWORD(wparam) == BN_CLICKED) {
                state->choose_game();
            }
            break;
        case search_assets:
            if (HIWORD(wparam) == EN_CHANGE) {
                SetTimer(window, search_timer, 200, nullptr);
            }
            break;
        case filter_type:
        case filter_kind:
            if (HIWORD(wparam) == CBN_SELCHANGE) {
                KillTimer(window, search_timer);
                state->refresh();
            }
            break;
        case mesh_lod_picker:
            if (HIWORD(wparam) == CBN_SELCHANGE && state->inspection.mesh_lod_count) {
                const int lod = ComboBox_GetCurSel(state->mesh_picker);
                if (lod >= 0 && static_cast<std::size_t>(lod) != state->inspection.mesh_lod) {
                    state->inspect(state->selection, static_cast<std::size_t>(lod), state->inspection.mesh_lod_count);
                }
            }
            break;
        case mesh_section_picker:
            if (HIWORD(wparam) == CBN_SELCHANGE && state->inspection.mesh) {
                const int choice = ComboBox_GetCurSel(state->mesh_sections);
                if (choice >= 0) {
                    state->inspection.mesh_section_choice = choice;
                    state->mesh_viewport.set_section(
                        choice == 0 ? std::nullopt : std::optional<std::size_t>(choice - 1));
                }
            }
            break;
        }
        return 0;
    case WM_TIMER:
        if (wparam == task_timer || wparam == inspection_timer) {
            const auto completed = state->tasks.drain_ui_callbacks();
            if (completed && state->page != Page::Assets) {
                const auto row = SendMessageW(state->page_listbox, LB_GETCURSEL, 0, 0);
                state->update_page(static_cast<int>(row));
            } else if (state->page == Page::Settings) {
                state->update_page_detail();
            }
        } else if (wparam == search_timer) {
            KillTimer(window, search_timer);
            state->refresh();
        }
        return 0;
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(lparam);
        if (header->hwndFrom == state->inspector_tabs && header->code == TCN_SELCHANGE) {
            state->show_inspection_view();
        }
        if (header->hwndFrom == state->navigation && header->code == TCN_SELCHANGE) {
            const auto selected = TabCtrl_GetCurSel(state->navigation);
            if (selected >= 0) {
                state->show_page(static_cast<Page>(selected));
            }
        }
        if (header->hwndFrom == state->tree) {
            const auto* notification = reinterpret_cast<const NMTREEVIEWW*>(lparam);
            if (header->code == TVN_ITEMEXPANDINGW && notification->action == TVE_EXPAND &&
                !TreeView_GetChild(state->tree, notification->itemNew.hItem) &&
                notification->itemNew.lParam && (notification->itemNew.lParam & 1) == 0) {
                const auto* folder = reinterpret_cast<const AssetFolder*>(notification->itemNew.lParam);
                state->populate(notification->itemNew.hItem, *folder);
            } else if (header->code == TVN_SELCHANGEDW) {
                state->inspect(notification->itemNew.lParam);
            }
        }
        break;
    }
    case WM_DESTROY:
        state->audio_player.stop();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

}  // namespace

int run_workspace(HINSTANCE instance, int show_command) {
    const INITCOMMONCONTROLSEX common_controls{sizeof(INITCOMMONCONTROLSEX),
                                              ICC_TREEVIEW_CLASSES | ICC_TAB_CLASSES};
    if (!InitCommonControlsEx(&common_controls) || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
        return 1;
    }

    WNDCLASSW window_type{};
    window_type.style = CS_HREDRAW | CS_VREDRAW;
    window_type.lpfnWndProc = workspace_proc;
    window_type.hInstance = instance;
    window_type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_type.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    window_type.lpszClassName = window_class;
    if (!RegisterClassW(&window_type)) {
        CoUninitialize();
        return 1;
    }

    Workspace workspace;
    const HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, window_class, L"ReSkate Studio",
                                        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1000, 700,
                                        nullptr, nullptr, instance, &workspace);
    if (!window) {
        CoUninitialize();
        return 1;
    }
    ShowWindow(window, show_command);

    MSG message{};
    BOOL result = 0;
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (message.message == WM_KEYDOWN && message.wParam == 'S' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            const auto operation = GetKeyState(VK_SHIFT) & 0x8000 ? save_project : project_save;
            SendMessageW(window, WM_COMMAND, operation, 0);
            continue;
        }
        if (!IsDialogMessageW(window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    CoUninitialize();
    return result == 0 ? static_cast<int>(message.wParam) : 1;
}

}  // namespace reskate::studio
