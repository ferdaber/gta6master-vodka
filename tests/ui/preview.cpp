// Draws the real trainer menu without the game, saves each page as a PNG and checks its layout.
// Usage and workflow: docs/ui-validation.md. Run it through tools/ui-check.ps1.
//
// app.cpp is compiled into this file. The macros before it swap in the fake game state, a fixed
// clock and display size, and the recording text functions; the drawing code itself is untouched.

#include "../../src/ipc.hpp"
#include "../../src/host_input.hpp"
#include "../../src/hotkeys.hpp"
#include "../../src/i18n.hpp"
#include "../../src/lua_scripts.hpp"
#include "../../src/menu_search.hpp"
#include "../../src/pad_filter.hpp"
#include "../../src/player_progress.hpp"
#include "../../src/saved_locations.hpp"
#include "checks.hpp"
#include "png.hpp"
#include "recorder.hpp"
#include "shims.hpp"

#include <cmath>
#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <filesystem>
#include <map>
#include <fstream>
#include <optional>
#include <set>
#include <span>
#include <sstream>

namespace ui_preview {

struct Screen {
    float scale{1.0f};
    ImVec2 size;
};
inline Screen screen;

// The controller the menu reads, and a clock that moves one frame at a time.
inline XINPUT_GAMEPAD pad{};
inline double clock_ms{1000.0};
inline HWND menu_window{};

// In place of ImGui_ImplWin32_NewFrame: no real mouse, keyboard, clock or window size.
void new_frame() {
    auto& io = ImGui::GetIO();
    io.DisplaySize = screen.size;
    io.DeltaTime = 1.0f / 60.0f;
    recorder.reset();
}

UINT dpi() { return static_cast<UINT>(std::lround(screen.scale * USER_DEFAULT_SCREEN_DPI)); }

// A 1920x1080 desktop at the chosen scale, so the menu gets its normal size.
int system_metric(int index) {
    return static_cast<int>((index == SM_CYSCREEN ? 1080.0f : 1920.0f) * screen.scale);
}

// Always the software rasterizer: no GPU needed, and the same pixels from run to run.
HRESULT create_device(IDXGIAdapter* adapter, D3D_DRIVER_TYPE, HMODULE module, UINT flags,
    const D3D_FEATURE_LEVEL* levels, UINT count, UINT sdk, const DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** chain,
    ID3D11Device** device, D3D_FEATURE_LEVEL* level, ID3D11DeviceContext** context) {
    return D3D11CreateDeviceAndSwapChain(adapter, D3D_DRIVER_TYPE_WARP, module, flags, levels, count, sdk, desc,
        chain, device, level, context);
}

} // namespace ui_preview

namespace shim_pad_filter {
using namespace ::pad_filter;
inline bool latest(XINPUT_GAMEPAD& pad) noexcept {
    pad = ui_preview::pad;
    return true;
}
} // namespace shim_pad_filter

namespace shim_menu_search {
using namespace ::menu_search;
inline void set_scope(int tab) {
    ui_preview::recorder.tab = tab;
    ui_preview::recorder.section.clear();
    ::menu_search::set_scope(tab);
}
inline void set_section(std::string_view label) {
    ui_preview::recorder.section = ::menu_search::visible_label(label);
    if (auto* item = ui_preview::recorder.add(ui_preview::Kind::Section)) {
        item->label = item->lookup = label;
        item->drawn = ui_preview::recorder.heading;
    }
    ::menu_search::set_section(label);
}
} // namespace shim_menu_search

#define game_features shim_game_features
#define trainer_features shim_trainer_features
#define fitness_features shim_fitness_features
#define cheat_features shim_cheat_features
#define builtin_cheats shim_builtin_cheats
#define ride_skip shim_ride_skip
#define scooter_bros shim_scooter_bros
#define scooter_delivery shim_scooter_delivery
#define bret_pickup shim_bret_pickup
#define bret_lucia shim_bret_lucia
#define mission_save shim_mission_save
#define player_progress shim_player_progress
#define tool_unlocks shim_tool_unlocks
#define pns_unlocks shim_pns_unlocks
#define vehicle_spawn shim_vehicle_spawn
#define world_features shim_world_features
#define gta6master_log shim_gta6master_log
#define menu_search shim_menu_search
#define pad_filter shim_pad_filter
#define GetForegroundWindow() ui_preview::menu_window
#define GetTickCount64() static_cast<ULONGLONG>(ui_preview::clock_ms)
#define LoadLibraryW(name) static_cast<HMODULE>(nullptr) // No real controller through XInput.
// Function-like, so names such as i18n::Text are left alone.
#define Text(...) preview_Text(__VA_ARGS__)
#define TextDisabled(...) preview_TextDisabled(__VA_ARGS__)
#define TextWrapped(...) preview_TextWrapped(__VA_ARGS__)
#define TextColored(...) preview_TextColored(__VA_ARGS__)
#define TextUnformatted(...) preview_TextUnformatted(__VA_ARGS__)
#define BeginCombo(...) preview_BeginCombo(__VA_ARGS__)
#define Combo(...) preview_Combo(__VA_ARGS__)
#define Selectable(...) preview_Selectable(__VA_ARGS__)
#define EndTable() preview_EndTable()
#define ImGui_ImplWin32_NewFrame ui_preview::new_frame
#define D3D11CreateDeviceAndSwapChain ui_preview::create_device
#define GetDpiForWindow(window) ui_preview::dpi()
#define GetSystemMetrics(index) ui_preview::system_metric(index)
#define GetCurrentProcessId() 4242ul
#define DllMain preview_unused_dll_main

