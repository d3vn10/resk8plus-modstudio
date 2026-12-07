#include "reskate/studio/workspace.hpp"

#include "reskate/core/async.hpp"
#include "reskate/modding/project.hpp"
#include "reskate/sdk/ebx.hpp"
#include "reskate/sdk/sdk.hpp"
#include "reskate/studio/asset_browser.hpp"

#include <commctrl.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <optional>

namespace reskate::studio {
namespace {

constexpr wchar_t window_class[] = L"ReSkateStudioWorkspace";
constexpr UINT_PTR task_timer = 1;
constexpr UINT_PTR search_timer = 2;
constexpr UINT_PTR inspection_timer = 3;
enum ControlId { open_game = 100, search_assets, filter_kind, export_asset, import_ebx, revert_asset, filter_edited, open_project, save_project, filter_type };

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
    bool dirty = false;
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
    HWND search_label = nullptr;
    HWND search = nullptr;
    HWND kind = nullptr;
    HWND type_filter = nullptr;
    HWND tree = nullptr;
    HWND inspector = nullptr;
    HWND export_button = nullptr;
    HWND import_button = nullptr;
    HWND revert_button = nullptr;
    HWND edited_only = nullptr;
    HWND status = nullptr;
    std::filesystem::path game_path;
    sdk::AssetIndex index;
    std::vector<AssetBrowserEntry> entries;
    std::vector<std::string_view> asset_types;
    AssetFolder folders;
    std::map<std::filesystem::path, ProjectSession> projects_by_game;
    ProjectSession* session = nullptr;
    bool loaded = false;
    bool cancelling = false;
    std::uint64_t scan_id = 0;
    bool asset_io_pending = false;
    bool confirming_close = false;
    LPARAM selection = 0;
    std::uint64_t inspection_id = 0;
    std::uint64_t inspection_generation = 0;
    core::TaskQueue tasks{1, 1};

    HWND control(const wchar_t* type, const wchar_t* label, DWORD style, int id = 0, DWORD ex = 0) const {
        const auto child = CreateWindowExW(ex, type, label, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0,
            window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        return child;
    }

    bool create_controls() {
        open = control(L"BUTTON", L"Open game folder…", WS_TABSTOP, open_game);
        search_label = control(L"STATIC", L"Search", SS_CENTERIMAGE);
        search = control(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, search_assets, WS_EX_CLIENTEDGE);
        kind = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, filter_kind);
        type_filter = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, filter_type);
        tree = control(WC_TREEVIEWW, L"", WS_TABSTOP | TVS_HASBUTTONS | TVS_HASLINES |
                       TVS_LINESATROOT | TVS_SHOWSELALWAYS, 0, WS_EX_CLIENTEDGE);
        inspector = control(L"EDIT", L"Select an asset to inspect.",
                            ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP,
                            0, WS_EX_CLIENTEDGE);
        export_button = control(L"BUTTON", L"Export raw…", WS_TABSTOP, export_asset);
        import_button = control(L"BUTTON", L"Import EBX…", WS_TABSTOP, import_ebx);
        revert_button = control(L"BUTTON", L"Revert asset", WS_TABSTOP, revert_asset);
        edited_only = control(L"BUTTON", L"Edited only", WS_TABSTOP | BS_AUTOCHECKBOX, filter_edited);
        status = control(L"STATIC", L"Open a Skate installation to browse assets.", SS_NOPREFIX);
        if (!open || !search_label || !search || !kind || !type_filter || !tree || !inspector ||
            !export_button || !import_button || !revert_button || !edited_only || !status) {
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
        return true;
    }

