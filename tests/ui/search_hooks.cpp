// src/menu_search.cpp with its ImGui item hooks renamed, so the preview can record every widget and
// then pass the call on. ImGui is included first: only the two definitions below get the new names.
#include <imgui.h>
#include <imgui_internal.h>

#define ImGuiTestEngineHook_ItemAdd menu_search_item_add
#define ImGuiTestEngineHook_ItemInfo menu_search_item_info
void menu_search_item_add(ImGuiContext* context, ImGuiID id, const ImRect& rect, const ImGuiLastItemData* item);
void menu_search_item_info(ImGuiContext* context, ImGuiID id, const char* label, ImGuiItemStatusFlags flags);
#include "../../src/menu_search.cpp"
