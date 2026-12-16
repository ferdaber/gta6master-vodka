# Included through CMAKE_PROJECT_INCLUDE by toolchain.cmake. Defers to the end of the top-level
# CMakeLists.txt so the project's targets exist, and keeps MinGW-only tweaks out of it.
# CMAKE_PROJECT_INCLUDE also runs for try_compile checks and fetched dependencies' project()
# calls, so act only on this repository's top-level project.
if(NOT PROJECT_NAME STREQUAL "gta6master" OR NOT PROJECT_IS_TOP_LEVEL)
    return()
endif()
function(gta6master_mingw_fixups)
    # wWinMain/wmain entry points need -municode; the unit tests use a plain main().
    foreach(target gta6master_app gta6master_cli victory-gta6master-test-host)
        if(TARGET ${target})
            target_link_options(${target} PRIVATE -municode)
        endif()
    endforeach()
    # MSVC links these through #pragma comment(lib), which GCC ignores.
    target_link_libraries(gta6master_module PRIVATE d3dcompiler)
    # The loader expects gta6master.dll, not libgta6master.dll.
    set_target_properties(gta6master_module PROPERTIES PREFIX "")
    # Link the MinGW runtime statically. A fully -static link fails on mingw-w64 v14
    # (snprintf -> __ms_vsnprintf), so link libgcc/libstdc++ statically and pull in all of
    # winpthread (std::thread needs it). A libwinpthread-1.dll beside gta6master.dll does not
    # help: Windows looks for the injected DLL's dependencies in the game's folder, the system
    # folders and PATH, so LoadLibraryW fails. --exclude-libs keeps winpthread's symbols out of
    # the DLL's auto-exports.
    foreach(target gta6master_module gta6master_app gta6master_cli victory-gta6master-test-host
            gta6master_native_context_test gta6master_fault_guard_test)
        if(TARGET ${target})
            target_link_options(${target} PRIVATE -static-libgcc -static-libstdc++
                -Wl,--exclude-libs,libwinpthread.a)
            target_link_libraries(${target} PRIVATE
                -Wl,-Bstatic,--whole-archive -lwinpthread -Wl,--no-whole-archive,-Bdynamic)
        endif()
    endforeach()
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL gta6master_mingw_fixups)
