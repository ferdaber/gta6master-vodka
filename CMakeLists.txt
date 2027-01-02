cmake_minimum_required(VERSION 3.24)
project(gta6master LANGUAGES C CXX)

include(CTest)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Use a Windows x64 toolchain.")
endif()

include(FetchContent)
set(imgui_archive "https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.92.6")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/imgui-v1.92.6.tar.gz")
    set(imgui_archive "${CMAKE_CURRENT_SOURCE_DIR}/imgui-v1.92.6.tar.gz")
endif()
FetchContent_Declare(imgui
    URL "${imgui_archive}"
    URL_HASH SHA256=5B17C01F69545BDE732B14936D89CE0F508ADB83E8B56FA82448371845172BC3
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
)
set(minhook_archive "https://codeload.github.com/TsudaKageyu/minhook/tar.gz/refs/tags/v1.3.4")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/minhook-v1.3.4.tar.gz")
    set(minhook_archive "${CMAKE_CURRENT_SOURCE_DIR}/minhook-v1.3.4.tar.gz")
endif()
FetchContent_Declare(minhook
    URL "${minhook_archive}"
    URL_HASH SHA256=1AEBEAE4CA898330C507860ACC2FCA2EB335FE446A3A2B8444C3BF8B2660A14E
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
)
FetchContent_MakeAvailable(imgui minhook)

set(lua_archive "https://www.lua.org/ftp/lua-5.4.8.tar.gz")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/lua-5.4.8.tar.gz")
    set(lua_archive "${CMAKE_CURRENT_SOURCE_DIR}/lua-5.4.8.tar.gz")
endif()
FetchContent_Declare(lua54
    URL "${lua_archive}"
    URL_HASH SHA256=4F18DDAE154E793E46EEAB727C59EF1C0C0C2B744E7B94219710D76F530629AE
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
)
FetchContent_GetProperties(lua54)
if(NOT lua54_POPULATED)
    if(POLICY CMP0169)
        cmake_policy(PUSH)
        cmake_policy(SET CMP0169 OLD)
    endif()
    FetchContent_Populate(lua54)
    if(POLICY CMP0169)
        cmake_policy(POP)
    endif()