#include "../../src/app.cpp"

#undef GetCurrentProcessId
#undef GetForegroundWindow
#undef GetTickCount64
#undef LoadLibraryW
#undef pad_filter
#undef menu_search
#undef vehicle_spawn
#undef Text

namespace {

namespace fs = std::filesystem;
using ui_preview::Finding;
using ui_preview::Image;

constexpr const char* text_names[]{
#define MESSAGE(key, text) #key,
#include "../../src/translations.inc"
#undef MESSAGE
};
constexpr const char* tab_names[]{"favorites", "player", "vehicle", "weapons", "ingamecheats", "teleport", "world", "gameplay",
    "progress", "settings", "scripts", "log"};
static_assert(std::size(tab_names) == static_cast<std::size_t>(MenuTab::Count));
struct Options {
    fs::path out;
    fs::path compare;
    fs::path known;
    std::vector<std::string> pages; // Empty: all.
    std::vector<float> scales{1.0f};
    std::vector<bool> states{true}; // True: the game is ready.
    std::vector<std::string> clicks;
    std::string search{"vehicle"};
    bool pad_test{}; // Check where the controller goes in the real menu.
    std::string pad; // Buttons to press, comma separated: prints where each one leaves the focus.
    bool check{};  // Layout checks over every scale, no images.
    bool accept{}; // With --check: rewrite the known-issues file.
};

struct Shot {
    std::string name;
    std::string page;
    std::vector<std::string> images;
    std::vector<Finding> findings;
    std::string changed; // Comparison result, empty without --compare.
};

std::vector<std::string> split(const std::string& text) {
    std::vector<std::string> parts;
    std::stringstream stream(text);
    for (std::string part; std::getline(stream, part, ',');)
        if (!part.empty()) parts.push_back(part);
    return parts;
}

// Message key of a drawn string, so issue ids survive rewording.
std::string key_name(const std::string& text) {
    auto visible = menu_search::visible_label(text);
    if (visible.empty()) return text;
    // "Sedans (34)": the count is data, not part of the message.
    if (const auto count = visible.rfind(" ("); count != std::string_view::npos && visible.back() == ')' &&
        visible.find_first_not_of("0123456789", count + 2) == visible.size() - 1) visible = visible.substr(0, count);
    for (std::size_t i = 0; i < std::size(text_names); ++i)
        if (menu_search::visible_label(i18n::utf8(static_cast<i18n::Text>(i))) == visible)
            return text_names[i];
    std::string name(visible.substr(0, 60));
    std::replace_if(name.begin(), name.end(), [](char c) { return c == '\n' || c == '\r' || c == '|'; }, ' ');
    return name;
}

// The process gets its own empty HKCU and %LOCALAPPDATA%: previews never read or change the real
// favorites, hotkeys, scripts and saved locations.
class Sandbox {
public:
    Sandbox() {
        directory_ = fs::temp_directory_path() / L"gta6master-ui-preview";
        fs::create_directories(directory_ / L"gta6master" / L"scripts");
        key_path_ = L"Software\\gta6master-ui-preview-" + std::to_wstring(GetCurrentProcessId());
        ok_ = RegCreateKeyExW(HKEY_CURRENT_USER, key_path_.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS,
                  nullptr, &key_, nullptr) == ERROR_SUCCESS &&
            RegOverridePredefKey(HKEY_CURRENT_USER, key_) == ERROR_SUCCESS &&
            SetEnvironmentVariableW(L"LOCALAPPDATA", directory_.c_str());
    }
    ~Sandbox() {
        RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
        if (key_) RegCloseKey(key_);
        RegDeleteTreeW(HKEY_CURRENT_USER, key_path_.c_str());
    }
    Sandbox(const Sandbox&) = delete;
    Sandbox& operator=(const Sandbox&) = delete;
    [[nodiscard]] bool ok() const { return ok_; }
    [[nodiscard]] const fs::path& directory() const { return directory_; }

private:
    fs::path directory_;
    std::wstring key_path_;
    HKEY key_{};
    bool ok_{};
};

struct MenuPreview {
    const Options& options;
    std::vector<Shot>& shots;
    float scale;
    bool game_ready;
    std::unique_ptr<Menu> menu{};