    void resize(int width, int height) const {
        constexpr int padding = 12;
        constexpr int row_height = 28;
        constexpr int kind_width = 120;
        constexpr int open_width = 150;
        constexpr int label_width = 46;
        constexpr int type_width = 124;
        constexpr int edited_width = 90;
        const int left = std::clamp(width * 2 / 5, 250, std::max(250, width - 348));
        const int body_height = std::max(0, height - 92);
        MoveWindow(open, padding, padding, open_width, row_height, TRUE);
        MoveWindow(search_label, open_width + padding * 2, padding, label_width, row_height, TRUE);
        MoveWindow(search, open_width + label_width + padding * 2, padding,
                   std::max(0, width - open_width - label_width - kind_width - type_width - edited_width - padding * 6),
                   row_height, TRUE);
        MoveWindow(kind, width - kind_width - type_width - edited_width - padding * 3,
                   padding, kind_width, 160, TRUE);
        MoveWindow(type_filter, width - type_width - edited_width - padding * 2,
                   padding, type_width, 280, TRUE);
        MoveWindow(edited_only, width - edited_width - padding, padding, edited_width, row_height, TRUE);
        MoveWindow(tree, padding, 52, left, body_height, TRUE);
        MoveWindow(inspector, left + padding * 2, 52,
                   std::max(0, width - left - padding * 3), std::max(0, body_height - row_height - padding), TRUE);
        const int actions_y = 52 + body_height - row_height;
        MoveWindow(export_button, left + padding * 2, actions_y, 96, row_height, TRUE);
        MoveWindow(import_button, left + padding * 3 + 96, actions_y, 96, row_height, TRUE);
        MoveWindow(revert_button, left + padding * 4 + 192, actions_y, 96, row_height, TRUE);
        MoveWindow(status, padding, std::max(52, height - 29), std::max(0, width - padding * 2), 22, TRUE);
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
    }

