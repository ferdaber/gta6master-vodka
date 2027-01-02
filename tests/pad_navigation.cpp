// Controller navigation: the pace of the D-pad and the sticks, and the page glide after the
// focused widget. Runs ImGui without a window or renderer.
#include "pad_navigation.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>

using pad_navigation::Direction;
using pad_navigation::Mover;
using pad_navigation::Pad;

namespace {

int failures = 0;

void check(bool condition, const char* what) {
    if (!condition) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

Pad left_stick(float x, float y) {
    Pad pad;
    pad.left_x = x;
    pad.left_y = y;
    return pad;
}

Pad right_stick(float x, float y) {
    Pad pad;
    pad.right_x = x;
    pad.right_y = y;
    return pad;
}

// Holds `pad` for `ms` and counts the steps in `direction`; any other step counts as -1000.
int steps(Mover& mover, double& now, const Pad& pad, double ms, Direction direction, double frame = 8.0) {
    int count = 0;
    for (const double end = now + ms; now < end; now += frame) {
        const auto step = mover.update(pad, now);
        if (step == Direction::None) continue;
        count += step == direction ? 1 : -1000;
    }
    return count;
}

void pace() {
    const Pad idle;
    Pad down;
    down.down = true;
    double now = 1000.0;
    Mover mover;
    check(steps(mover, now, down, 500.0, Direction::Down) == 0, "a direction held from the start is no move");
    steps(mover, now, idle, 50.0, Direction::None);
    check(steps(mover, now, down, 200.0, Direction::Down) == 1, "a tap is one step");
    steps(mover, now, idle, 50.0, Direction::None);

    const int first = steps(mover, now, down, 1000.0, Direction::Down);
    const int second = steps(mover, now, down, 1000.0, Direction::Down);
    const int third = steps(mover, now, down, 1000.0, Direction::Down);
    check(first >= 7 && first <= 12, "a held D-pad starts slowly");
    check(second > first && third > second && third <= 23, "and gets faster up to a limit");
    steps(mover, now, idle, 50.0, Direction::None);

    const int smooth = steps(mover, now, down, 2000.0, Direction::Down, 8.0);
    steps(mover, now, idle, 50.0, Direction::None);
    const int rough = steps(mover, now, down, 2000.0, Direction::Down, 33.0);
    check(std::abs(smooth - rough) <= 2, "the pace does not depend on the frame rate");
    now += 3000.0;
    check(steps(mover, now, down, 40.0, Direction::Down) <= 2, "a long pause gives no burst of steps");
    steps(mover, now, idle, 50.0, Direction::None);

    const int gentle = steps(mover, now, right_stick(0.0f, -0.45f), 2000.0, Direction::Down);
    steps(mover, now, idle, 50.0, Direction::None);
    const int full = steps(mover, now, right_stick(0.0f, -1.0f), 2000.0, Direction::Down);
    steps(mover, now, idle, 50.0, Direction::None);
    check(gentle >= 4 && full > gentle * 2, "the right stick moves faster the further it is pushed");
    check(full == steps(mover, now, left_stick(0.0f, -1.0f), 2000.0, Direction::Down),
        "the left stick moves the same way");
    steps(mover, now, idle, 50.0, Direction::None);

    check(steps(mover, now, right_stick(0.0f, 1.0f), 100.0, Direction::Up) == 1, "up");
    check(steps(mover, now, right_stick(0.0f, 0.3f), 100.0, Direction::Up) == 0, "the stick on its way back");
    check(steps(mover, now, right_stick(0.0f, -0.35f), 100.0, Direction::Down) == 0, "a stick springing past the middle is no step");
    check(steps(mover, now, right_stick(-1.0f, 0.1f), 100.0, Direction::Left) == 1, "left");
    steps(mover, now, idle, 50.0, Direction::None);
    check(steps(mover, now, right_stick(0.2f, 0.1f), 1000.0, Direction::None) == 0, "a drifting stick does not move");
    check(steps(mover, now, right_stick(0.5f, 0.2f), 500.0, Direction::None) == 0, "a small push sideways does nothing");
    check(steps(mover, now, right_stick(0.6f, -0.8f), 200.0, Direction::Down) == 1, "a slanted push moves down only");
    check(steps(mover, now, right_stick(0.8f, -0.7f), 20.0, Direction::Down) == 0, "and stays down when it slants more");
    steps(mover, now, idle, 50.0, Direction::None);

    steps(mover, now, down, 100.0, Direction::Down);
    mover.hold();
    check(!mover.moving() && steps(mover, now, down, 1000.0, Direction::Down) == 0, "a dropped direction waits for its release");
    steps(mover, now, idle, 50.0, Direction::None);
    check(steps(mover, now, down, 100.0, Direction::Down) == 1, "and works again afterwards");
}

// A page driven the way the menu does it (Controller::feed_imgui): a step is a D-pad press in one
// frame and its release in the next.
struct Page {
    std::function<void()> content;
    std::string focused;
    float scroll{};
    float scroll_max{};
    float jump{};  // The largest scroll change in one frame.
    bool visible{};
    Direction pending{Direction::None};
    bool key_down{};
    bool focus{true};
    bool enter{};     // Enter the page as the menu does.
    bool repeated{};

    void frame() {
        auto& io = ImGui::GetIO();
        ImGuiKey pressed = ImGuiKey_None;
        if (!key_down && pending != Direction::None) {
            const auto use = pad_navigation::step(pending, repeated);
            if (use == pad_navigation::Step::Send)
                pressed = pending == Direction::Up ? ImGuiKey_GamepadDpadUp : pending == Direction::Down ?
                    ImGuiKey_GamepadDpadDown : pending == Direction::Left ? ImGuiKey_GamepadDpadLeft : ImGuiKey_GamepadDpadRight;
            if (use != pad_navigation::Step::Wait) pending = Direction::None;
        }
        for (const auto key : {ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadDpadDown})
            io.AddKeyEvent(key, key == pressed);
        key_down = pressed != ImGuiKey_None;
        io.DisplaySize = ImVec2(800.0f, 600.0f);
        io.DeltaTime = 0.008f;
        ImGui::NewFrame();
        pad_navigation::glide();
        focused.clear();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(600.0f, 500.0f));
        ImGui::Begin("Window", nullptr, ImGuiWindowFlags_NoSavedSettings);
        if (std::exchange(focus, false)) ImGui::SetNextWindowFocus();
        ImGui::BeginChild("Page", ImVec2(0.0f, 400.0f), ImGuiChildFlags_Borders);
        if (std::exchange(enter, false)) pad_navigation::enter_window(true);
        content();
        jump = std::max(jump, std::abs(ImGui::GetScrollY() - scroll));
        scroll = ImGui::GetScrollY();
        scroll_max = ImGui::GetScrollMaxY();
        ImGui::EndChild();
        ImGui::End();
        ImGui::Render();
    }
    void note(const std::string& name) {
        if (!ImGui::IsItemFocused()) return;
        focused = name;
        visible = ImGui::IsItemVisible();
    }
    void frames(int count) {
        for (int i = 0; i < count; ++i) frame();
    }
    void press(Direction direction, int wait = 60) {
        pending = direction;
        frames(wait);
    }
};

void button(Page& page, const std::string& name) {
    ImGui::Button(name.c_str());
    page.note(name);
}

void glide_through_rows() {
    Page page;
    page.content = [&] {
        for (int i = 0; i < 100; ++i) button(page, "row " + std::to_string(i));
    };
    page.frames(3);
    page.press(Direction::Down);
    if (page.focused == "row 0") page.press(Direction::Down);  // The first press only shows the cursor.
    check(page.focused == "row 1" && page.scroll == 0.0f, "nothing scrolls while there is room below");
    page.jump = 0.0f;
    bool always_visible = true;
    for (int i = 0; i < 60; ++i) {
        page.press(Direction::Down, 6);  // 48 ms a step: the fastest pace.
        always_visible &= page.visible;
    }
    check(page.focused == "row 61", "every step moves by one row");
    check(always_visible, "the focused row stays in view at the fastest pace");
    check(page.scroll > 500.0f && page.jump < 10.0f, "the page glides instead of jumping");
    page.frames(60);
    check(!pad_navigation::gliding(), "the glide ends");
    const float rest = page.scroll;
    page.press(Direction::Up);
    check(page.scroll == rest && page.focused == "row 60", "turning around does not scroll before the margin");

    // The mouse wheel takes over.
    for (int i = 0; i < 12; ++i) page.press(Direction::Up, 6);
    ImGui::GetIO().AddMousePosEvent(100.0f, 100.0f);
    ImGui::GetIO().AddMouseWheelEvent(0.0f, -10.0f);
    page.frames(4);
    check(!pad_navigation::gliding(), "the mouse wheel ends the glide");
    const float wheel = page.scroll;
    page.frames(60);
    check(page.scroll == wheel && wheel > rest, "and the page stays where the wheel put it");
}

void glide_over_text() {
    Page page;
    int lines = 60;
    page.content = [&] {
        for (int i = 0; i < 4; ++i) ImGui::Text("heading %d", i);
        button(page, "first");
        for (int i = 0; i < lines; ++i) ImGui::Text("text %d", i);
        button(page, "second");
        button(page, "third");
        for (int i = 0; i < lines; ++i) ImGui::Text("more %d", i);
    };
    page.frames(3);
    for (int i = 0; i < 3 && page.focused != "first"; ++i) page.press(Direction::Up, 80);
    check(page.focused == "first" && page.scroll == 0.0f, "the heading above the first widget is in view");
    page.jump = 0.0f;
    page.press(Direction::Down, 4);
    check(page.focused == "second" && !page.visible, "a widget far away is focused at once");
    page.pending = Direction::Down;
    page.frames(3);
    check(page.focused == "second", "the next step waits until the page has caught up");
    page.frames(80);
    check(page.focused == "third" && page.visible, "and is not lost");
    check(page.jump < 200.0f, "even a long way is a glide");

    // Below the last widget the page still scrolls, and back up again.
    const float before = page.scroll;
    page.press(Direction::Down);
    check(page.focused == "third" && page.scroll > before, "the page scrolls on after its last widget");
    for (int i = 0; i < 40; ++i) page.press(Direction::Down, 8);
    page.frames(60);
    check(page.scroll == page.scroll_max, "down to its end");
    page.press(Direction::Down);
    page.press(Direction::Up);
    check(page.scroll < page.scroll_max && page.scroll > page.scroll_max - 100.0f, "Up scrolls back in steps");
    for (int i = 0; i < 60 && page.focused != "second"; ++i) page.press(Direction::Up, 20);
    page.frames(60);
    check(page.focused == "second" && page.visible, "and then moves through the widgets again");
}

// The spawn browser: a clipped list with its own scroll bar inside the page.
void glide_in_list() {
    Page page;
    page.content = [&] {
        for (int i = 0; i < 15; ++i) button(page, "above " + std::to_string(i));
        ImGui::BeginChild("List", ImVec2(0.0f, 200.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
        ImGuiListClipper clipper;
        clipper.Begin(200);
        while (clipper.Step())
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto name = "item " + std::to_string(i);
                ImGui::Selectable(name.c_str());
                page.note(name);
            }
        ImGui::EndChild();
        for (int i = 0; i < 15; ++i) button(page, "below " + std::to_string(i));
    };
    page.frames(3);
    for (int i = 0; i < 30 && page.focused != "above 0"; ++i) page.press(Direction::Up, 40);
    check(page.focused == "above 0", "back at the top");
    for (int i = 0; i < 15; ++i) page.press(Direction::Down, 6);
    check(page.focused == "item 0", "the list is entered from the page");
    bool always_visible = true;
    for (int i = 0; i < 199; ++i) {
        page.press(Direction::Down, 6);
        always_visible &= page.visible;
    }
    check(page.focused == "item 199" && always_visible, "every row of a clipped list is reached in view");
    page.press(Direction::Down);
    check(page.focused == "below 0" && page.visible, "and the list is left at its end");
}

// A step that neither moves nor scrolls is reported once, and not while it repeats.
void edges() {
    Page page;
    page.content = [&] {
        button(page, "first");
        for (int i = 0; i < 60; ++i) ImGui::Text("text %d", i);
    };
    page.frames(3);
    page.press(Direction::Down);
    check(page.focused == "first", "the only widget is focused");
    (void)pad_navigation::take_edge();
    page.press(Direction::Left);
    check(pad_navigation::take_edge() == Direction::Left, "nothing on the left: an edge");
    check(pad_navigation::take_edge() == Direction::None, "reported once");
    page.repeated = true;
    page.press(Direction::Left);
    check(pad_navigation::take_edge() == Direction::None, "a repeated step is not an edge");
    page.repeated = false;
    page.press(Direction::Down);
    check(pad_navigation::take_edge() == Direction::None && page.scroll > 0.0f, "nor is one that scrolls the page");
    page.press(Direction::Left);
    page.press(Direction::Up);
    page.press(Direction::Up);
    check(pad_navigation::take_edge() == Direction::Up && page.scroll == 0.0f, "Up at the top is");
}

// The log: a page with no widget, and a pane that stays at its end until it is scrolled away.
void scroll_without_widgets() {
    Page page;
    float scroll = 0.0f, end = 0.0f;
    page.content = [&] {
        ImGui::BeginChild("Log", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
        for (int i = 0; i < 100; ++i) ImGui::Text("line %d", i);
        scroll = ImGui::GetScrollY();
        end = ImGui::GetScrollMaxY();
        if (!pad_navigation::gliding() && scroll >= end - 8.0f) ImGui::SetScrollHereY(1.0f);
        ImGui::EndChild();
    };
    page.enter = true;
    page.frames(5);
    check(end > 0.0f && scroll == end, "the log starts at its end");
    (void)pad_navigation::take_edge();
    page.press(Direction::Up);
    check(scroll < end, "Up scrolls it");
    const float once = scroll;
    page.press(Direction::Up);
    check(scroll < once, "further with every step");
    for (int i = 0; i < 60; ++i) page.press(Direction::Down, 8);
    page.frames(60);
    check(scroll == end, "and Down goes back to the end");
    page.press(Direction::Left);
    check(pad_navigation::take_edge() == Direction::Left, "Left is an edge there too");
}

} // namespace

int main() {
    pace();

    IMGUI_CHECKVERSION();
    for (const auto test : {glide_through_rows, glide_over_text, glide_in_list, edges, scroll_without_widgets}) {
        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_HasGamepad;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        io.Fonts->AddFontDefault();
        test();
        ImGui::DestroyContext();
    }

    if (failures == 0) std::printf("pad navigation tests passed\n");
    return failures == 0 ? 0 : 1;
}