    bool start() {
        ui_preview::set_game_ready(game_ready);
        ui_preview::screen.scale = scale;
        menu = std::make_unique<Menu>(GetModuleHandleW(nullptr));
        if (!menu->initialize(nullptr)) return fail(menu->window_ ? "renderer" : "window");
        // Sample data a regular user would have.
        menu->favorites_ = {Option::GodMode, Option::InfiniteStamina, Option::InfiniteFuel, Option::AutoRepair,
            Option::GameSpeed, Option::DisableStrengthCooldown, Option::CheatsKeepSavingAndProgress};
        menu->favorites_stay_off_ = {Option::GameSpeed};
        menu->favorites_autostart_ = true;
        menu->vehicle_favorites_.clear();
        menu->recent_vehicles_.clear();
        for (const std::size_t preset : {3, 40, 77, 120, 201})
            menu->vehicle_favorites_.push_back(vehicle_spawn::preset_model(preset));
        for (const std::size_t preset : {12, 90, 150})
            menu->recent_vehicles_.push_back(vehicle_spawn::preset_model(preset));
        menu->spawn_model_ = vehicle_spawn::preset_model(40);
        menu->recent_searches_ = {"god mode", "wanted", "spawn"};
        menu->selected_weapon_ = &weapon_presets[0];
        menu->can_reload_ = true;
        menu->build_loaded_ = "wt-bret-lucia";
        menu->build_built_ = "2027-01-01 14:32:10";
        menu->build_newer_ = true;
        menu->build_rows_ = {{L"main", L"", true, "2027-01-01 12:05"},
            {L"wt-bret-cooldown", L"", false, "2026-12-31 22:41"},
            {L"wt-bret-lucia", L"", false, "2027-01-01 14:32"}, {L"wt-watercraft", L""}};
        menu->build_chosen_ = 2;
        return true;
    }

    static bool fail(const char* what) {
        std::printf("Could not set up the %s (error %lu).\n", what, GetLastError());
        return false;
    }

    static ImGuiWindow* pages_window() {
        for (auto* window : ImGui::GetCurrentContext()->Windows) {
            const std::string_view name(window->Name);
            if (window->WasActive && name.starts_with("gta6master/MenuPages") &&
                std::count(name.begin(), name.end(), '/') == 1) return window;
        }
        return nullptr;
    }

    void frames(int count, bool hold_recent) {
        for (int i = 0; i < count; ++i) {
            if (hold_recent) menu->search_view_hold_ = true;
            menu->draw();
        }
    }

    bool click(const std::string& label) {
        const auto target = menu_search::normalize(label);
        for (const auto& item : ui_preview::recorder.items) {
            if (item.kind != ui_preview::Kind::Widget ||
                menu_search::normalize(ui_preview::shown(item)) != target) continue;
            const auto at = item.frame.GetCenter();
            auto& io = ImGui::GetIO();
            io.AddMousePosEvent(at.x, at.y);
            menu->draw();
            io.AddMouseButtonEvent(0, true);
            menu->draw();
            io.AddMouseButtonEvent(0, false);
            frames(3, false);
            return true;
        }
        return false;
    }

    // Draws the current ImGui frame again into a texture that can be read back.
    Image capture() const {
        const int width = static_cast<int>(ui_preview::screen.size.x);
        const int height = static_cast<int>(ui_preview::screen.size.y);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(width);
        desc.Height = static_cast<UINT>(height);
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> texture, staging;
        ComPtr<ID3D11RenderTargetView> target;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        auto* context = menu->device_context_.Get();
        if (FAILED(menu->device_->CreateTexture2D(&desc, nullptr, &texture)) ||
            FAILED(menu->device_->CreateRenderTargetView(texture.Get(), nullptr, &target))) return {};
        desc.BindFlags = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(menu->device_->CreateTexture2D(&desc, nullptr, &staging))) return {};
        constexpr float background[] = {0.071f, 0.078f, 0.094f, 1.0f};
        context->OMSetRenderTargets(1, target.GetAddressOf(), nullptr);
        context->ClearRenderTargetView(target.Get(), background);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        context->CopyResource(staging.Get(), texture.Get());
        if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return {};
        Image image(width, height);
        for (int y = 0; y < height; ++y) {
            const auto* row = static_cast<const std::uint8_t*>(mapped.pData) +
                static_cast<std::size_t>(y) * mapped.RowPitch;
            for (int x = 0; x < width; ++x) {
                auto* pixel = image.at(x, y);
                pixel[0] = row[x * 4 + 2];
                pixel[1] = row[x * 4 + 1];
                pixel[2] = row[x * 4];
            }
        }
        context->Unmap(staging.Get(), 0);
        return image;
    }

