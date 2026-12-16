#pragma once

// Layout checks over one recorded frame. Issues are things a person would call broken and can fail
// the test; notes describe consistency and density and never fail anything.

#include "recorder.hpp"

#include "../../src/menu_search.hpp"
#include "../../src/ui_style.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ui_preview {

struct Finding {
    std::string rule;
    std::string section; // As drawn; preview.cpp turns labels into message keys.
    std::string subject;
    std::string detail;
    ImRect rect;
    bool note{};
};

inline std::string shown(const Item& item) { return std::string(menu_search::visible_label(item.label)); }

inline std::vector<Finding> check_layout(const std::vector<Item>& items, float scale, float viewport_height,
                                         float content_height) {
    std::vector<Finding> findings;
    const auto& style = ImGui::GetStyle();
    const float slack = 1.5f * scale;
    const float line = items.empty() ? 16.0f * scale : items.front().font_size;
    const float frame_height = line + style.FramePadding.y * 2.0f;
    const auto text_width = [line](const std::string& text) {
        const auto visible = menu_search::visible_label(text);
        return ImGui::GetFont()->CalcTextSizeA(line, FLT_MAX, 0.0f, visible.data(), visible.data() + visible.size()).x;
    };
    const auto report = [&](const char* rule, const Item& item, std::string detail, bool note = false) {
        findings.push_back({rule, item.section, item.lookup, std::move(detail), item.rect, note});
    };
    const auto pixels = [](float value) { return std::to_string(static_cast<int>(std::lround(value))) + " px"; };
    const auto in_window = [](const Item& item, std::string_view name) {
        return std::string_view(item.window->Name).find(name) != std::string_view::npos;
    };
    // Tab headers of nested bars live in a page; the sidebar rows are checked separately.
    const auto is_tab_header = [](ImGuiID id) {
        auto& context = *ImGui::GetCurrentContext();
        for (int b = 0; b < context.TabBars.GetMapSize(); ++b) {
            const auto* bar = context.TabBars.TryGetMapData(b);
            if (!bar) continue;
            for (const auto& tab : bar->Tabs)
                if (tab.ID == id) return true;
        }
        return false;
    };

    // Plain text draws a ## or ### id suffix instead of hiding it.
    for (const auto& item : items)
        if ((item.kind == Kind::Text ? item.label : item.drawn).find("##") != std::string::npos)
            report("raw-id", item, "the id after ## is visible on screen");

    for (const auto& item : items) {
        if (item.kind == Kind::Section) continue;
        // Content past the right edge of its window or table cell is cut off: pages do not scroll sideways.
        const bool sidebar_row = item.kind == Kind::Widget && in_window(item, "MenuSidebar");
        if (item.rect.Max.x > item.clip.Max.x + slack) {
            const bool tab_header = item.kind == Kind::Widget && is_tab_header(item.id);
            report(tab_header || sidebar_row ? "tab-off-screen" : "clipped", item,
                pixels(item.rect.Max.x - item.clip.Max.x) + " past the right edge", tab_header || sidebar_row);
        }
        // A sidebar row below the visible part needs scrolling to reach.
        if (sidebar_row && item.rect.Max.y > item.clip.Max.y + slack)
            report("tab-off-screen", item, pixels(item.rect.Max.y - item.clip.Max.y) + " below the sidebar's edge", true);
        // The status footer has a fixed height: anything it has to scroll is hard to read.
        if (item.kind == Kind::Text && in_window(item, "MenuStatus") && item.window->ScrollMax.y > 0.0f)
            findings.push_back({"footer-scrolls", "", "", "the status text is " + pixels(item.window->ScrollMax.y) +
                " too tall for the footer, so it gets a scrollbar", item.window->Rect(), false});
        if (item.kind != Kind::Widget) continue;
        const auto label = shown(item);
        const float label_width = text_width(label);
        if (!label.empty() && label_width > item.rect.GetWidth() + slack)
            report("label-cut-off", item, "label is " + pixels(label_width) + ", control is " + pixels(item.rect.GetWidth()));
        if (!item.preview.empty()) {
            const float room = item.frame.GetWidth() - frame_height - style.FramePadding.x;
            const float width = text_width(item.preview);
            if (width > room + slack)
                report("combo-text-cut-off", item, "\"" + item.preview + "\" needs " + pixels(width) + ", has " + pixels(room));
        }
        if ((item.flags & ImGuiItemFlags_Disabled) && !label.empty()) report("greyed-out", item, "disabled in this state", true);
    }

    // Table headers shorten themselves with "...", so compare what they wanted with what they got.
    auto& g = *ImGui::GetCurrentContext();
    for (int t = 0; t < g.Tables.GetMapSize(); ++t) {
        auto* table = g.Tables.TryGetMapData(t);
        if (!table || table->LastFrameActive != g.FrameCount) continue;
        for (int c = 0; c < table->ColumnsCount; ++c) {
            const auto& column = table->Columns[c];
            if (column.ContentMaxXHeadersIdeal <= column.WorkMaxX + slack) continue;
            const char* name = ImGui::TableGetColumnName(table, c);
            findings.push_back({"table-header-cut-off", "", name ? name : "",
                pixels(column.ContentMaxXHeadersIdeal - column.WorkMaxX) + " too narrow",
                ImRect(column.MinX, table->OuterRect.Min.y, column.MaxX,
                    table->OuterRect.Min.y + frame_height), false});
        }
    }

    // Overlaps, shared ids and rows that do not line up, between items of the same window.
    const auto ink = [&](const Item& item) {
        auto rect = item.rect;
        if (item.selectable)
            rect.Max.x = std::min(rect.Max.x, rect.Min.x + text_width(item.label));
        return rect;
    };
    // Horizontal parts an item draws: the control and the label on its right.
    const auto drawn = [&](const Item& item, const ImRect& rect) {
        std::vector<std::pair<float, float>> parts;
        const float label = text_width(item.label);
        if (item.kind == Kind::Widget && !item.selectable && label > 0.0f &&
            rect.Max.x - label > item.frame.Max.x) {
            parts.emplace_back(rect.Min.x, item.frame.Max.x);
            parts.emplace_back(rect.Max.x - label, rect.Max.x);
        } else parts.emplace_back(rect.Min.x, rect.Max.x);
        return parts;
    };
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& a = items[i];
        if (a.kind == Kind::Section || a.lookup.empty()) continue; // Unnamed: ImGui's own grips and arrows.
        for (std::size_t j = i + 1; j < items.size(); ++j) {
            const auto& b = items[j];
            if (b.kind == Kind::Section || b.lookup.empty() || a.window != b.window) continue;
            if (a.kind == Kind::Widget && b.kind == Kind::Widget && a.id == b.id && a.id != 0 &&
                !((a.flags | b.flags) & ImGuiItemFlags_AllowDuplicateId))
                report("duplicate-id", b, "same ImGui id as \"" + shown(a) + "\": one of them will not react");
            const auto p = ink(a), q = ink(b);
            float x = std::min(p.Max.x, q.Max.x) - std::max(p.Min.x, q.Min.x);
            const float y = std::min(p.Max.y, q.Max.y) - std::max(p.Min.y, q.Min.y);
            // A Set button sits between a control and its label: compare what is drawn, not the space between.
            if (x > 0.0f) {
                x = 0.0f;
                for (const auto& [a_min, a_max] : drawn(a, p))
                    for (const auto& [b_min, b_max] : drawn(b, q))
                        x = std::max(x, std::min(a_max, b_max) - std::max(a_min, b_min));
            }
            if (x > 2.0f * scale && y > 2.0f * scale)
                report("overlap", b, "covers \"" + shown(a) + "\" by " + pixels(x) + " x " + pixels(y));
            // Text beside a taller control should share its centre line (AlignTextToFramePadding).
            const auto& text = a.kind == Kind::Text ? a : b;
            const auto& control = a.kind == Kind::Text ? b : a;
            if (text.kind != Kind::Text || control.kind != Kind::Widget || control.selectable) continue;
            if (text.rect.GetHeight() > line * 1.4f || control.frame.GetHeight() < line * 1.3f) continue;
            const float gap = std::max(text.rect.Min.x - control.rect.Max.x, control.rect.Min.x - text.rect.Max.x);
            const float offset = text.rect.GetCenter().y - control.frame.GetCenter().y;
            if (gap >= 0.0f && gap < 40.0f * scale && std::fabs(offset) > 2.5f * scale &&
                std::fabs(offset) < control.frame.GetHeight() * 0.5f)
                report("text-off-centre", text, pixels(offset) + " off the centre of \"" + shown(control) + "\"");
        }
    }

    // Sections: a header with nothing below it, or the same header twice on one page.
    std::set<std::string> seen;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (items[i].kind != Kind::Section) continue;
        const bool last = i + 1 == items.size() || items[i + 1].tab != items[i].tab;
        if (last || items[i + 1].kind == Kind::Section) report("empty-section", items[i], "no controls under this header");
        if (!seen.insert(shown(items[i])).second)
            report("repeated-section", items[i], "this header already appears above");
    }

    // Spacing system (ui_style.hpp): a heading has 24 px above it, 4 px to its line and 12 px from the line
    // to the first item, the same on every page whatever that item is. Items in a table count from the
    // table's top edge, not from their cell padding.
    {
        const float thickness = std::max(1.0f, scale);
        const auto top_of = [](const Item& item) { return item.in_table ? item.table.Min.y : item.rect.Min.y; };
        const auto bottom_of = [](const Item& item) { return item.in_table ? item.table.Max.y : item.rect.Max.y; };
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& heading = items[i];
            if (heading.kind != Kind::Section) continue;
            const float expected_below = ui_style::kSpaceM * scale;
            const float line_bottom = heading.rect.Max.y + ui_style::kSpaceXS * scale + thickness;
            for (std::size_t j = i + 1; j < items.size(); ++j) {
                const auto& first = items[j];
                if (first.kind == Kind::Section || first.window != heading.window || first.tab != heading.tab) continue;
                const float gap = top_of(first) - line_bottom;
                if (std::fabs(gap - expected_below) > 2.0f * scale)
                    report("heading-gap", heading, "the first item is " + pixels(gap) + " below the heading line, not " +
                        pixels(expected_below));
                break;
            }
            // The space above, except at the top of a page.
            float previous_bottom = -FLT_MAX;
            for (std::size_t j = 0; j < i; ++j) {
                const auto& before = items[j];
                if (before.kind == Kind::Section || before.window != heading.window || before.tab != heading.tab) continue;
                if (bottom_of(before) <= heading.rect.Min.y + 1.0f) previous_bottom = std::max(previous_bottom, bottom_of(before));
            }
            if (previous_bottom > -FLT_MAX) {
                const float gap = heading.rect.Min.y - previous_bottom;
                if (std::fabs(gap - ui_style::kSpaceXL * scale) > 2.0f * scale)
                    report("heading-gap", heading, "the space above the heading is " + pixels(gap) + ", not " +
                        pixels(ui_style::kSpaceXL * scale));
            }
        }
    }

    // Content in a table cell keeps its distance from the table's outer edges, like cells inside it.
    for (const auto& item : items) {
        if (!item.in_table || item.kind == Kind::Section) continue;
        const float left = item.rect.Min.x - item.table.Min.x;
        const float right = item.table.Max.x - item.rect.Max.x;
        const float least = 6.0f * scale;
        if (left < least - slack && left > -FLT_MAX / 2)
            report("cell-padding", item, "starts " + pixels(left) + " from the table's left edge");
        else if (right < least - slack)
            report("cell-padding", item, "ends " + pixels(right) + " from the table's right edge");
    }

    // The first item of a row on a page starts on the content edge, or one frame in where a plain checkbox
    // lines up with the boxes of the options (the star's column). Anything else is a stray indent.
    for (const auto& item : items) {
        if (item.kind == Kind::Section || item.in_table || item.lookup.empty()) continue;
        if (!in_window(item, "MenuPages")) continue;
        bool starts_row = true;
        for (const auto& other : items) {
            if (&other == &item || other.kind == Kind::Section || other.window != item.window) continue;
            const float y = std::min(item.rect.Max.y, other.rect.Max.y) - std::max(item.rect.Min.y, other.rect.Min.y);
            if (y > 0.5f * std::min(item.rect.GetHeight(), other.rect.GetHeight()) &&
                other.rect.Min.x < item.rect.Min.x - slack) {
                starts_row = false;
                break;
            }
        }
        if (!starts_row) continue;
        const float offset = item.rect.Min.x - item.window->WorkRect.Min.x;
        // A selectable row spreads its highlight half an item spacing past the content edge.
        if (item.selectable && std::fabs(offset + style.ItemSpacing.x * 0.5f) <= slack) continue;
        if (std::fabs(offset) > slack && std::fabs(offset - frame_height) > slack)
            report("left-edge", item, "starts a row " + pixels(offset) + " from the content edge");
    }

    // Sliders, combos and inputs on one page usually want one width. A nested window has its own.
    std::map<ImGuiWindow*, std::map<int, std::pair<int, const Item*>>> widths;
    for (const auto& item : items) {
        const bool has_side_label = item.rect.GetWidth() > item.frame.GetWidth() + 2.0f;
        if (item.kind != Kind::Widget || item.tab < 0 || !has_side_label ||
            item.frame.GetWidth() < frame_height * 2.0f) continue;
        auto& [count, example] = widths[item.window][static_cast<int>(std::lround(item.frame.GetWidth()))];
        ++count;
        if (!example) example = &item;
    }
    for (const auto& [window, sizes] : widths) {
        if (sizes.size() < 2) continue;
        std::string detail;
        for (const auto& [width, entry] : sizes)
            detail += (detail.empty() ? "" : ", ") + std::to_string(entry.first) + " control(s) " + std::to_string(width) +
                " px wide (\"" + shown(*entry.second) + "\")";
        findings.push_back({"mixed-widths", "", "", detail, {}, true});
    }
    if (content_height > viewport_height * 2.0f) {
        char detail[64];
        std::snprintf(detail, sizeof(detail), "%.1f screens tall", content_height / viewport_height);
        findings.push_back({"long-page", "", "", detail, {}, true});
    }
    return findings;
}

} // namespace ui_preview
