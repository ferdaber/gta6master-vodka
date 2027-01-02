#include "menu_search.hpp"

#include "pad_navigation.hpp"

#include <Windows.h>

#include <algorithm>
#include <cwctype>

#include <imgui.h>
#include <imgui_internal.h>

namespace {

constexpr double jump_timeout = 1.0;
constexpr double flash_hold = 1.1;
constexpr double flash_fade = 0.7;

struct State {
    bool capturing{};
    int scope{-1};
    bool text_field{};  // A text field is being submitted.
    std::string section;
    std::string header;
    std::string alias;
    std::vector<menu_search::Item> items;
    int jump_tab{-1};
    std::string jump_label;
    std::string jump_header;
    double jump_deadline{};
    bool jump_focus{};
    ImGuiID flash_id{};
    double flash_start{};
    ImGuiID nav_inputable_id{};  // The focused item when it is a slider or drag.
    int nav_inputable_frame{-1};
};

State state;

std::wstring widen(std::string_view text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

std::string narrow(std::wstring_view text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
        nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size,
        nullptr, nullptr);
    return result;
}

// Combining accents (é -> e + U+0301 after decomposition).
bool is_mark(wchar_t c) {
    return c >= 0x0300 && c <= 0x036F;
}

bool is_space(wchar_t c) {
    return std::iswspace(c) || c == 0x00A0;
}

double now() {
    return ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0;
}

// ImGui reports a widget only when it is inside the clip rectangle. The flag meant for logging
// turns that test off, so a jump finds a widget scrolled out of view.
void set_unclipped(bool unclipped) {
    if (auto* context = ImGui::GetCurrentContext(); context && !context->LogEnabled)
        context->ItemUnclipByLog = unclipped;
}

} // namespace

namespace menu_search {

std::string normalize(std::string_view text) {
    std::wstring wide = widen(text);
    if (wide.empty()) return {};
    // Decompose accented letters.
    const int folded_size = FoldStringW(MAP_COMPOSITE, wide.c_str(),
        static_cast<int>(wide.size()), nullptr, 0);
    if (folded_size > 0) {
        std::wstring folded(static_cast<std::size_t>(folded_size), L'\0');
        if (FoldStringW(MAP_COMPOSITE, wide.c_str(), static_cast<int>(wide.size()),
                folded.data(), folded_size) > 0)
            wide.swap(folded);
    }
    const int lower_size = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, wide.c_str(),
        static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr, 0);
    if (lower_size > 0) {
        std::wstring lower(static_cast<std::size_t>(lower_size), L'\0');
        if (LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, wide.c_str(), static_cast<int>(wide.size()),
                lower.data(), lower_size, nullptr, nullptr, 0) > 0)
            wide.swap(lower);
    }
    std::wstring result;
    result.reserve(wide.size());
    bool pending_space = false;
    for (const wchar_t c : wide) {
        if (is_mark(c)) continue;
        if (is_space(c)) {
            pending_space = !result.empty();
            continue;
        }
        if (pending_space) result += L' ';
        pending_space = false;
        result += c;
    }
    return narrow(result);
}

std::vector<std::string> terms(std::string_view query) {
    std::vector<std::string> result;
    const auto normalized = normalize(query);
    std::size_t start = 0;
    while (start < normalized.size()) {
        auto end = normalized.find(' ', start);
        if (end == std::string::npos) end = normalized.size();
        if (end > start) result.emplace_back(normalized.substr(start, end - start));
        start = end + 1;
    }
    return result;
}

bool matches(std::string_view normalized, const std::vector<std::string>& terms) {
    return std::all_of(terms.begin(), terms.end(),
        [normalized](const std::string& term) { return normalized.find(term) != std::string_view::npos; });
}

std::string_view visible_label(std::string_view label) {
    if (const auto id = label.find("##"); id != std::string_view::npos) label = label.substr(0, id);
    while (!label.empty() && (label.front() == ' ' || label.front() == '\t')) label.remove_prefix(1);
    while (!label.empty() && (label.back() == ' ' || label.back() == '\t')) label.remove_suffix(1);
    return label;
}

void remember(std::vector<std::string>& recent, std::string_view query, std::size_t limit) {
    query = visible_label(query);
    const auto key = normalize(query);
    if (key.empty()) return;
    recent.erase(std::remove_if(recent.begin(), recent.end(),
        [&key](const std::string& entry) { return normalize(entry) == key; }), recent.end());
    recent.insert(recent.begin(), std::string(query));
    if (recent.size() > limit) recent.resize(limit);
}