    void save(Shot& shot, const std::string& name, const Image& image) const {
        if (image.bgr.empty() || !ui_preview::save_png(image, options.out / (name + ".png"))) {
            std::printf("Could not save %s.png\n", name.c_str());
            return;
        }
        shot.images.push_back(name + ".png");
    }

    void save_slices(Shot& shot, const std::string& suffix, const Image& image) const {
        const int slice = static_cast<int>(1000 * scale), overlap = static_cast<int>(40 * scale);
        for (int top = 0, index = 1;; top += slice - overlap, ++index) {
            const int count = std::min(slice, image.height - top);
            save(shot, shot.name + suffix + std::to_string(index), image.rows(top, count));
            if (top + count >= image.height) break;
        }
    }

    // The page as the player first sees it, then the whole page in slices if it scrolls.
    void shoot(const std::string& page, MenuTab tab) {
        Shot shot;
        shot.page = page;
        shot.name = page;
        if (scale != 1.0f) shot.name += "-" + std::to_string(static_cast<int>(std::lround(scale * 100)));
        if (!game_ready) shot.name += "-loading";
        const bool recent = page == "recent";
        ui_preview::screen.size = ImVec2(static_cast<float>(menu->width_), static_cast<float>(menu->height_));
        ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        std::snprintf(menu->search_query_, sizeof(menu->search_query_), "%s",
            page == "search" ? options.search.c_str() : "");
        if (tab != MenuTab::Count) menu->select_tab_ = tab;
        frames(2, recent);
        if (auto* window = pages_window()) ImGui::SetScrollY(window, 0.0f);
        frames(4, recent);
        auto* window = pages_window();
        if (!window) {
            std::printf("%s: the page window was not drawn\n", shot.name.c_str());
            return;
        }
        const float visible = window->InnerRect.GetHeight();
        const float content = window->ContentSize.y + window->WindowPadding.y * 2.0f;
        const bool scrolls = content > visible;
        if (!options.check) save(shot, shot.name, capture());
        if (scrolls) {
            ui_preview::screen.size.y = std::min(16000.0f, std::ceil(ui_preview::screen.size.y + content - visible));
            frames(4, recent);
        }
        for (const auto& label : options.clicks) {
            if (!click(label)) std::printf("%s: nothing labelled \"%s\" to click\n", shot.name.c_str(), label.c_str());
            frames(2, recent);
        }
        shot.findings = ui_preview::check_layout(ui_preview::recorder.items, scale, visible, content);
        for (auto& finding : shot.findings) {
            finding.section = key_name(finding.section);
            finding.subject = key_name(finding.subject);
        }
        if (!options.check) {
            save_full(shot, capture(), scrolls || !options.clicks.empty());
            save_items(shot.name);
        }
        shots.push_back(std::move(shot));
    }

    // What the page drew, one item a line, for comparing the menu with a design.
    void save_items(const std::string& name) const {
        std::ofstream file(options.out / "full" / (name + ".items.tsv"), std::ios::binary);
        file << "kind\tsection\tlabel\tvalue\tx\ty\twidth\theight\tdisabled\n";
        const auto plain = [](std::string text) {
            for (auto& c : text)
                if (c == '\t' || c == '\n' || c == '\r') c = ' ';
            return text;
        };
        constexpr const char* kinds[]{"widget", "text", "section", "pane"};
        for (const auto& item : ui_preview::recorder.items) {
            const std::string label = item.kind == ui_preview::Kind::Section ? item.drawn :
                std::string(::menu_search::visible_label(item.label));
            file << kinds[static_cast<int>(item.kind)] << '\t' << plain(item.section) << '\t' << plain(label) << '\t'
                 << plain(item.preview) << '\t' << std::lround(item.rect.Min.x) << '\t' << std::lround(item.rect.Min.y)
                 << '\t' << std::lround(item.rect.GetWidth()) << '\t' << std::lround(item.rect.GetHeight()) << '\t'
                 << ((item.flags & ImGuiItemFlags_Disabled) ? 1 : 0) << '\n';
        }
    }