endif()
set(lua54_source_dir "${lua54_SOURCE_DIR}/src")
set(lua54_sources
    lapi.c lcode.c lctype.c ldebug.c ldo.c ldump.c lfunc.c lgc.c llex.c lmem.c
    lobject.c lopcodes.c lparser.c lstate.c lstring.c ltable.c ltm.c lundump.c
    lvm.c lzio.c lauxlib.c lbaselib.c lmathlib.c lstrlib.c ltablib.c lutf8lib.c
)
list(TRANSFORM lua54_sources PREPEND "${lua54_source_dir}/")
add_library(lua54 STATIC ${lua54_sources})
target_include_directories(lua54 PUBLIC "${lua54_source_dir}")
set_target_properties(lua54 PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
set_property(TARGET lua54 PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET minhook PROPERTY MSVC_RUNTIME_LIBRARY "${CMAKE_MSVC_RUNTIME_LIBRARY}")
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
add_compile_options($<$<CXX_COMPILER_ID:MSVC>:/utf-8>)

add_library(gta6master_i18n STATIC src/i18n.cpp)

add_library(gta6master_module SHARED src/app.cpp src/native_invoker.cpp src/game_features.cpp src/logger.cpp src/lua_scripts.cpp
    src/process_memory.cpp src/saved_locations.cpp src/world_features.cpp src/trainer_features.cpp src/player_progress.cpp
    src/vehicle_spawn.cpp src/fitness_features.cpp src/cheat_features.cpp src/builtin_cheats.cpp src/ride_skip.cpp src/scooter_bros.cpp src/scooter_delivery.cpp src/watercraft.cpp src/bret_script.cpp src/bret_payment.cpp src/bret_pickup.cpp src/bret_lucia.cpp src/mission_save.cpp src/tool_unlocks.cpp src/pns_unlocks.cpp src/loadout_anywhere.cpp src/script_heap.cpp src/script_call.cpp src/script_code.cpp src/game_speed_hook.cpp src/fault_guard.cpp src/host_input.cpp src/pad_filter.cpp
    src/menu_search.cpp src/pad_navigation.cpp src/hotkeys.cpp
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp"
)
set_target_properties(gta6master_module PROPERTIES OUTPUT_NAME gta6master)
target_include_directories(gta6master_module PRIVATE "${imgui_SOURCE_DIR}")
# The ImGui item hooks drive the menu search (src/menu_search.cpp).
target_compile_definitions(gta6master_module PRIVATE IMGUI_ENABLE_TEST_ENGINE
    # The menu feeds ImGui its own merged pad (XInput plus the game's GameInput pad, src/app.cpp).
    IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)
target_link_libraries(gta6master_module PRIVATE d3d11 dxgi dwmapi advapi32 minhook lua54 gta6master_i18n)

add_library(gta6master_loader SHARED src/loader.cpp)
set_target_properties(gta6master_loader PROPERTIES OUTPUT_NAME gta6master-loader)
target_link_libraries(gta6master_loader PRIVATE advapi32)

if(BUILD_TESTING)
    target_compile_definitions(gta6master_module PRIVATE GTA6MASTER_TESTING=1)
    target_compile_definitions(gta6master_loader PRIVATE GTA6MASTER_TESTING=1)
endif()

if(BUILD_TESTING)
    add_executable(victory-gta6master-test-host WIN32 tests/host.cpp)
    add_executable(gta6master_native_context_test tests/native_context.cpp)
    target_include_directories(gta6master_native_context_test PRIVATE src)
    add_test(NAME native_call_context_limits COMMAND gta6master_native_context_test)
    add_executable(gta6master_game_speed_hook_test tests/game_speed_hook.cpp src/game_speed_hook.cpp)
    target_include_directories(gta6master_game_speed_hook_test PRIVATE src)
    add_test(NAME game_speed_hook_scales_only_game_timers COMMAND gta6master_game_speed_hook_test)
    add_executable(gta6master_fault_guard_test tests/fault_guard.cpp src/fault_guard.cpp)
    target_include_directories(gta6master_fault_guard_test PRIVATE src)
    add_test(NAME fault_guard_unwinds_before_returning_fault COMMAND gta6master_fault_guard_test)
    add_executable(gta6master_menu_search_test tests/menu_search.cpp src/menu_search.cpp src/pad_navigation.cpp
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp")
    target_include_directories(gta6master_menu_search_test PRIVATE src "${imgui_SOURCE_DIR}")
    target_compile_definitions(gta6master_menu_search_test PRIVATE IMGUI_ENABLE_TEST_ENGINE)
    add_test(NAME menu_search_indexes_and_finds_widgets COMMAND gta6master_menu_search_test)
    add_executable(gta6master_pad_navigation_test tests/pad_navigation.cpp src/pad_navigation.cpp
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp")
    target_include_directories(gta6master_pad_navigation_test PRIVATE src "${imgui_SOURCE_DIR}")
    add_test(NAME pad_navigation_paces_and_glides COMMAND gta6master_pad_navigation_test)
    add_executable(gta6master_carried_test tests/carried.cpp)
    target_include_directories(gta6master_carried_test PRIVATE src)
    add_test(NAME carried_latches_survive COMMAND gta6master_carried_test)
    add_executable(gta6master_build_select_test tests/build_select.cpp)
    target_include_directories(gta6master_build_select_test PRIVATE src)
    add_test(NAME build_select_logic COMMAND gta6master_build_select_test)
    add_executable(gta6master_build_list_test tests/build_list.cpp)
    target_include_directories(gta6master_build_list_test PRIVATE src)
    add_test(NAME build_list_logic COMMAND gta6master_build_list_test)
    add_executable(gta6master_hotkeys_test tests/hotkeys.cpp src/hotkeys.cpp)
    target_include_directories(gta6master_hotkeys_test PRIVATE src)
    add_test(NAME hotkeys_resolve_and_assign COMMAND gta6master_hotkeys_test)
    add_executable(gta6master_fitness_features_test tests/fitness_features.cpp)
    target_include_directories(gta6master_fitness_features_test PRIVATE src)
    add_test(NAME fitness_features_logic COMMAND gta6master_fitness_features_test)
    add_executable(gta6master_cheat_features_test tests/cheat_features.cpp)
    target_include_directories(gta6master_cheat_features_test PRIVATE src)
    add_test(NAME cheat_features_logic COMMAND gta6master_cheat_features_test)
    add_executable(gta6master_builtin_cheats_test tests/builtin_cheats.cpp)
    target_include_directories(gta6master_builtin_cheats_test PRIVATE src)
    add_test(NAME builtin_cheats_logic COMMAND gta6master_builtin_cheats_test)
    add_executable(gta6master_script_statics_test tests/script_statics.cpp)
    target_include_directories(gta6master_script_statics_test PRIVATE src)
    add_test(NAME script_statics_lookup COMMAND gta6master_script_statics_test)
    add_executable(gta6master_ride_skip_test tests/ride_skip.cpp)
    target_include_directories(gta6master_ride_skip_test PRIVATE src)
    add_test(NAME ride_skip_logic COMMAND gta6master_ride_skip_test)
    add_executable(gta6master_scan_backoff_test tests/scan_backoff.cpp)
    target_include_directories(gta6master_scan_backoff_test PRIVATE src)
    add_test(NAME scan_backoff_logic COMMAND gta6master_scan_backoff_test)
    add_executable(gta6master_scooter_bros_test tests/scooter_bros.cpp)
    target_include_directories(gta6master_scooter_bros_test PRIVATE src)
    add_test(NAME scooter_bros_logic COMMAND gta6master_scooter_bros_test)
    add_executable(gta6master_watercraft_test tests/watercraft.cpp)
    target_include_directories(gta6master_watercraft_test PRIVATE src)
    add_test(NAME watercraft_logic COMMAND gta6master_watercraft_test)
    add_executable(gta6master_scooter_delivery_test tests/scooter_delivery.cpp)
    target_include_directories(gta6master_scooter_delivery_test PRIVATE src)
    add_test(NAME scooter_delivery_logic COMMAND gta6master_scooter_delivery_test)
    add_executable(gta6master_bret_pickup_test tests/bret_pickup.cpp)
    target_include_directories(gta6master_bret_pickup_test PRIVATE src)
    add_test(NAME bret_pickup_logic COMMAND gta6master_bret_pickup_test)
    add_executable(gta6master_script_heap_test tests/script_heap.cpp src/script_heap.cpp src/process_memory.cpp src/fault_guard.cpp)
    target_include_directories(gta6master_script_heap_test PRIVATE src)
    add_test(NAME script_heap_search COMMAND gta6master_script_heap_test)
    add_executable(gta6master_bret_payment_test tests/bret_payment.cpp)
    target_include_directories(gta6master_bret_payment_test PRIVATE src)
    add_test(NAME bret_payment_logic COMMAND gta6master_bret_payment_test)
    add_executable(gta6master_bret_lucia_test tests/bret_lucia.cpp)
    target_include_directories(gta6master_bret_lucia_test PRIVATE src)
    add_test(NAME bret_lucia_logic COMMAND gta6master_bret_lucia_test)
    add_executable(gta6master_mission_save_test tests/mission_save.cpp)
    target_include_directories(gta6master_mission_save_test PRIVATE src)
    add_test(NAME mission_save_logic COMMAND gta6master_mission_save_test)
    add_executable(gta6master_cash_deposit_test tests/cash_deposit.cpp)
    target_include_directories(gta6master_cash_deposit_test PRIVATE src)
    add_test(NAME cash_deposit_logic COMMAND gta6master_cash_deposit_test)
    add_executable(gta6master_money_limits_test tests/money_limits.cpp)
    target_include_directories(gta6master_money_limits_test PRIVATE src)
    add_test(NAME money_limits_raise_and_restore COMMAND gta6master_money_limits_test)
    add_executable(gta6master_tool_unlocks_test tests/tool_unlocks.cpp)
    target_include_directories(gta6master_tool_unlocks_test PRIVATE src)
    add_test(NAME tool_unlocks_logic COMMAND gta6master_tool_unlocks_test)
    add_executable(gta6master_pns_unlocks_test tests/pns_unlocks.cpp)
    target_include_directories(gta6master_pns_unlocks_test PRIVATE src)
    add_test(NAME pns_unlocks_logic COMMAND gta6master_pns_unlocks_test)
    add_executable(gta6master_loadout_anywhere_test tests/loadout_anywhere.cpp)
    target_include_directories(gta6master_loadout_anywhere_test PRIVATE src)
    add_test(NAME loadout_anywhere_patch COMMAND gta6master_loadout_anywhere_test)
    add_executable(gta6master_script_call_test tests/script_call.cpp src/fault_guard.cpp)
    target_include_directories(gta6master_script_call_test PRIVATE src)
    add_test(NAME script_call_context_and_sequence COMMAND gta6master_script_call_test)
    add_executable(gta6master_saved_locations_test tests/saved_locations.cpp src/saved_locations.cpp)
    target_include_directories(gta6master_saved_locations_test PRIVATE src)
    add_test(NAME saved_locations_reorder COMMAND gta6master_saved_locations_test)
    add_executable(gta6master_teleport_landing_test tests/teleport_landing.cpp)
    target_include_directories(gta6master_teleport_landing_test PRIVATE src)
    add_test(NAME teleport_landing_logic COMMAND gta6master_teleport_landing_test)
    add_executable(gta6master_favorites_test tests/favorites.cpp)
    target_include_directories(gta6master_favorites_test PRIVATE src)
    add_test(NAME favorites_order_and_startup COMMAND gta6master_favorites_test)
    # Draws the real menu without the game (docs/ui-validation.md). preview.cpp includes app.cpp.
    if(MSVC)
    add_executable(gta6master_ui_preview tests/ui/preview.cpp tests/ui/search_hooks.cpp tests/ui/fake_runtime.cpp
        src/game_features.cpp src/logger.cpp src/lua_scripts.cpp src/process_memory.cpp src/saved_locations.cpp
        src/world_features.cpp src/trainer_features.cpp src/player_progress.cpp src/vehicle_spawn.cpp
        src/fitness_features.cpp src/cheat_features.cpp src/builtin_cheats.cpp src/ride_skip.cpp src/scooter_bros.cpp src/scooter_delivery.cpp src/watercraft.cpp src/bret_script.cpp src/bret_payment.cpp src/bret_pickup.cpp src/bret_lucia.cpp src/mission_save.cpp src/tool_unlocks.cpp src/pns_unlocks.cpp src/loadout_anywhere.cpp src/script_heap.cpp src/script_call.cpp src/script_code.cpp
        src/game_speed_hook.cpp src/fault_guard.cpp src/host_input.cpp src/hotkeys.cpp src/pad_filter.cpp src/pad_navigation.cpp
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp")
    target_include_directories(gta6master_ui_preview PRIVATE src "${imgui_SOURCE_DIR}")
    target_compile_definitions(gta6master_ui_preview PRIVATE IMGUI_ENABLE_TEST_ENGINE IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)
    target_link_libraries(gta6master_ui_preview PRIVATE d3d11 dxgi dwmapi windowscodecs ole32 minhook lua54
        gta6master_i18n)
    add_test(NAME ui_layout_has_no_new_issues COMMAND gta6master_ui_preview --check
        --known "${CMAKE_CURRENT_SOURCE_DIR}/tests/ui/known_issues.txt")
    set_tests_properties(ui_layout_has_no_new_issues PROPERTIES TIMEOUT 180)
    add_test(NAME controller_walks_the_menu COMMAND gta6master_ui_preview --pad-test)
    endif()
    add_test(NAME load_menu_and_unload
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/smoke.ps1"
            "$<TARGET_FILE:gta6master_loader>" "$<TARGET_FILE:gta6master_module>"
            "$<TARGET_FILE:victory-gta6master-test-host>")
    set_tests_properties(load_menu_and_unload PROPERTIES TIMEOUT 80)
    add_test(NAME loader_starts_and_reloads
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/loader_smoke.ps1"
            "$<TARGET_FILE:gta6master_loader>" "$<TARGET_FILE:gta6master_module>"
            "$<TARGET_FILE:victory-gta6master-test-host>")
    set_tests_properties(loader_starts_and_reloads PROPERTIES TIMEOUT 100)
endif()