void install(ImGuiContext* context) {
    if (context) context->TestEngineHookItems = true;
}

void begin_capture() {
    state.capturing = true;
    state.items.clear();
    state.section.clear();
    state.header.clear();
    // Logging also stops ImGui from skipping clipped widgets and child windows. Depth 0 keeps
    // collapsed headers closed, so every result can be shown by switching tabs.
    ImGui::LogToBuffer(0);
}

std::vector<Item> end_capture() {
    if (auto* context = ImGui::GetCurrentContext(); context && context->LogEnabled) {
        ImGui::LogFinish();
        context->LogBuffer.clear();
    }
    state.capturing = false;
    state.scope = -1;
    state.section.clear();
    state.header.clear();
    std::vector<Item> result;
    result.reserve(state.items.size());
    for (auto& item : state.items) {
        const bool seen = std::any_of(result.begin(), result.end(),
            [&item](const Item& kept) { return kept.label == item.label; });
        if (!seen) result.push_back(std::move(item));
    }
    state.items.clear();
    return result;
}

void set_scope(int tab) {
    state.scope = tab;
    state.section.clear();
    state.header.clear();
    if (!state.capturing) set_unclipped(tab >= 0 && tab == pending_jump_tab());
}

void set_section(std::string_view label) {
    if (state.capturing) {
        state.section = visible_label(label);
        state.header.clear();
    }
}

void set_alias(std::string_view label) { state.alias = visible_label(label); }

void clear_alias() { state.alias.clear(); }

void request_jump(int tab, std::string_view label, std::string_view header, bool focus) {
    state.jump_tab = tab;
    state.jump_label = visible_label(label);
    state.jump_header = visible_label(header);
    state.jump_deadline = now() + jump_timeout;
    state.jump_focus = focus;
}

int pending_jump_tab() {
    if (state.jump_tab >= 0 && now() > state.jump_deadline) state.jump_tab = -1;
    return state.jump_tab;
}

bool collapsing_header(const char* label) {
    const auto visible = visible_label(label);
    if (state.capturing) {
        ImGui::SetNextItemOpen(true);
        const bool open = ImGui::CollapsingHeader(label);
        state.header = visible;
        return open;
    }
    if (state.jump_tab >= 0 && state.jump_tab == state.scope && !state.jump_header.empty() &&
        state.jump_header == visible && now() <= state.jump_deadline)
        ImGui::SetNextItemOpen(true);
    return ImGui::CollapsingHeader(label);
}

TextField::TextField() noexcept { state.text_field = true; }
TextField::~TextField() { state.text_field = false; }

bool search_input(const char* label, const char* hint, char* query, std::size_t size, bool clear,
    ImGuiInputTextFlags flags, ImGuiInputTextCallback callback, void* user_data) {
    if (clear) {
        query[0] = '\0';
        if (ImGui::GetActiveID() == ImGui::GetID(label)) ImGui::ClearActiveID();
    }
    const TextField text_field;
    const bool result = ImGui::InputTextWithHint(label, hint, query, size, flags, callback, user_data);
    // A box that has just lost the focus writes its own copy of the text back.
    if (clear) query[0] = '\0';
    return result && !clear;
}

bool focused_item_inputable() {
    const ImGuiContext* g = ImGui::GetCurrentContext();
    return g && g->NavId != 0 && g->NavId == state.nav_inputable_id && g->FrameCount - state.nav_inputable_frame <= 1;
}

} // namespace menu_search