    void save_full(Shot& shot, const Image& full, bool slices) const {
        if (!options.compare.empty()) compare(shot, full);
        // Kept whole for --compare; slices are easier to look at.
        fs::create_directories(options.out / "full");
        ui_preview::save_png(full, options.out / "full" / (shot.name + ".png"));
        if (slices) save_slices(shot, ".part", full);
        Image marked = full;
        bool any = false;
        for (const auto& finding : shot.findings) {
            if (finding.note) continue;
            any = true;
            marked.outline(static_cast<int>(finding.rect.Min.x) - 3, static_cast<int>(finding.rect.Min.y) - 3,
                static_cast<int>(std::min(finding.rect.Max.x, ui_preview::screen.size.x - 4)) + 3,
                static_cast<int>(finding.rect.Max.y) + 3, 2);
        }
        if (any) save_slices(shot, ".issues", marked);
    }

    void compare(Shot& shot, const Image& now) const {
        Image before;
        if (!ui_preview::load_png(options.compare / "full" / (shot.name + ".png"), before)) {
            shot.changed = "new";
            return;
        }
        const auto changed = ui_preview::changed_pixels(before, now);
        if (!changed) {
            shot.changed = "same";
            return;
        }
        char text[32];
        std::snprintf(text, sizeof(text), "%.1f%% changed",
            std::min(100.0, 100.0 * static_cast<double>(changed) / (static_cast<double>(now.width) * now.height)));
        shot.changed = text;
        constexpr int gap = 16;
        Image both(before.width + gap + now.width, std::max(before.height, now.height));
        both.paste(before, 0);
        both.paste(now, before.width + gap);
        save_slices(shot, ".before-after", both);
    }

    static std::string focused() {
        const auto& g = *ImGui::GetCurrentContext();
        if (!g.NavId || !g.NavWindow) return "(nothing)";
        std::string name = "(not drawn)";
        for (const auto& item : ui_preview::recorder.items)
            if (item.id == g.NavId)
                name = item.kind == ui_preview::Kind::Pane ? "pane" : item.section + " / " + item.label;
        const std::string window(g.NavWindow->Name);
        return name + (g.NavCursorVisible ? "" : " (cursor hidden)") + "  [" + window.substr(0, 60) + " scroll " +
            std::to_string(static_cast<int>(g.NavWindow->Scroll.y)) + "]";
    }

    bool closed{};
    void pad_frame() {
        ui_preview::clock_ms += 1000.0 / 60.0;
        closed |= menu->handle_pad(menu->controller_.poll(ui_preview::clock_ms, true), true);
        menu->draw();
    }

    // "down", "a", "rb" and so on; "down*5" five times, "down@1000" held for a second.
    void press(const std::string& step) {
        static const std::map<std::string, WORD> buttons{{"up", XINPUT_GAMEPAD_DPAD_UP}, {"down", XINPUT_GAMEPAD_DPAD_DOWN},
            {"left", XINPUT_GAMEPAD_DPAD_LEFT}, {"right", XINPUT_GAMEPAD_DPAD_RIGHT}, {"a", XINPUT_GAMEPAD_A},
            {"b", XINPUT_GAMEPAD_B}, {"x", XINPUT_GAMEPAD_X}, {"y", XINPUT_GAMEPAD_Y},
            {"lb", XINPUT_GAMEPAD_LEFT_SHOULDER}, {"rb", XINPUT_GAMEPAD_RIGHT_SHOULDER}};
        const auto name = step.substr(0, step.find_first_of("*@"));
        const auto number = [&](char mark, int fallback) {
            const auto at = step.find(mark);
            return at == std::string::npos ? fallback : std::atoi(step.c_str() + at + 1);
        };
        for (int i = 0; i < number('*', 1); ++i) {
            if (const auto found = buttons.find(name); found != buttons.end()) ui_preview::pad.wButtons = found->second;
            else if (name == "stickdown") ui_preview::pad.sThumbLY = -32767;
            for (double until = ui_preview::clock_ms + number('@', 50); ui_preview::clock_ms < until;) pad_frame();
            ui_preview::pad = {};
            for (int n = 0; n < 20; ++n) pad_frame();
        }
    }

    void start_pad() {
        ui_preview::menu_window = menu->window_;
        ui_preview::screen.size = ImVec2(static_cast<float>(menu->width_), static_cast<float>(menu->height_));
        ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        menu->controller_shortcut_ = true;
        menu->set_gamepad_navigation(true);
        for (int i = 0; i < 5; ++i) pad_frame();
    }

