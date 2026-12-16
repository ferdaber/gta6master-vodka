// Menu search: text matching, recent searches, and the ImGui hooks that index and find widgets.
// Runs ImGui without a window or renderer.
#include "menu_search.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char* what) {
    if (!condition) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

bool has_item(const std::vector<menu_search::Item>& items, const char* label, int tab, const char* section) {
    return std::any_of(items.begin(), items.end(), [&](const menu_search::Item& item) {
        return item.label == label && item.tab == tab && item.section == section;
    });
}

bool has_label(const std::vector<menu_search::Item>& items, const char* label) {
    return std::any_of(items.begin(), items.end(),
        [&](const menu_search::Item& item) { return item.label == label; });
}

void text_matching() {
    using menu_search::normalize;
    check(normalize("  Ação   Rápida ") == "acao rapida", "accents, case and spaces are folded");
    check(normalize("GOD Mode") == "god mode", "upper case is folded");
    check(normalize("\xEF\xBC\xA1\xEF\xBC\xA2") == "ab", "full-width letters are folded");
    check(normalize("") .empty(), "empty text stays empty");

    const auto query = menu_search::terms("  mode   GOD ");
    check(query.size() == 2 && query[0] == "mode" && query[1] == "god", "query splits into words");
    check(menu_search::matches("infinite god mode", query), "words match in any order");
    check(!menu_search::matches("god", query), "every word must match");
    check(menu_search::matches("anything", menu_search::terms("   ")), "a blank query matches everything");
    check(menu_search::matches(normalize("Velocidade máxima"), menu_search::terms("MAXIMA")),
        "accents in the label do not matter");

    check(menu_search::visible_label("Clear###clear_recent") == "Clear", "### id is removed");
    check(menu_search::visible_label("  Speed##slider") == "Speed", "## id and spaces are removed");
    check(menu_search::visible_label("##hidden").empty(), "hidden labels are empty");
}

void recent_searches() {
    std::vector<std::string> recent;
    menu_search::remember(recent, "god");
    menu_search::remember(recent, "vehicle");
    menu_search::remember(recent, "  ");
    check(recent.size() == 2 && recent[0] == "vehicle", "most recent first, blanks ignored");
    menu_search::remember(recent, "GÓD");
    check(recent.size() == 2 && recent[0] == "GÓD" && recent[1] == "vehicle", "same search moves to the front");
    for (int i = 0; i < 20; ++i) menu_search::remember(recent, "q" + std::to_string(i), 8);
    check(recent.size() == 8 && recent[0] == "q19", "list keeps the limit");
}

void new_frame() {
    auto& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(800.0f, 600.0f);
    io.DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
}

void end_frame() {
    ImGui::Render();
}

// A tab with more content than fits: a section, buttons far below the fold, a child window and a
// collapsed header.
void draw_tab(int tab) {
    menu_search::set_scope(tab);
    menu_search::set_section("Main##sec");
    ImGui::SeparatorText("Main##sec");
    for (int i = 0; i < 60; ++i) {
        char label[32];
        std::snprintf(label, sizeof(label), "Button %d##b", i);
        ImGui::Button(label);
    }
    ImGui::BeginChild("Inner", ImVec2(0.0f, 80.0f), ImGuiChildFlags_Borders);
    static bool inside = false;
    ImGui::Checkbox("Inside child", &inside);
    ImGui::EndChild();
    if (ImGui::CollapsingHeader("Closed header")) {
        static bool hidden = false;
        ImGui::Checkbox("Hidden option", &hidden);
    }
    menu_search::set_scope(-1);
}

void capture() {
    new_frame();
    ImGui::SetNextWindowPos(ImVec2(-5000.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(400.0f, 200.0f));
    ImGui::Begin("##index", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoSavedSettings);
    menu_search::begin_capture();
    ImGui::PushID(3);
    draw_tab(3);
    ImGui::PopID();
    const auto items = menu_search::end_capture();
    ImGui::End();
    end_frame();

    check(has_item(items, "Button 0", 3, "Main"), "first widget is recorded with its section");
    check(has_item(items, "Button 59", 3, "Main"), "widgets below the fold of an off-screen window are recorded");
    check(has_item(items, "Inside child", 3, "Main"), "widgets inside child windows are recorded");
    check(has_label(items, "Closed header"), "collapsing headers are recorded");
    check(!has_label(items, "Hidden option"), "contents of a closed header stay hidden");
    check(!has_label(items, "Inner"), "child windows are not recorded as widgets");
    check(!ImGui::GetCurrentContext() || !ImGui::GetIO().WantCaptureKeyboard, "capture leaves no active widget");
}

float jump_scroll() {
    float scroll = 0.0f;
    for (int frame = 0; frame < 4; ++frame) {
        new_frame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(400.0f, 200.0f));
        ImGui::Begin("Menu", nullptr, ImGuiWindowFlags_NoSavedSettings);
        draw_tab(5);
        scroll = ImGui::GetScrollY();
        ImGui::End();
        end_frame();
    }
    return scroll;
}

void jump() {
    check(jump_scroll() == 0.0f, "the page starts at the top");
    menu_search::request_jump(5, "Button 50##other");
    check(menu_search::pending_jump_tab() == 5, "a jump waits for its tab");
    const float scroll = jump_scroll();
    check(scroll > 100.0f, "a jump scrolls to a widget below the fold");
    check(menu_search::pending_jump_tab() == -1, "a jump ends once the widget is found");

    menu_search::request_jump(4, "Button 1");
    jump_scroll();
    check(menu_search::pending_jump_tab() == 4, "a jump ignores other tabs");
}

