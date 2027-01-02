#pragma once

// Records the rectangle of every widget and text the menu draws, for the layout checks.
// Widgets arrive through ImGui's item hooks; plain text has no id and is not reported there, so
// preview.cpp sends app.cpp's ImGui::Text* calls through the wrappers below.

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdarg>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

void menu_search_item_add(ImGuiContext* context, ImGuiID id, const ImRect& rect, const ImGuiLastItemData* item);
void menu_search_item_info(ImGuiContext* context, ImGuiID id, const char* label, ImGuiItemStatusFlags flags);

namespace ui_preview {

enum class Kind { Widget, Text, Section, Pane }; // Pane: a child window, as an item of its parent.

struct Item {
    Kind kind{};
    ImGuiID id{};
    std::string label;   // As drawn, with any ## suffix.
    std::string lookup;  // Format string or label, used to find the message key.
    std::string preview; // Combo only: the text shown in the closed box.
    std::string section;
    std::string drawn; // Section only: the heading text as it appears.
    int tab{-1};
    ImRect rect;  // Everything, label included.
    ImRect frame; // The control itself (a slider without its label).
    ImRect clip;  // What was visible when it was drawn.
    ImGuiWindow* window{};
    ImGuiItemFlags flags{};
    float font_size{}; // After the frame ImGui no longer reports the scaled size.
    bool selectable{};
    bool in_table{};
    ImRect table; // The table's outer rectangle, when in_table (final once EndTable ran).
    ImGuiID table_id{};
};

struct Recorder {
    std::vector<Item> items;
    int tab{-1};
    std::string section;
    std::string heading; // Last text drawn with an explicit end, which is how section() draws.
    bool paused{};

    void reset() {
        items.clear();
        tab = -1;
        section.clear();
    }
    Item* add(Kind kind) {
        auto& g = *ImGui::GetCurrentContext();
        auto* window = g.CurrentWindow;
        if (paused || !window || std::string_view(window->RootWindow->Name) == "##search_index") return nullptr;
        Item item;
        item.kind = kind;
        item.id = g.LastItemData.ID;
        item.section = section;
        item.tab = tab;
        item.rect = g.LastItemData.Rect;
        item.frame = g.LastItemData.NavRect;
        item.clip = window->ClipRect;
        item.window = window;
        item.flags = g.LastItemData.ItemFlags;
        item.font_size = g.FontSize;
        if (g.CurrentTable) {
            item.in_table = true;
            item.table = g.CurrentTable->OuterRect;
            item.table_id = g.CurrentTable->ID;
        }
        items.push_back(std::move(item));
        return &items.back();
    }
    Item* last_widget() {
        const auto id = ImGui::GetCurrentContext()->LastItemData.ID;
        for (auto it = items.rbegin(); it != items.rend(); ++it)
            if (it->kind == Kind::Widget && it->id == id) return &*it;
        return nullptr;
    }
};

inline Recorder recorder;

inline void record_text(const char* format, va_list args) {
    char buffer[4096];
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    if (!buffer[0]) return;
    if (auto* item = recorder.add(Kind::Text)) {
        item->label = buffer;
        item->lookup = std::string_view(format) == "%s" ? buffer : format;
    }
}

// ImGui does not report combo labels through the hooks.
inline void record_combo(const char* label, const char* preview) {
    if (auto* item = recorder.last_widget()) {
        item->label = item->lookup = label;
        item->preview = preview ? preview : "";
    }
}

} // namespace ui_preview

void ImGuiTestEngineHook_ItemAdd(ImGuiContext* context, ImGuiID id, const ImRect& rect, const ImGuiLastItemData* data) {
    menu_search_item_add(context, id, rect, data);
    if (!data || data != &context->LastItemData) return;
    // Child windows report themselves as items; they are containers, not controls.
    for (const auto* window : context->Windows)
        if (window->ChildId == id) {
            ui_preview::recorder.add(ui_preview::Kind::Pane);
            return;
        }
    ui_preview::recorder.add(ui_preview::Kind::Widget);
}

void ImGuiTestEngineHook_ItemInfo(ImGuiContext* context, ImGuiID id, const char* label, ImGuiItemStatusFlags flags) {
    if (label && id == context->LastItemData.ID)
        if (auto* item = ui_preview::recorder.last_widget(); item && item->label.empty())
            item->label = item->lookup = label;
    menu_search_item_info(context, id, label, flags);
}

namespace ImGui {

inline void preview_Text(const char* format, ...) {
    va_list args;
    va_start(args, format);
    TextV(format, args);
    va_end(args);
    va_start(args, format);
    ui_preview::record_text(format, args);
    va_end(args);
}
inline void preview_TextDisabled(const char* format, ...) {
    va_list args;
    va_start(args, format);
    TextDisabledV(format, args);
    va_end(args);
    va_start(args, format);
    ui_preview::record_text(format, args);
    va_end(args);
}
inline void preview_TextWrapped(const char* format, ...) {
    va_list args;
    va_start(args, format);
    TextWrappedV(format, args);
    va_end(args);
    va_start(args, format);
    ui_preview::record_text(format, args);
    va_end(args);
}
inline void preview_TextColored(const ImVec4& color, const char* format, ...) {
    va_list args;
    va_start(args, format);
    TextColoredV(color, format, args);
    va_end(args);
    va_start(args, format);
    ui_preview::record_text(format, args);
    va_end(args);
}
inline void preview_TextUnformatted(const char* text, const char* end) {
    TextUnformatted(text, end);
    ui_preview::recorder.heading.assign(text, end);
}
// While a table is drawn its outer rectangle still reaches down to the window's work area, so the
// items recorded in it get the rectangle the table really took once it ends.
inline void preview_EndTable() {
    auto& g = *ImGui::GetCurrentContext();
    const ImGuiTable* table = g.CurrentTable;
    const ImGuiID id = table ? table->ID : 0;
    EndTable();
    if (!id) return;
    const ImRect drawn = g.LastItemData.Rect;
    for (auto& item : ui_preview::recorder.items)
        if (item.in_table && item.table_id == id) item.table = drawn;
}
inline void preview_TextUnformatted(const char* text) {
    TextUnformatted(text);
    if (auto* item = *text ? ui_preview::recorder.add(ui_preview::Kind::Text) : nullptr) item->label = item->lookup = text;
}
inline bool preview_BeginCombo(const char* label, const char* preview, ImGuiComboFlags flags = 0) {
    const bool open = BeginCombo(label, preview, flags);
    if (!open) ui_preview::record_combo(label, preview);
    return open;
}
inline bool preview_Combo(const char* label, int* current, const char* const items[], int count) {
    const char* preview = *current >= 0 && *current < count ? items[*current] : "";
    const bool changed = Combo(label, current, items, count);
    ui_preview::record_combo(label, preview);
    return changed;
}
template<typename... Args>
bool preview_Selectable(const char* label, Args&&... args) {
    const bool clicked = Selectable(label, std::forward<Args>(args)...);
    if (auto* item = ui_preview::recorder.last_widget()) item->selectable = true;
    return clicked;
}

} // namespace ImGui
