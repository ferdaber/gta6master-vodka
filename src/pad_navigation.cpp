#include "pad_navigation.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <utility>

#include <imgui.h>
#include <imgui_internal.h>

namespace pad_navigation {
namespace {

// Sticks: how far to push before the first step, and where a held stick counts as let go. Sideways
// needs a clearer push, because it changes the value of a focused slider.
constexpr float kEngageVertical = 0.40f;
constexpr float kEngageHorizontal = 0.55f;
constexpr float kRelease = 0.28f;
constexpr float kGentle = 0.35f;  // This push gives the slowest pace,
constexpr float kFull = 0.95f;    // and this one the fastest.
constexpr float kAxisLock = 1.5f; // The other axis takes over only when it is this much larger.

struct Pace {
    double delay_ms;  // Between the first and the second step, so a tap is one step.
    double gentle;    // Steps a second with a gentle push,
    double full;      // and with a full push or the D-pad.
    double start;     // The pace grows from this factor
    double end;       // to this one
    double grow_ms;   // in this time.
};
constexpr Pace kVertical{230.0, 4.0, 14.0, 0.65, 1.55, 1500.0};
constexpr Pace kHorizontal{320.0, 3.0, 9.0, 0.7, 2.0, 1800.0};

bool vertical(Direction direction) { return direction == Direction::Up || direction == Direction::Down; }

struct Push {
    Direction direction{Direction::None};
    double strength{};
};

Push read(const Pad& pad, Direction current) {
    const bool held[]{false, pad.left, pad.right, pad.up, pad.down};
    if (held[static_cast<int>(current)]) return {current, 1.0};
    for (const auto direction : {Direction::Up, Direction::Down, Direction::Left, Direction::Right})
        if (held[static_cast<int>(direction)]) return {direction, 1.0};

    const auto size = [](float x, float y) { return std::max(std::abs(x), std::abs(y)); };
    const bool right_stick = size(pad.right_x, pad.right_y) > size(pad.left_x, pad.left_y);
    const float x = right_stick ? pad.right_x : pad.left_x;
    const float y = right_stick ? pad.right_y : pad.left_y;
    const bool sideways = current == Direction::Left || current == Direction::Right
        ? std::abs(y) <= std::abs(x) * kAxisLock
        : std::abs(x) > std::abs(y) * kAxisLock;
    const float value = sideways ? x : y;
    const auto direction = sideways ? (value < 0.0f ? Direction::Left : Direction::Right)
                                    : (value < 0.0f ? Direction::Down : Direction::Up);
    const float threshold = direction == current ? kRelease : sideways ? kEngageHorizontal : kEngageVertical;
    if (std::abs(value) < threshold) return {};
    const double strength = std::clamp((std::abs(value) - kGentle) / (kFull - kGentle), 0.0f, 1.0f);
    return {direction, strength * strength};  // Squared: more of the way for the slow, exact moves.
}

// The page glide.
constexpr float kGlideSeconds = 0.06f;  // Time constant: 95% of the way after three of these.
constexpr float kMarginLines = 5.0f;    // Kept visible above and below the focused widget.
constexpr float kPageStepLines = 2.5f;  // One step where there is no widget left to move to.

struct State {
    ImGuiID id{};          // The focused widget the page glides to, or the last one before free text.
    bool following{};
    bool follow_request{};
    ImGuiID free_window{}; // The window scrolled on past its last widget, or 0.
    float free_target{};
    bool free_step{};      // A step has just moved free_target: it wins over a pane that stays at its end.
    bool moving{};
    bool repeated{};       // The step given to ImGui last is a repeat.
    Direction edge{Direction::None};
    ImGuiID asked_id{};    // The widget the last frame's move started from.
    ImGuiDir asked_direction{ImGuiDir_None};
} state;

ImGuiWindow* parent_scroller(const ImGuiWindow* window) {
    return (window->Flags & ImGuiWindowFlags_ChildWindow) ? window->ParentWindow : nullptr;
}

ImRect view(const ImGuiWindow* window) {
    ImRect rect = window->InnerRect;
    rect.Min.y = std::min(rect.Min.y + window->DecoInnerSizeY1, rect.Max.y);
    return rect;
}

bool has_focus(const ImGuiContext& g) {
    return g.NavWindow && g.NavId && g.NavLayer == ImGuiNavLayer_Main && !g.NavWindow->NavRectRel[0].IsInverted();
}

ImRect focused_rect(const ImGuiContext& g) {
    return ImGui::WindowRectRelToAbs(g.NavWindow, g.NavWindow->NavRectRel[0]);
}

Direction from_imgui(ImGuiDir direction) {
    switch (direction) {
    case ImGuiDir_Left: return Direction::Left;
    case ImGuiDir_Right: return Direction::Right;
    case ImGuiDir_Up: return Direction::Up;
    case ImGuiDir_Down: return Direction::Down;
    default: return Direction::None;
    }
}

bool focus_visible(const ImGuiContext& g) {
    const ImRect item = focused_rect(g);
    for (const auto* window = g.NavWindow; window; window = parent_scroller(window)) {
        const ImRect area = view(window);
        if (item.GetHeight() >= area.GetHeight() ? item.Max.y < area.Min.y || item.Min.y > area.Max.y
                                                 : item.Min.y < area.Min.y - 1.0f || item.Max.y > area.Max.y + 1.0f)
            return false;
    }
    return true;
}

// The scroll position that shows the widget with some rows around it, as near as possible.
float follow_target(const ImGuiContext& g, const ImGuiWindow* window, const ImRect& item) {
    const ImRect area = view(window);
    const float height = area.GetHeight();
    const float margin = std::max(0.0f, std::min({g.FontSize * kMarginLines, height * 0.25f,
        (height - item.GetHeight()) * 0.5f}));
    const float top = item.Min.y - area.Min.y + window->Scroll.y;
    const float bottom = item.Max.y - area.Min.y + window->Scroll.y;
    const float highest = top - margin;
    const float lowest = std::min(bottom + margin - height, highest);  // A widget taller than the view: its top.
    return std::clamp(std::round(std::clamp(window->Scroll.y, lowest, highest)), 0.0f, window->ScrollMax.y);
}

// ImGui rounds the scroll position, so every frame moves by whole pixels and by at least one.
float ease(float from, float to, float seconds) {
    const float distance = to - from;
    if (std::abs(distance) <= 1.0f) return to;
    const float part = distance * (1.0f - std::exp(-seconds / kGlideSeconds));
    return from + (std::abs(part) < 1.0f ? std::copysign(1.0f, distance) : std::round(part));
}

// Scrolls one step past the last widget: the innermost window that still can.
bool scroll_on(const ImGuiContext& g, bool down) {
    const float amount = std::round(g.FontSize * kPageStepLines) * (down ? 1.0f : -1.0f);
    const auto scroll = [&](const ImGuiWindow* window) {
        const float from = state.free_window == window->ID ? state.free_target : window->Scroll.y;
        const float target = std::clamp(from + amount, 0.0f, std::max(0.0f, window->ScrollMax.y));
        if (target == from) return false;
        state.id = g.NavId;
        state.following = false;
        state.free_window = window->ID;
        state.free_target = target;
        state.free_step = true;
        return true;
    };
    // A page without widgets, such as the log: the pane inside it that scrolls.
    if (!g.NavId)
        for (const auto* window : g.Windows)
            if (window->Active && parent_scroller(window) == g.NavWindow && scroll(window)) return true;
    // Back the way it came first: the window that was scrolled on.
    if (state.free_window)
        for (const auto* window = g.NavWindow; window; window = parent_scroller(window))
            if (window->ID == state.free_window && scroll(window)) return true;
    for (const auto* window = g.NavWindow; window; window = parent_scroller(window))
        if (scroll(window)) return true;
    return false;
}

void stop() {
    state.following = false;
    state.free_window = 0;
    state.moving = false;
}

} // namespace

Direction Mover::update(const Pad& pad, double now_ms) {
    const auto push = read(pad, direction_);
    const double elapsed = std::clamp(now_ms - last_, 0.0, 100.0);
    last_ = now_ms;
    if (waiting_) {
        if (push.direction != Direction::None) return Direction::None;
        waiting_ = false;
    }
    if (push.direction != direction_) {
        direction_ = push.direction;
        started_ = now_ms;
        repeating_ = false;
        phase_ = 0.0;
        return direction_;
    }
    if (direction_ == Direction::None) return Direction::None;
    const auto& pace = vertical(direction_) ? kVertical : kHorizontal;
    const double held = now_ms - started_ - pace.delay_ms;
    if (held < 0.0) return Direction::None;
    if (!repeating_) {
        repeating_ = true;
        return direction_;
    }
    const double growth = std::min(held / pace.grow_ms, 1.0);
    const double rate = std::lerp(pace.gentle, pace.full, push.strength) * std::lerp(pace.start, pace.end, growth);
    phase_ += elapsed * rate / 1000.0;
    if (phase_ < 1.0) return Direction::None;
    phase_ = std::min(phase_ - 1.0, 0.9);  // After a long frame: no burst of steps.
    return direction_;
}

void Mover::hold() noexcept {
    waiting_ = true;
    direction_ = Direction::None;
}

Step step(Direction direction, bool repeated) {
    const auto* context = ImGui::GetCurrentContext();
    if (!context || direction == Direction::None) return Step::Send;
    const auto& g = *context;
    state.repeated = repeated;
    if (g.ActiveId == 0 && g.NavWindow && g.NavWindow->DC.NavLayersActiveMask == 0) {
        if ((!vertical(direction) || !scroll_on(g, direction == Direction::Down)) && !repeated) state.edge = direction;
        return Step::Used;
    }
    // A slider being adjusted takes the steps itself.
    if (g.ActiveId != 0 || !has_focus(g) || g.NavId != state.id || focus_visible(g)) return Step::Send;
    if (state.following) return Step::Wait;
    if (!state.free_window) return Step::Send;
    if (vertical(direction)) {
        // Used at the end of the page too: with its widget out of view, ImGui would find nothing
        // from here and start again at the first widget.
        scroll_on(g, direction == Direction::Down);
        return Step::Used;
    }
    // Sideways while reading on: back to the focused widget.
    state.free_window = 0;
    state.following = true;
    return Step::Used;
}

void glide() {
    auto* context = ImGui::GetCurrentContext();
    if (!context) return;
    auto& g = *context;
    const auto asked_id = std::exchange(state.asked_id, ImGuiID{});
    const auto asked_direction = std::exchange(state.asked_direction, ImGuiDir_None);
    const bool requested = std::exchange(state.follow_request, false);
    const bool free_step = std::exchange(state.free_step, false);
    const bool empty_page = g.NavWindow && g.NavWindow->DC.NavLayersActiveMask == 0 && state.free_window;
    if (!(g.IO.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) || g.NavInputSource != ImGuiInputSource_Gamepad ||
        (!has_focus(g) && !empty_page)) {
        stop();
        return;
    }
    // NavUpdate has just applied the move asked in the last frame, and its scroll jump waits in
    // ScrollTarget for the window's Begin.
    const bool moved = requested || g.NavJustMovedToId != 0;
    const bool forwarded = (g.NavMoveFlags & ImGuiNavMoveFlags_Forwarded) != 0;  // A list wrapping around.
    if (moved) {
        state.id = g.NavId;
        state.following = true;
        state.free_window = 0;
    } else {
        bool scrolled_elsewhere = g.IO.MouseDown[0];
        for (const auto* window : g.Windows)
            scrolled_elsewhere |= !free_step && (window->ID == state.free_window || ImGui::IsWindowChildOf(g.NavWindow,
                const_cast<ImGuiWindow*>(window), false)) && window->ScrollTarget.y != FLT_MAX;
        if (g.NavId != state.id || scrolled_elsewhere) stop();
        if (asked_id && asked_id == g.NavId && !forwarded && !scrolled_elsewhere) {
            const auto direction = from_imgui(asked_direction);
            if ((!vertical(direction) || !scroll_on(g, direction == Direction::Down)) && !state.repeated)
                state.edge = direction;
        }
    }
    if (g.NavMoveSubmitted && !(g.NavMoveFlags & ImGuiNavMoveFlags_IsTabbing) && g.NavMoveDir != ImGuiDir_None) {
        state.asked_id = g.NavId;
        state.asked_direction = g.NavMoveDir;
    }

    state.moving = false;
    if (state.following) {
        ImRect item = focused_rect(g);
        for (auto* window = g.NavWindow; window; window = parent_scroller(window)) {
            if (window->ScrollMax.y <= 0.0f) continue;
            const float target = follow_target(g, window, item);
            const float next = ease(window->Scroll.y, target, g.IO.DeltaTime);
            if (next != window->Scroll.y || moved) ImGui::SetScrollY(window, next);
            state.moving |= next != window->Scroll.y;
            item.TranslateY(window->Scroll.y - target);  // Where the parent will find it.
        }
        state.following = state.moving;
    } else if (state.free_window) {
        for (auto* window : g.Windows) {
            if (window->ID != state.free_window) continue;
            state.free_target = std::min(state.free_target, std::max(0.0f, window->ScrollMax.y));
            const float next = ease(window->Scroll.y, state.free_target, g.IO.DeltaTime);
            state.moving = next != window->Scroll.y;
            if (state.moving) ImGui::SetScrollY(window, next);
        }
    }
}

Direction take_edge() noexcept { return std::exchange(state.edge, Direction::None); }

void step_used() noexcept { state.asked_id = 0; }

void follow_focus() { state.follow_request = true; }

void enter_window(bool at_top) {
    auto& g = *ImGui::GetCurrentContext();
    auto* window = ImGui::GetCurrentWindow();
    g.NavInputSource = ImGuiInputSource_Gamepad;
    ImGui::FocusWindow(window);
    ImGui::NavInitWindow(window, at_top);
    ImGui::SetNavCursorVisible(true);
    follow_focus();
}

void focus_last_item() {
    ImGui::GetCurrentContext()->NavInputSource = ImGuiInputSource_Gamepad;
    ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
    ImGui::SetNavCursorVisible(true);
    follow_focus();
}

namespace {

bool cancel_move(Direction direction) {
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    if (!ImGui::IsItemFocused() || !g.NavMoveSubmitted || (g.NavMoveFlags & ImGuiNavMoveFlags_IsTabbing) ||
        g.NavInputSource != ImGuiInputSource_Gamepad || from_imgui(g.NavMoveDir) != direction)
        return false;
    ImGui::NavMoveRequestCancel();
    return true;
}

} // namespace

bool take_move(Direction direction) {
    if (!cancel_move(direction)) return false;
    step_used();
    return true;
}

void block_move(Direction direction) { cancel_move(direction); }

bool gliding() noexcept { return state.moving; }

} // namespace pad_navigation
