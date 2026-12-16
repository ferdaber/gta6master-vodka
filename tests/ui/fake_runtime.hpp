#pragma once

namespace ui_preview {

// False shows the menu as it looks before the game has loaded.
void set_game_ready(bool ready) noexcept;
[[nodiscard]] bool game_ready() noexcept;

} // namespace ui_preview