    void inspect(LPARAM data) {
        const auto generation = ++inspection_generation;
        if (inspection_id) {
            tasks.cancel(inspection_id);
            inspection_id = 0;
            KillTimer(window, inspection_timer);
        }
        selection = data;
        update_asset_buttons();
        if (!(data & 1)) {
            SetWindowTextW(inspector, L"Select an asset to inspect.");
            return;
        }
        const auto& asset = index.records[static_cast<std::size_t>(data) / 2];
        const auto it = std::ranges::find(kinds, asset.kind);
        auto text = widen(asset.name) + L"\r\n\r\n" + kind_labels[it - kinds.begin()] + L"\r\n" +
                          std::to_wstring(asset.encoded_size) + L" encoded bytes";
        if (asset.kind != sdk::AssetKind::Ebx) {
            SetWindowTextW(inspector, text.c_str());
            return;
        }
        if (!asset.type.empty()) {
            text += L"\r\n" + widen(asset.type);
        }
        const auto& edits = session->project.edits;
        const auto edit = edits.find(asset.name);
        const auto replacement = edit == edits.end() ? EditBytes{} : edit->second.bytes;
        if (replacement) {
            text += L"\r\nEdited (" + std::to_wstring(replacement->size()) + L" bytes)";
        }
        text += L"\r\n\r\nProperties\r\n";
        SetWindowTextW(inspector, (text + L"Loading…").c_str());
        const auto result = std::make_shared<std::string>("Could not read EBX properties.");
        inspection_id = tasks.enqueue("Inspect EBX", core::TaskLane::Io,
            [root = game_path, name = asset.name, replacement, result](core::TaskContext& context) {
                std::vector<char> native;
                if (!replacement) {
                    sdk::FrostbiteAssetManager manager;
                    const auto loaded = manager.load(root);
                    if (!loaded) {
                        *result = loaded.message;
                        return false;
                    }
                    auto extracted = manager.read_asset(sdk::AssetKind::Ebx, name);
                    if (!extracted) {
                        *result = extracted.status().message;
                        return false;
                    }
                    native = std::move(extracted).value().bytes;
                }
                if (context.is_cancelled()) {
                    return false;
                }
                auto properties = sdk::describe_ebx_properties(replacement ? *replacement : native);
                *result = properties ? std::move(properties).value() : properties.status().message;
                return properties.ok();
            },
            [this, generation, text = std::move(text), result](bool) mutable {
                if (generation != inspection_generation) {
                    return;
                }
                inspection_id = 0;
                KillTimer(window, inspection_timer);
                for (const wchar_t character : widen(*result)) {
                    if (character == L'\n') {
                        text += L'\r';
                    }
                    text += character;
                }
                SetWindowTextW(inspector, text.c_str());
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
        if (!IsWindowEnabled(import_button)) {
            return;
        }
        const auto selected = static_cast<std::size_t>(selection) / 2;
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
        EnableWindow(open, FALSE);
        SetWindowTextW(status, L"Importing EBX…");
        tasks.enqueue("Import EBX", core::TaskLane::Io,
            [input_path = std::filesystem::path(owned_path.get()), result](core::TaskContext&) {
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
                    const auto validation = modding::validate_ebx_replacement(*bytes);
                    if (!validation) {
                        *result = validation;
                        return false;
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
        SetWindowTextW(status, L"Indexing game assets and EBX types…");
        scan_id = tasks.enqueue("Index game assets", core::TaskLane::Io,
            [path, result](core::TaskContext& context) {
                try {
                    sdk::FrostbiteAssetManager manager;
                    const auto status = manager.load(path);
                    *result = status ? manager.index_assets(context.stop_token(), sdk::AssetIndexDetail::EbxTypes) : ScanResult(status);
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

    std::optional<std::filesystem::path> choose_project_path(bool save) const {
        Microsoft::WRL::ComPtr<IFileDialog> dialog;
        const auto& dialog_class = save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog;
        const COMDLG_FILTERSPEC filter{L"ReSkate Studio project (*.fbproject)", L"*.fbproject"};
        const auto options = FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                             (save ? FOS_OVERWRITEPROMPT : FOS_FILEMUSTEXIST);
        if (FAILED(CoCreateInstance(dialog_class, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(dialog.GetAddressOf()))) ||
            FAILED(dialog->SetOptions(options)) || FAILED(dialog->SetFileTypes(1, &filter)) ||
            FAILED(dialog->SetDefaultExtension(L"fbproject")) ||
            FAILED(dialog->SetTitle(save ? L"Save project" : L"Open project"))) {
            SetWindowTextW(status, L"Could not open the project file picker.");
            return std::nullopt;
        }
        const auto shown = dialog->Show(window);
        if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            return std::nullopt;
        }
        Microsoft::WRL::ComPtr<IShellItem> item;
        PWSTR path_text = nullptr;
        if (FAILED(shown) || FAILED(dialog->GetResult(item.GetAddressOf())) ||
            FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path_text))) {
            SetWindowTextW(status, L"Could not read the project path.");
            return std::nullopt;
        }
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned_path(path_text, &CoTaskMemFree);
        return std::filesystem::path(owned_path.get());
    }

    static core::Status save_session_project(const std::filesystem::path& root,
                                             const std::filesystem::path& path,
                                             modding::EbxProject& project) {
        try {
            if (project.title.empty()) {
                const auto title = path.stem().u8string();
                project.title.assign(title.begin(), title.end());
            }
            if (project.head == 0) {
                const auto layout = sdk::read_game_layout(root);
                if (layout) {
                    project.head = layout.value().patch && layout.value().patch->head
                        ? *layout.value().patch->head : layout.value().base.head.value_or(0);
                }
            }
            return modding::write_ebx_project(path, project);
        } catch (const std::exception& error) {
            return core::Status::Error(error.what());
        }
    }

    bool confirm_close() {
        for (auto& [root, project_session] : projects_by_game) {
            if (!project_session.dirty) {
                continue;
            }
            const auto message = L"Save changes to the project for:\n" + root.wstring() +
                L"\n\nYes: Save as…   No: Discard on exit   Cancel: Keep Studio open";
            const auto choice = MessageBoxW(window, message.c_str(), L"Unsaved project changes",
                                            MB_YESNOCANCEL | MB_ICONWARNING | MB_DEFBUTTON3);
            if (choice == IDNO) {
                // Don't clear dirty here: the user can still cancel a later prompt.
                continue;
            }
            if (choice != IDYES) {
                return false;
            }
            const auto path = choose_project_path(true);
            if (!path) {
                return false;
            }
            auto project = project_session.project;
            const auto result = save_session_project(root, *path, project);
            if (!result) {
                const auto error = widen(result.message);
                SetWindowTextW(status, error.c_str());
                MessageBoxW(window, error.c_str(), L"Could not save project", MB_OK | MB_ICONERROR);
                return false;
            }
            project_session.project = std::move(project);
            project_session.dirty = false;
        }
        return true;
    }

    void project_dialog(bool save) {
        if (!loaded || scan_id || asset_io_pending) {
            return;
        }
        if (!save && session->dirty) {
            SetWindowTextW(status, L"Save the current project before opening another.");
            return;
        }

        const auto picked_path = choose_project_path(save);
        if (!picked_path) {
            return;
        }
        const auto& path = *picked_path;
        auto project = std::make_shared<modding::EbxProject>();
        if (save) {
            *project = session->project;
        }
        auto result = std::make_shared<core::Status>(core::Status::Error("Project operation failed."));
        asset_io_pending = true;
        EnableWindow(open, FALSE);
        update_asset_buttons();
        SetWindowTextW(status, save ? L"Saving project…" : L"Opening project…");
        tasks.enqueue("Project file", core::TaskLane::Io,
            [save, root = game_path, path, project, result](core::TaskContext&) {
                if (save) {
                    *result = save_session_project(root, path, *project);
                } else {
                    auto opened = modding::read_ebx_project(path);
                    *result = opened.status();
                    if (opened) {
                        *project = std::move(opened).value();
                    }
                }
                return result->ok;
            },
            [this, save, path, project, result](bool succeeded) {
                KillTimer(window, task_timer);
                asset_io_pending = false;
                EnableWindow(open, TRUE);
                if (!succeeded) {
                    update_asset_buttons();
                    SetWindowTextW(status, widen(result->message).c_str());
                    return;
                }
                session->project = std::move(*project);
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

    void choose_game() {
        if (scan_id) {
            cancelling = true;
            tasks.cancel(scan_id);
            EnableWindow(open, FALSE);
            SetWindowTextW(status, L"Cancelling scan…");
            return;
        }
        Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(dialog.GetAddressOf()))) ||
            FAILED(dialog->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST))) {
            SetWindowTextW(status, L"Could not open the folder picker.");
            return;
        }
        dialog->SetTitle(L"Select the Skate installation folder");
        const auto shown = dialog->Show(window);
        if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            return;
        }
        Microsoft::WRL::ComPtr<IShellItem> selected;
        PWSTR path = nullptr;
        if (FAILED(shown) || FAILED(dialog->GetResult(selected.GetAddressOf())) ||
            FAILED(selected->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            SetWindowTextW(status, L"Could not read the selected folder.");
            return;
        }
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned_path(path, &CoTaskMemFree);
        start_scan(std::filesystem::path(owned_path.get()));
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
        AppendMenuW(file, MF_STRING, open_project, L"Open project…");
        AppendMenuW(file, MF_STRING, save_project, L"Save project as…");
        AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(file), L"File");
        SetMenu(window, bar);
        return 0;
    }
    case WM_INITMENUPOPUP: {
        const auto menu = reinterpret_cast<HMENU>(wparam);
        const auto flags = state->loaded && !state->scan_id && !state->asset_io_pending ? MF_ENABLED : MF_GRAYED;
        EnableMenuItem(menu, open_project, MF_BYCOMMAND | flags);
        EnableMenuItem(menu, save_project, MF_BYCOMMAND | flags);
        return 0;
    }
    case WM_SIZE:
        state->resize(LOWORD(lparam), HIWORD(lparam));
        return 0;
    case WM_GETMINMAXINFO: {
        auto& info = *reinterpret_cast<MINMAXINFO*>(lparam);
        info.ptMinTrackSize = {720, 330};
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case open_project:
        case save_project:
            state->project_dialog(LOWORD(wparam) == save_project);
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
        }
        return 0;
    case WM_TIMER:
        if (wparam == task_timer || wparam == inspection_timer) {
            state->tasks.drain_ui_callbacks();
        } else if (wparam == search_timer) {
            KillTimer(window, search_timer);
            state->refresh();
        }
        return 0;
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(lparam);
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
    case WM_CLOSE:
        if (state->confirming_close) {
            return 0;
        }
        if (state->asset_io_pending || state->scan_id) {
            SetWindowTextW(state->status, L"Wait for the current operation to finish before closing.");
            return 0;
        }
        state->confirming_close = true;
        if (state->confirm_close()) {
            DestroyWindow(window);
        } else {
            state->confirming_close = false;
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

}  // namespace

int run_workspace(HINSTANCE instance, int show_command) {
    const INITCOMMONCONTROLSEX common_controls{sizeof(INITCOMMONCONTROLSEX), ICC_TREEVIEW_CLASSES};
    if (!InitCommonControlsEx(&common_controls) || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
        return 1;
    }

    WNDCLASSW window_type{};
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
    const HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, window_class, L"ReSkate Studio — Assets",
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
        if (!IsDialogMessageW(window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    CoUninitialize();
    return result == 0 ? static_cast<int>(message.wParam) : 1;
}

}  // namespace reskate::studio