    // Each step, and a part of what it must leave focused. "closes": B closes the menu.
    int pad_test() {
        struct Step {
            const char* press;
            const char* expect;
        };
        constexpr Step steps[]{
            {"down", "Favorite vehicles"}, // Opened with a key: the first step enters the page.
            {"down*2", "stamina"},
            {"up@1500", "Favorite vehicles"}, // Holding a direction stops at the edge,
            {"up", "##global_search"},        // and a new push crosses it.
            {"down", "Favorite vehicles"}, {"left", "Favorites###"}, {"down", "Player###"},
            {"right", "Restore all"},     // From the sidebar into the page it opened.
            {"down*4", "Health recharge"}, {"right", "Health recharge"}, {"left", "Health recharge"}, // A slider.
            {"rb", "Repair"}, {"lb", "Health recharge"}, // Another page and back to the same place.
            {"stickdown", "Stamina drain"},
            {"rb", "Repair"}, {"down*11", "All categories"}, {"right", "'80 Declasse Impaler"},
            {"left", "All categories"}, {"down@6000", "Spawn###spawn_vehicle"},
            {"rb*2", "$250,000"}, {"left", "In-Game Cheats"}, {"up@3000", "Favorites###"}, {"up", "##global_search"},
            {"a", "##global_search"}, {"down*2", "god mode"}, {"a", "God mode"}, // A recent search, then its result.
            {"b", "$250,000"}, {"b", "closes"},
            {"lb*7", "Reload trainer"}, {"down@5000", "Menu opacity"}, {"left*3", "Menu opacity"}, {"rb", "MenuPages###10"},
        };
        start_pad();
        int failures = 0;
        const auto walk_steps = [&](std::span<const Step> list) {
            for (const auto& step : list) {
                closed = false;
                press(step.press);
                const auto now = closed ? std::string("closes") : focused();
                if (now.find(step.expect) != std::string::npos) continue;
                ++failures;
                std::printf("FAILED: %s led to %s, not %s\n", step.press, now.c_str(), step.expect);
            }
        };
        walk_steps(steps);
        // The page changed right after the slider was adjusted: its value must still be saved.
        DWORD saved{}, size = sizeof(saved);
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"MenuOpacity", RRF_RT_REG_DWORD, nullptr, &saved, &size);
        if (menu->menu_opacity_ == 100 || saved != static_cast<DWORD>(menu->menu_opacity_)) {
            ++failures;
            std::printf("FAILED: menu opacity %d was saved as %lu\n", menu->menu_opacity_, saved);
        }
        constexpr Step more[]{
            {"rb*3", "Stamina drain"}, {"up", "Health recharge"},
            {"a", "Vitals / Set"}, {"left", "Health recharge"}, // A goes from a slider to its button.
            {"up@4000", "Put out fire"}, {"up", "##global_search"}, {"a", "##global_search"}, {"down", "Clear###"}, {"a", "##global_search"},
            {"down", "Put out fire"}, {"b", "closes"}, // No recent searches left: no search for B to leave.
            {"rb", "Spawn"}, {"up@6000", "Repair"}, {"down*8", "##spawn_search"}, {"left", "Vehicle###"}, // A text field: Left moves on.
        };
        walk_steps(more);
        return failures;
    }

    // Nothing to spawn: the last category must not lead into the vehicle list, and the page scrolls on.
    int pad_test_no_vehicle() {
        menu->spawn_model_ = 0;
        start_pad();
        press("rb*2");
        press("down*11");
        press("down@6000");
        press("down*3");
        const auto now = focused();
        const float scroll = pages_window() ? pages_window()->Scroll.y : 0.0f;
        if (now.find("##spawn_categories") != std::string::npos && scroll > 0.0f) return 0;
        std::printf("FAILED: below the last category: %s, page scroll %.0f\n", now.c_str(), scroll);
        return 1;
    }

    void walk() {
        start_pad();
        std::printf("%-14s %s\n", "start", focused().c_str());
        for (const auto& step : split(options.pad)) {
            closed = false;
            press(step);
            std::printf("%-14s %s%s\n", step.c_str(), focused().c_str(), closed ? "  MENU CLOSES" : "");
        }
    }

    void run() {
        const auto wanted = [this](const std::string& page) {
            return options.pages.empty() ||
                std::find(options.pages.begin(), options.pages.end(), page) != options.pages.end();
        };
        for (int i = 0; i < static_cast<int>(MenuTab::Count); ++i)
            if (wanted(tab_names[i])) shoot(tab_names[i], static_cast<MenuTab>(i));
        if (wanted("search")) shoot("search", MenuTab::Count);
        if (wanted("recent")) shoot("recent", MenuTab::Count);
    }
};

std::string issue_id(const Shot& shot, const Finding& finding) {
    // The footer is the same on every page, so it counts once.
    const std::string page = finding.rule == "footer-scrolls" ? "every page" : shot.page;
    auto id = finding.rule + " | " + page + " | " + finding.section + " | " + finding.subject;
    id.erase(id.find_last_not_of(" |") + 1); // Editors strip trailing spaces from the known-issues file.
    return id;
}