// ImGui item hooks, declared in imgui_internal.h when IMGUI_ENABLE_TEST_ENGINE is defined.
// Controller: D-pad Left or Right on a focused slider adjusts it right away. ImGui first wants A
// to activate a slider, and otherwise moves the focus sideways. The hook runs inside ItemAdd,
// after the item's nav scoring and before the widget checks NavActivateId, so the slider is
// activated in this frame and the same press already moves its value. Only Inputable items
// qualify (sliders and drags; text fields too, hence TextField). Up and Down still leave the slider.
void ImGuiTestEngineHook_ItemAdd(ImGuiContext* context, ImGuiID id, const ImRect&, const ImGuiLastItemData* item) {
    if (!context || !item) return;
    ImGuiContext& g = *context;
    if (id != g.NavId || state.text_field || !(item->ItemFlags & ImGuiItemFlags_Inputable)) return;
    state.nav_inputable_id = id;
    state.nav_inputable_frame = g.FrameCount;
    if (g.ActiveId == id) return;
    if (!g.NavMoveSubmitted || g.NavInputSource != ImGuiInputSource_Gamepad ||
        (g.NavMoveFlags & ImGuiNavMoveFlags_IsTabbing) ||
        (g.NavMoveDir != ImGuiDir_Left && g.NavMoveDir != ImGuiDir_Right))
        return;
    ImGui::NavMoveRequestCancel();
    pad_navigation::step_used();
    g.NavActivateId = id;
    g.NavActivateFlags = ImGuiActivateFlags_PreferTweak;
}

void ImGuiTestEngineHook_ItemInfo(ImGuiContext* context, ImGuiID id, const char* label, ImGuiItemStatusFlags) {
    if (!context || !label || state.scope < 0) return;
    // A button drawn as a short "Set" is indexed and jumped to under its full label.
    if (!state.alias.empty()) label = state.alias.c_str();
    ImGuiContext& g = *context;
    ImGuiWindow* window = g.CurrentWindow;
    // Begin() reports windows through the same hook; only widgets are wanted.
    if (!window || ImGui::FindWindowByID(id)) return;
    if (state.capturing) {
        const auto visible = menu_search::visible_label(label);
        if (!visible.empty()) state.items.push_back({state.scope, std::string(visible), state.section, state.header});
        return;
    }
    const double time = g.Time;
    if (state.jump_tab == state.scope) {
        if (time > state.jump_deadline) {
            state.jump_tab = -1;
        } else if (menu_search::visible_label(label) == state.jump_label) {
            // Scroll the item's window and its child-window parents, but never the
            // menu's root window. ImGui's own parent pass would also scroll the
            // root: on the frame a tab is selected the child's scroll limit is
            // still the previous page's, so the item looks hidden from the parent.
            ImGuiWindow* target = window;
            ImRect rect = g.LastItemData.Rect;
            ImGuiScrollFlags flags = ImGuiScrollFlags_AlwaysCenterY | ImGuiScrollFlags_NoScrollParent;
            for (;;) {
                const ImVec2 delta = ImGui::ScrollToRectEx(target, rect, flags);
                ImGuiWindow* parent = target->ParentWindow;
                if (!(target->Flags & ImGuiWindowFlags_ChildWindow) || !parent ||
                    !(parent->Flags & ImGuiWindowFlags_ChildWindow)) {
                    break;
                }
                rect.Translate(ImVec2(-delta.x, -delta.y));
                flags = ImGuiScrollFlags_KeepVisibleEdgeY | ImGuiScrollFlags_NoScrollParent;
                target = parent;
            }
            if (state.jump_focus) pad_navigation::focus_last_item();
            state.jump_tab = -1;
            state.flash_id = id;
            state.flash_start = time;
        }
    }
    if (state.flash_id != 0 && id == state.flash_id) {
        const double age = time - state.flash_start;
        if (age > flash_hold + flash_fade) {
            state.flash_id = 0;
            return;
        }
        const float strength = age <= flash_hold ? 1.0f :
            static_cast<float>(1.0 - (age - flash_hold) / flash_fade);
        const float pad = 3.0f * g.Style.FontScaleDpi;
        const ImVec2 min(g.LastItemData.Rect.Min.x - pad, g.LastItemData.Rect.Min.y - pad);
        const ImVec2 max(g.LastItemData.Rect.Max.x + pad, g.LastItemData.Rect.Max.y + pad);
        const float rounding = g.Style.FrameRounding + pad;
        window->DrawList->AddRectFilled(min, max,
            ImGui::GetColorU32(ImVec4(0.28f, 0.77f, 0.82f, 0.16f * strength)), rounding);
        window->DrawList->AddRect(min, max,
            ImGui::GetColorU32(ImVec4(0.42f, 0.88f, 0.92f, 0.95f * strength)), rounding, 0, 2.0f);
    }
}

void ImGuiTestEngineHook_Log(ImGuiContext*, const char*, ...) {}

const char* ImGuiTestEngine_FindItemDebugLabel(ImGuiContext*, ImGuiID) {
    return nullptr;
}