// Like the menu: pages live in a child of a root window that overflows a little, and the tab's
// contents only appear on the frame the jump runs, so the child's scroll limit is stale then.
void jump_in_child() {
    float root_scroll = 0.0f;
    float page_scroll = 0.0f;
    for (int frame = 0; frame < 6; ++frame) {
        const bool tab_open = frame >= 2;
        if (frame == 2) menu_search::request_jump(6, "Button 50");
        new_frame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(400.0f, 200.0f));
        ImGui::Begin("Shell", nullptr, ImGuiWindowFlags_NoSavedSettings);
        ImGui::BeginChild("Pages", ImVec2(0.0f, 150.0f), ImGuiChildFlags_Borders);
        if (tab_open) draw_tab(6);
        page_scroll = ImGui::GetScrollY();
        ImGui::EndChild();
        ImGui::Dummy(ImVec2(10.0f, 60.0f));
        root_scroll = ImGui::GetScrollY();
        ImGui::End();
        end_frame();
    }
    check(page_scroll > 100.0f, "a jump scrolls the page child");
    check(root_scroll == 0.0f, "a jump never scrolls the root window");
}

// A tab whose only widget sits under a closed header drawn with menu_search::collapsing_header.
bool draw_header_tab(int tab) {
    bool drawn = false;
    menu_search::set_scope(tab);
    menu_search::set_section("Group##sec");
    if (menu_search::collapsing_header("Folded##h")) {
        static float value = 0.0f;
        ImGui::SliderFloat("Folded slider", &value, 0.0f, 1.0f);
        drawn = true;
    }
    menu_search::set_scope(-1);
    return drawn;
}

void header_search() {
    new_frame();
    ImGui::SetNextWindowPos(ImVec2(-5000.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(400.0f, 200.0f));
    ImGui::Begin("##index2", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoSavedSettings);
    menu_search::begin_capture();
    draw_header_tab(7);
    const auto items = menu_search::end_capture();
    ImGui::End();
    end_frame();
    check(has_item(items, "Folded slider", 7, "Group"), "widgets under a closed header are indexed");
    const auto found = std::find_if(items.begin(), items.end(),
        [](const menu_search::Item& item) { return item.label == "Folded slider"; });
    check(found != items.end() && found->header == "Folded", "an indexed widget records its header");

    // The real window keeps the header closed until a jump asks for its widget.
    bool drawn = false;
    for (int frame = 0; frame < 3; ++frame) {
        new_frame();
        ImGui::Begin("Real", nullptr, ImGuiWindowFlags_NoSavedSettings);
        drawn = draw_header_tab(7);
        ImGui::End();
        end_frame();
    }
    check(!drawn, "the header stays closed in the real window");
    menu_search::request_jump(7, "Folded slider", "Folded");
    for (int frame = 0; frame < 3; ++frame) {
        new_frame();
        ImGui::Begin("Real", nullptr, ImGuiWindowFlags_NoSavedSettings);
        drawn = draw_header_tab(7);
        ImGui::End();
        end_frame();
    }
    check(drawn, "a jump opens the header");
    check(menu_search::pending_jump_tab() == -1, "a jump into a header finds its widget");
}

// A short "Set" button drawn under an alias is indexed and jumped to under its full label, and many of them
// do not fill the index with identical "Set" results.
void draw_alias_tab(int tab) {
    menu_search::set_scope(tab);
    for (int i = 0; i < 40; ++i) {
        char full[48];
        std::snprintf(full, sizeof(full), "Apply value %d", i);
        ImGui::PushID(i);
        menu_search::set_alias(full);
        ImGui::Button("Set");
        menu_search::clear_alias();
        ImGui::PopID();
    }
    ImGui::Button("Set");
    menu_search::set_scope(-1);
}

void alias_search() {
    new_frame();
    ImGui::SetNextWindowPos(ImVec2(-5000.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(400.0f, 200.0f));
    ImGui::Begin("##index3", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoSavedSettings);
    menu_search::begin_capture();
    draw_alias_tab(8);
    const auto items = menu_search::end_capture();
    ImGui::End();
    end_frame();
    check(has_item(items, "Apply value 0", 8, ""), "an aliased button is indexed under its full label");
    check(has_item(items, "Apply value 39", 8, ""), "every aliased button is indexed");
    check(has_label(items, "Set"), "a button drawn after the alias was cleared keeps its own label");
    check(std::count_if(items.begin(), items.end(), [](const menu_search::Item& item) { return item.label == "Set"; }) == 1,
        "identical short labels are not indexed once per button");

    menu_search::request_jump(8, "Apply value 30");
    float scroll = 0.0f;
    for (int frame = 0; frame < 4; ++frame) {
        new_frame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(400.0f, 200.0f));
        ImGui::Begin("Menu", nullptr, ImGuiWindowFlags_NoSavedSettings);
        draw_alias_tab(8);
        scroll = ImGui::GetScrollY();
        ImGui::End();
        end_frame();
    }
    check(scroll > 100.0f, "a jump to an aliased button scrolls to it");
    check(menu_search::pending_jump_tab() == -1, "a jump finds the aliased button by its full label");
}

} // namespace

int main() {
    text_matching();
    recent_searches();

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefault();
    menu_search::install(ImGui::GetCurrentContext());
    capture();
    jump();
    jump_in_child();
    header_search();
    alias_search();
    ImGui::DestroyContext();

    if (failures == 0) std::printf("menu search tests passed\n");
    return failures == 0 ? 0 : 1;
}