std::string html(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '&') out += "&amp;";
        else out += c;
    }
    return out;
}

void write_report(const Options& options, const std::vector<Shot>& shots) {
    std::ofstream file(options.out / "index.html", std::ios::binary);
    file << "<!doctype html><meta charset=utf-8><title>Trainer UI preview</title><style>"
        "body{background:#15181d;color:#dde3ea;font:15px/1.5 Segoe UI,sans-serif;margin:24px}"
        "img{max-width:100%;border:1px solid #333b46;margin:6px 6px 6px 0;vertical-align:top}"
        "li.note{color:#8b98a8}h2{margin-top:40px}a{color:#6fd3d8}code{color:#f0b46a}</style>"
        "<h1>Trainer UI preview</h1><p>";
    for (const auto& shot : shots) file << "<a href='#" << shot.name << "'>" << shot.name << "</a> ";
    for (const auto& shot : shots) {
        file << "<h2 id='" << shot.name << "'>" << shot.name;
        if (!shot.changed.empty()) file << " (" << shot.changed << ")";
        file << "</h2><ul>";
        for (const auto& finding : shot.findings)
            if (finding.rule != "greyed-out")
                file << "<li" << (finding.note ? " class=note" : "") << "><code>" << finding.rule << "</code> "
                     << html(finding.section) << " / " << html(finding.subject) << ": " << html(finding.detail);
        file << "</ul>";
        for (const auto& image : shot.images) file << "<img loading=lazy src='" << image << "'>";
    }
}

// Issues by id, with the scales and states they appear in.
int check_against_known(const Options& options, const std::vector<Shot>& shots) {
    std::map<std::string, std::pair<std::string, std::set<std::string>>> found;
    for (const auto& shot : shots)
        for (const auto& finding : shot.findings) {
            if (finding.note) continue;
            auto& entry = found[issue_id(shot, finding)];
            if (entry.first.empty()) entry.first = finding.detail;
            // The shot's name is the page plus a suffix for anything but 100% and a ready game.
            const auto suffix = shot.name.substr(shot.page.size());
            entry.second.insert(suffix.empty() ? "100" : suffix.substr(1));
        }
    if (options.accept) {
        std::ofstream output(options.known, std::ios::binary);
        output << "# Layout issues that already existed. The ui_layout_has_no_new_issues test fails only on\n"
                  "# issues not listed here. Delete lines as you fix them, or regenerate the file with:\n"
                  "#   tools/ui-check.ps1 -Check -Accept\n"
                  "# rule | page | section | control\n";
        for (const auto& [id, entry] : found) output << id << "\n";
        std::printf("Wrote %zu known issues to %s\n", found.size(), utf8(options.known.wstring()).c_str());
        return output ? 0 : 2;
    }
    std::set<std::string> known;
    std::ifstream input(options.known, std::ios::binary);
    if (!input) std::printf("No known-issues file: every issue counts as new.\n");
    for (std::string line; std::getline(input, line);) {
        line.erase(line.find_last_not_of(" \r\t") + 1);
        if (!line.empty() && line.front() != '#') known.insert(line);
    }
    std::size_t fresh = 0, fixed = 0;
    for (const auto& [id, entry] : found) {
        if (known.count(id)) continue;
        ++fresh;
        std::string where;
        for (const auto& config : entry.second) where += (where.empty() ? "" : ", ") + config;
        std::printf("NEW    %s\n       %s  [%s]\n", id.c_str(), entry.first.c_str(), where.c_str());
    }
    for (const auto& id : known) {
        if (found.count(id)) continue;
        ++fixed;
        std::printf("FIXED  %s  (delete it from the known issues)\n", id.c_str());
    }
    std::printf("%zu new layout issues, %zu known, %zu fixed. Checked %zu pages.\n", fresh, known.size() - fixed,
        fixed, shots.size());
    return fresh ? 1 : 0;
}

void print_shots(const std::vector<Shot>& shots) {
    for (const auto& shot : shots) {
        std::printf("\n== %s  %s\n", shot.name.c_str(), shot.changed.c_str());
        std::string greyed;
        for (const auto& finding : shot.findings) {
            if (finding.rule == "greyed-out") greyed += (greyed.empty() ? "" : ", ") + finding.subject;
            else std::printf("  %s %s | %s | %s: %s\n", finding.note ? "note " : "ISSUE", finding.rule.c_str(),
                finding.section.c_str(), finding.subject.c_str(), finding.detail.c_str());
        }
        if (!greyed.empty() && !shot.name.ends_with("-loading"))
            std::printf("  note  greyed out: %s\n", greyed.c_str());
        for (const auto& image : shot.images) std::printf("  %s\n", image.c_str());
    }
}

