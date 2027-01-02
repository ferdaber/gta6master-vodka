#pragma once

#include <imgui.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

struct ImGuiContext;

// Global menu search. The menu draws every tab once into an invisible window while a capture is
// running; the ImGui item hooks (IMGUI_ENABLE_TEST_ENGINE) record each labelled widget, so new
// widgets become searchable without a hand-kept list. The same hooks scroll to and flash the
// widget a result points at.
namespace menu_search {

// Lower case, accents removed, white space collapsed. UTF-8 in and out.
[[nodiscard]] std::string normalize(std::string_view text);
// The normalized words of a query.
[[nodiscard]] std::vector<std::string> terms(std::string_view query);
// True when every term occurs in `normalized`, in any order. No terms match everything.
[[nodiscard]] bool matches(std::string_view normalized, const std::vector<std::string>& terms);
// The visible part of an ImGui label, without the "##id" suffix and outer spaces.
[[nodiscard]] std::string_view visible_label(std::string_view label);
// Moves `query` to the front of `recent` (most recent first), drops entries that normalize to
// the same text and keeps at most `limit`. Blank queries are ignored.
void remember(std::vector<std::string>& recent, std::string_view query, std::size_t limit = 8);

// Turns the item hooks on for this context.
void install(ImGuiContext* context);

struct Item {
    int tab{};
    std::string label;   // As drawn.
    std::string section; // Section header above the widget, or empty.
    std::string header;  // Collapsing header (menu_search::collapsing_header) it sits under, or empty.
};

// Call inside an ImGui window. Until end_capture(), every labelled widget drawn while a scope is
// set is recorded, including widgets outside the visible area. Collapsed headers stay closed.
// ImGui skips the contents of a window drawn with a style alpha of 0, so hide it off screen.
void begin_capture();
// The recorded widgets in drawing order. A label seen twice keeps its first tab.
[[nodiscard]] std::vector<Item> end_capture();
// The tab whose contents are being drawn, or -1 outside tab contents.
void set_scope(int tab);
// The section header drawn above the following widgets.
void set_section(std::string_view label);

// Until clear_alias(), the next widget is indexed and jumped to under `label` instead of the text it
// shows: a short "Set" button that stands for "Apply opacity". Wrap one widget call, clear right after.
void set_alias(std::string_view label);
void clear_alias();

// The next time `tab` draws a widget with this label (within a second), its window scrolls to
// it and the widget flashes.
// `header` is the collapsing header the widget sits under; it is opened so the widget is drawn.
// `focus` also puts the controller's focus on it.
void request_jump(int tab, std::string_view label, std::string_view header = {}, bool focus = false);
// ImGui::CollapsingHeader that is forced open while capturing (so its widgets are indexed, in the
// off-screen window only) and while a jump to one of its widgets is pending. Use it for every
// collapsing header or tree node that hides searchable widgets.
bool collapsing_header(const char* label);
// The tab of a jump still looking for its widget, or -1.
[[nodiscard]] int pending_jump_tab();

// Exists around a text field. ImGui reports text fields like sliders, but the controller has nothing to
// adjust in them: Left and Right move on.
class TextField {
public:
    TextField() noexcept;
    ~TextField();
    TextField(const TextField&) = delete;
    TextField& operator=(const TextField&) = delete;
};

// The search box: ImGui::InputTextWithHint that can also be emptied from outside. `clear` drops the
// text and the focus; ImGui alone would put back what was typed since the box got the focus.
bool search_input(const char* label, const char* hint, char* query, std::size_t size, bool clear,
    ImGuiInputTextFlags flags = 0, ImGuiInputTextCallback callback = nullptr, void* user_data = nullptr);

// True when the item with the keyboard or controller focus (drawn this frame or the last) is a
// slider or drag. The same hook lets D-pad Left and Right adjust a focused slider
// without pressing A first.
[[nodiscard]] bool focused_item_inputable();

} // namespace menu_search
