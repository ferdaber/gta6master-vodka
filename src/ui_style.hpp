#pragma once

#include <imgui.h>

// Colours and small helpers shared by the menu and the Lua UI. Contrast ratios are against the page
// background (ChildBg 0.071, 0.086, 0.110).
namespace ui_style {

// The spacing scale, in unscaled pixels (multiply by the DPI scale). Every gap in the menu is one of
// these: heading to its line (XS), line to first control (M), related rows (ItemSpacing), groups inside
// a section (M), page padding (L), section to section (XL).
inline constexpr float kSpaceXS = 4.0f;
inline constexpr float kSpaceS = 8.0f;
inline constexpr float kSpaceM = 12.0f;
inline constexpr float kSpaceL = 16.0f;
inline constexpr float kSpaceXL = 24.0f;

inline constexpr ImVec4 kAccent(0.43f, 0.85f, 0.87f, 1.0f);       // headings, title (10.9:1)
inline constexpr ImVec4 kBorderStrong(0.33f, 0.40f, 0.50f, 1.0f); // control edges (3.1:1)
inline constexpr ImVec4 kBorderQuiet(0.17f, 0.21f, 0.27f, 0.75f); // window, page, popup outlines
inline constexpr ImVec4 kOn(0.16f, 0.45f, 0.50f, 1.0f);           // ticked checkbox fill (3.3:1)
inline constexpr ImVec4 kOnHovered(0.19f, 0.50f, 0.55f, 1.0f);
inline constexpr ImVec4 kOnActive(0.22f, 0.55f, 0.61f, 1.0f);
// Check mark: white, 5.5:1 on kOn and 4.6:1 on kOnHovered.
inline constexpr ImVec4 kCheckMark(1.0f, 1.0f, 1.0f, 1.0f);

// Buttons that kill, explode, destroy or delete: red, so they are not hit by accident. White text is 10:1
// on the base fill, 5.6:1 hovered and 4.7:1 pressed. The frame border is the normal control border.
inline constexpr ImVec4 kDanger(0.45f, 0.16f, 0.16f, 1.0f);
inline constexpr ImVec4 kDangerHovered(0.75f, 0.20f, 0.20f, 1.0f);
inline constexpr ImVec4 kDangerActive(0.82f, 0.26f, 0.26f, 1.0f);
inline constexpr ImVec4 kDangerText(1.0f, 1.0f, 1.0f, 1.0f);

// A button in the danger style. No confirmation step: where it sits (last on its page) is the guard.
inline bool danger_button(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f)) {
    ImGui::PushStyleColor(ImGuiCol_Button, kDanger);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kDangerHovered);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, kDangerActive);
    ImGui::PushStyleColor(ImGuiCol_Text, kDangerText);
    const bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    return clicked;
}

// A checkbox that is filled teal while ticked.
inline bool checkbox(const char* label, bool* value) {
    const bool on = *value;
    if (on) {
        ImGui::PushStyleColor(ImGuiCol_FrameBg, kOn);
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, kOnHovered);
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, kOnActive);
        ImGui::PushStyleColor(ImGuiCol_CheckMark, kCheckMark);
    }
    const bool changed = ImGui::Checkbox(label, value);
    if (on) ImGui::PopStyleColor(4);
    return changed;
}

} // namespace ui_style
