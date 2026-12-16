#pragma once

#include "i18n.hpp"

#include <string_view>

namespace lua_scripts {

bool initialize();
void shutdown();
// The Scripts tab: the manager and, when scripts registered tabs, a nested tab bar. `indexing`
// draws the manager only (search index). `select_manager` opens the manager sub-tab.
void draw_scripts_page(i18n::Language language, bool indexing, bool select_manager, float tab_padding_x);
void emit_event(std::string_view name);

} // namespace lua_scripts