bool parse(int argc, wchar_t** argv, Options& options) {
    for (int i = 1; i < argc; ++i) {
        const std::string name = utf8(argv[i]);
        const auto value = [&]() -> std::wstring { return i + 1 < argc ? argv[++i] : L""; };
        if (name == "--out") options.out = fs::absolute(value());
        else if (name == "--compare") options.compare = fs::absolute(value());
        else if (name == "--known") options.known = fs::absolute(value());
        else if (name == "--search") options.search = utf8(value());
        else if (name == "--click") options.clicks.push_back(utf8(value()));
        else if (name == "--pad-test") options.pad_test = true;
        else if (name == "--pad") options.pad = utf8(value());
        else if (name == "--check") options.check = true;
        else if (name == "--accept") options.accept = true;
        else if (name == "--pages") {
            options.pages = split(utf8(value()));
            for (const auto& page : options.pages)
                if (page != "search" && page != "recent" &&
                    std::find(std::begin(tab_names), std::end(tab_names), page) == std::end(tab_names)) {
                    std::printf("Unknown page: %s\n", page.c_str());
                    return false;
                }
        } else if (name == "--states") {
            options.states.clear();
            for (const auto& state : split(utf8(value()))) options.states.push_back(state != "loading");
        } else if (name == "--scales") {
            options.scales.clear();
            for (const auto& scale : split(utf8(value())))
                options.scales.push_back(std::clamp(std::strtof(scale.c_str(), nullptr), 0.5f, 4.0f));
        } else {
            std::printf("Unknown argument: %s\n", name.c_str());
            return false;
        }
    }
    if (options.check) return !options.known.empty();
    if (!options.pad.empty() || options.pad_test) return true;
    return !options.out.empty() && !options.scales.empty() && !options.states.empty();
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    Options options;
    if (!parse(argc, argv, options)) {
        std::printf("Usage: --out DIR [--pages a,b] [--scales 1,1.5] [--states live,loading]\n"
                    "       [--click LABEL]... [--search TEXT] [--compare DIR]\n"
                    "       --check --known FILE [--accept]\n"
                    "       --pad down,a,rb*2,left@500   Press controller buttons and print the focus.\n"
                    "       --pad-test\n");
        return 2;
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 2;
    std::vector<Shot> shots;
    bool skipped = false;
    int failures = 0;
    {
        Sandbox sandbox;
        if (!sandbox.ok()) {
            std::printf("Could not isolate the registry and user folder; nothing was run.\n");
            return 2;
        }
        std::error_code error;
        fs::remove(sandbox.directory() / L"gta6master" / L"locations.txt", error);
        saved_locations::save({"Beach house", -1234.5f, 2345.6f, 31.2f, 90.0f});
        saved_locations::save({"Airfield hangar with a fairly long name", 812.0f, -77.0f, 12.0f, 180.0f});
        std::ofstream(sandbox.directory() / L"gta6master" / L"scripts" / L"sample.lua") << 
            "gta6master.register_tab(\"Sample\", function(ui)\n"
            "    ui.text(\"A sample script tab\")\n"
            "    if ui.button(\"Write to log\") then gta6master.log(\"clicked\") end\n"
            "end)\n";
        lua_scripts::initialize();
        if (!options.check && options.pad.empty() && !options.pad_test) fs::create_directories(options.out);

        const auto run = [&](float scale, bool ready, bool no_vehicle = false) {
            MenuPreview preview{options, shots, scale, ready};
            if (preview.start()) {
                if (options.pad_test) failures += no_vehicle ? preview.pad_test_no_vehicle() : preview.pad_test();
                else if (options.pad.empty()) preview.run();
                else preview.walk();
                return;
            }
            skipped = true;
            std::printf("SKIPPED  %.2f\n", scale);
        };
        if (options.pad_test) {
            run(1.0f, true);
            run(1.0f, true, true);
        } else if (options.check) {
            for (const float scale : {1.0f, 1.5f}) run(scale, true);
            run(1.0f, false);
        } else {
            for (const float scale : options.scales)
                for (const bool ready : options.states) run(scale, ready);
        }
        lua_scripts::shutdown();
    }
    if (options.pad_test && !failures && !skipped) std::printf("controller walk passed\n");
    if (!options.pad.empty() || options.pad_test) return skipped ? 2 : failures ? 1 : 0;
    if (shots.empty() || (options.accept && skipped)) return 2;
    if (options.check) return check_against_known(options, shots);
    write_report(options, shots);
    print_shots(shots);
    return 0;
}
