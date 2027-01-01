cmake_minimum_required(VERSION 3.24)
project(thirteen_sentinels_aegis_rim_pc VERSION 0.2.0 LANGUAGES C CXX)
set(TSR_PORT_VERSION "${PROJECT_VERSION}")

if (NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "Build with Clang: MSYS2 CLANG64 (tools\\build.ps1) on Windows, tools/build.sh on Linux.")
endif()
if (NOT WIN32 AND NOT (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$"))
    message(FATAL_ERROR "Supported targets: Windows x64 and Linux x86_64.")
endif()
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if (WIN32)
    set(CMAKE_C_EXTENSIONS OFF)
else()
    set(CMAKE_C_EXTENSIONS ON) # POSIX interfaces (sigjmp_buf, memfd_create) are hidden in strict ISO mode
endif()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()
# Repository paths in __FILE__ and std::source_location stay out of the binary; debug info keeps them.
add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-fmacro-prefix-map=${CMAKE_SOURCE_DIR}/=>")
if (NOT WIN32)
    # Non-PIE: the heap handed to the guest (thread handles, TLS) must stay below 1 TiB (loader.c).
    set(CMAKE_POSITION_INDEPENDENT_CODE OFF)
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-fno-pie>")
    add_link_options(-no-pie)
endif()

if (NOT PROJECT_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)")
    message(FATAL_ERROR "project VERSION must start with MAJOR.MINOR.PATCH")
endif()
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/generated/tsr_version.h CONTENT "#define TSR_VERSION_NUMBERS \
${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0\n#define TSR_FILE_VERSION_STRING \
\"${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}.0\"\n#define TSR_VERSION_STRING \"${PROJECT_VERSION}\"\n")

find_package(SDL3 CONFIG REQUIRED)
find_package(Freetype REQUIRED)
find_package(Threads REQUIRED)

# Keyboard bindings shared by the launcher, the runtime pad and the video core.
add_library(tsr_keys STATIC src/tsr_keys.c)
target_include_directories(tsr_keys PUBLIC src)
target_link_libraries(tsr_keys PUBLIC SDL3::SDL3)
target_compile_options(tsr_keys PRIVATE -Wall -Wextra -Werror)

# The stage the process is in, for the crash report: used by the launcher, the loader and the window thread.
add_library(tsr_startup_phase STATIC src/startup_phase.c)
target_include_directories(tsr_startup_phase PUBLIC src)
target_compile_options(tsr_startup_phase PRIVATE -Wall -Wextra -Werror)

# What the cheats are and what each is set to: used by the launcher, the in-game menu and the hooks.
add_library(tsr_cheats STATIC src/cheats.c)
target_include_directories(tsr_cheats PUBLIC src)
target_compile_options(tsr_cheats PRIVATE -Wall -Wextra -Werror)
if (NOT WIN32)
    target_link_libraries(tsr_cheats PUBLIC m)
endif()

# The launcher's and the in-game menus' text lookup.
add_library(tsr_ui_text STATIC launcher/localization/pt_br_ui_text.cpp launcher/localization/ui_text.cpp)
target_include_directories(tsr_ui_text PUBLIC launcher)
set_target_properties(tsr_ui_text PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_compile_options(tsr_ui_text PRIVATE -Wall -Wextra)

add_subdirectory(gpu)
add_subdirectory(launcher)

# ATRAC9 decoding for libSceAjm (third_party/LibAtrac9, fetched by tools\build.ps1).
set(TSR_ATRAC9_DIR ${CMAKE_SOURCE_DIR}/third_party/LibAtrac9/C/src)
if (NOT EXISTS ${TSR_ATRAC9_DIR}/libatrac9.h)
    message(FATAL_ERROR "LibAtrac9 is missing: run tools\\build.ps1, which fetches it (gpu\\deps.txt).")
endif()
file(GLOB TSR_ATRAC9_SOURCES CONFIGURE_DEPENDS ${TSR_ATRAC9_DIR}/*.c)
add_library(tsr_atrac9 STATIC ${TSR_ATRAC9_SOURCES})
target_include_directories(tsr_atrac9 PUBLIC ${TSR_ATRAC9_DIR})
target_compile_options(tsr_atrac9 PRIVATE -w)
target_link_libraries(tsr_atrac9 PUBLIC $<$<NOT:$<BOOL:${WIN32}>>:m>)
set_target_properties(tsr_atrac9 PROPERTIES C_EXTENSIONS ON)

set(TSR_RUNTIME_SOURCES
    src/runtime.c
    src/runtime_ajm.c
    src/runtime_audio.c
    src/runtime_content.c
    src/runtime_eventflag.c
    src/runtime_extra.c
    src/runtime_fiber.c
    src/runtime_file.c
    src/runtime_font.c
    src/runtime_kernel.c
    src/runtime_memory.c
    src/runtime_mutex.c
    src/runtime_pad.c
    src/runtime_redzone.c
    src/runtime_rtc.c
    src/runtime_rwlock.c
    src/runtime_savedata.c
    src/runtime_sema.c
    src/runtime_services.c
    src/runtime_session_log.c
    src/runtime_thread.c
    src/runtime_time.c
    src/runtime_tsr.c)
# The built-in system fonts are assembled into runtime_font.c (.incbin): rebuild it when a font changes.
set(TSR_NOTO_SANS ${CMAKE_SOURCE_DIR}/third_party/fonts/NotoSans-Regular.ttf)
set(TSR_NOTO_SANS_TC ${CMAKE_SOURCE_DIR}/third_party/fonts/NotoSansTC-Regular.otf)
set_source_files_properties(src/runtime_font.c PROPERTIES
    COMPILE_DEFINITIONS "TSR_NOTO_SANS_PATH=\"${TSR_NOTO_SANS}\";TSR_NOTO_SANS_TC_PATH=\"${TSR_NOTO_SANS_TC}\""
    OBJECT_DEPENDS "${TSR_NOTO_SANS};${TSR_NOTO_SANS_TC}")

if (WIN32)
    enable_language(RC)
    # Relink when the application icon, the manifest or the version changes.
    set_source_files_properties(src/13_sentinels_aegis_rim.rc PROPERTIES OBJECT_DEPENDS
        "${CMAKE_SOURCE_DIR}/packaging/icons/app-icon.ico;${CMAKE_SOURCE_DIR}/src/13_sentinels_aegis_rim.manifest;${CMAKE_BINARY_DIR}/generated/tsr_version.h")
    set(TSR_PLATFORM_SOURCES src/compat_win.c src/module_diagnostics.c src/module_history.c src/call_site.c src/runtime_log.c
        src/13_sentinels_aegis_rim.rc)
else()
    set(TSR_PLATFORM_SOURCES src/runtime_log_posix.c)
endif()

set(TSR_HOOK_SOURCES src/guest_hook.c src/code_signature.c src/code_shape.c src/skip_intro.c src/exit_game.c src/exit_game_assets.c
    src/exit_game_data.c src/capture_readback.c src/menu_buttons.c src/cheat_sites.c src/cheat_hooks.c src/host_memory.c src/wide_view.c
    src/title_art.c src/text_watch.c)
# The hook stubs save xmm0-7 only, and these sites lie inside functions that use the others.
set_source_files_properties(src/cheat_hooks.c src/text_watch.c PROPERTIES COMPILE_OPTIONS -mgeneral-regs-only)
# The Exit Game title labels are assembled into exit_game_data.c (.incbin): rebuild it when they change.
set(TSR_EXIT_GAME_LABELS ${CMAKE_SOURCE_DIR}/assets/exit_game/title-labels.bin)
set_source_files_properties(src/exit_game_data.c PROPERTIES
    COMPILE_DEFINITIONS "TSR_EXIT_GAME_LABELS_PATH=\"${TSR_EXIT_GAME_LABELS}\""
    OBJECT_DEPENDS "${TSR_EXIT_GAME_LABELS}")
# The same locators and validators for the launcher's read-only diagnosis of a build it does not know.
add_library(tsr_hooks STATIC ${TSR_HOOK_SOURCES} src/lzcnt_compat.c)
target_include_directories(tsr_hooks PRIVATE src)
target_link_libraries(tsr_hooks PUBLIC tsr_cheats)
target_compile_options(tsr_hooks PRIVATE -Wall -Wextra -Werror)
set(TSR_GAME_SOURCES src/loader.c src/isa_emulate.c src/isa_fault.c src/lzcnt_compat.c ${TSR_PLATFORM_SOURCES} ${TSR_RUNTIME_SOURCES}
    ${TSR_HOOK_SOURCES})
if (WIN32)
    # One program for the launcher and the game, Windows subsystem: no console window. The run log takes stdout and
    # stderr (src/runtime_log.c).
    add_executable(tsr_game WIN32 ${TSR_GAME_SOURCES})
else()
    add_executable(tsr_game ${TSR_GAME_SOURCES})
endif()
set_target_properties(tsr_game PROPERTIES OUTPUT_NAME "13_sentinels_aegis_rim")
target_include_directories(tsr_game PRIVATE src launcher gpu/shim ${CMAKE_BINARY_DIR}/generated)
target_compile_options(tsr_game PRIVATE $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra -Werror -fno-omit-frame-pointer>)
if (WIN32)
    # Windows 10 1903+ APIs (VirtualAlloc2, MapViewOfFile3).
    target_compile_definitions(tsr_game PRIVATE _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000007)
    # The PS4 user range (64 GiB - 1 TiB) must stay free of host allocations: no high-entropy ASLR.
    # The guest main thread runs on the process stack: 16 MiB, committed (guest code has no stack probes).
    target_link_options(tsr_game PRIVATE -Wl,--disable-high-entropy-va "SHELL:-Xlinker --stack -Xlinker 16777216,16777216")
    target_link_libraries(tsr_game PRIVATE tsr_launcher tsrgpu tsr_cheats tsr_atrac9 SDL3::SDL3 Freetype::Freetype onecore bcrypt ws2_32 -pthread)
    # A release folder holds the update helper next to the program (launcher/CMakeLists.txt).
    add_dependencies(tsr_game trg-updater)
else()
    # -rdynamic: fault reports name host symbols (dladdr).
    target_link_options(tsr_game PRIVATE -rdynamic)
    # The pinned FFmpeg (build/deps) is found relative to the executable, so no path of this machine is written into
    # it; the AppImage sets its own RPATH.
    list(GET FFMPEG_LIBRARY_DIRS 0 TSR_FFMPEG_LIBRARY_DIR)
    string(FIND "${TSR_FFMPEG_LIBRARY_DIR}/" "${CMAKE_SOURCE_DIR}/" TSR_FFMPEG_IN_TREE)
    if (TSR_FFMPEG_IN_TREE EQUAL 0)
        file(RELATIVE_PATH TSR_FFMPEG_RPATH "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${TSR_FFMPEG_LIBRARY_DIR}")
        set_target_properties(tsr_game PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "\$ORIGIN/${TSR_FFMPEG_RPATH}")
    endif()
    target_link_libraries(tsr_game PRIVATE tsr_launcher tsrgpu tsr_cheats tsr_atrac9 SDL3::SDL3 Freetype::Freetype Threads::Threads
        ${CMAKE_DL_LIBS} m)
endif()

# The launcher reads its images next to the executable; each copy depends on its source file, so an image-only change syncs.
set(TSR_LAUNCHER_ASSET_DIR "$<TARGET_FILE_DIR:tsr_game>/assets/launcher")
set(TSR_LAUNCHER_ASSET_COPIES)
foreach(asset header-art.png sponsor-heart.png)
    set(asset_source "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher/${asset}")
    set(asset_stamp "${CMAKE_CURRENT_BINARY_DIR}/launcher-assets/${asset}.stamp")
    add_custom_command(OUTPUT "${asset_stamp}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${TSR_LAUNCHER_ASSET_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${asset_source}" "${TSR_LAUNCHER_ASSET_DIR}/${asset}"
        COMMAND ${CMAKE_COMMAND} -E touch "${asset_stamp}"
        DEPENDS "${asset_source}"
        VERBATIM)
    list(APPEND TSR_LAUNCHER_ASSET_COPIES "${asset_stamp}")
endforeach()
add_custom_target(tsr_launcher_assets DEPENDS ${TSR_LAUNCHER_ASSET_COPIES})
add_dependencies(tsr_game tsr_launcher_assets)

# Focused headless tests (tools\test.ps1); none is part of the default build and none opens a window or starts the game.
function(tsr_add_test name)
    add_executable(${name} EXCLUDE_FROM_ALL ${ARGN})
    set_target_properties(${name} PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    target_include_directories(${name} PRIVATE src gpu/shim)
    target_compile_definitions(${name} PRIVATE TSR_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    target_compile_options(${name} PRIVATE -Wall -Wextra)
endfunction()

if (WIN32)
    tsr_add_test(tsr-memory-windows-tests tests/memory_windows_tests.c)
    target_compile_definitions(tsr-memory-windows-tests PRIVATE _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000007)
    target_link_libraries(tsr-memory-windows-tests PRIVATE onecore -pthread)
    target_link_options(tsr-memory-windows-tests PRIVATE -Wl,--disable-high-entropy-va)
    tsr_add_test(tsr-log-tests tests/log_tests.c src/runtime_log.c src/runtime_session_log.c)
    set(TSR_TEST_SYSTEM_LIBS bcrypt -pthread)
    set(TSR_TEST_COMPAT_SOURCES src/compat_win.c)
    # The game's manifest, for a test whose host paths are not ASCII.
    add_library(tsr_test_utf8_paths OBJECT EXCLUDE_FROM_ALL tests/utf8_paths.rc)
    target_include_directories(tsr_test_utf8_paths PRIVATE tests)
    set(TSR_TEST_UTF8_PATHS $<TARGET_OBJECTS:tsr_test_utf8_paths>)
else()
    set(TSR_TEST_SYSTEM_LIBS Threads::Threads ${CMAKE_DL_LIBS} m)
    set(TSR_TEST_COMPAT_SOURCES)
    set(TSR_TEST_UTF8_PATHS)
endif()
# Linux guest thread stacks come from the guest memory layer (below 1 TiB).
set(TSR_TEST_STACK_SOURCES $<$<NOT:$<BOOL:${WIN32}>>:src/runtime_memory.c>)
tsr_add_test(tsr-game-hook-tests tests/game_hook_tests.c ${TSR_HOOK_SOURCES})
target_link_libraries(tsr-game-hook-tests PRIVATE tsr_cheats)
# Which texts the game asks its tables for.
tsr_add_test(tsr-text-watch-tests tests/text_watch_scenarios.cpp tests/text_watch_tests.c ${TSR_HOOK_SOURCES})
target_link_libraries(tsr-text-watch-tests PRIVATE tsr_cheats tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
tsr_add_test(tsr-exit-game-tests tests/exit_game_tests.c tests/exit_game_catalog.cpp ${TSR_HOOK_SOURCES})
target_link_libraries(tsr-exit-game-tests PRIVATE tsr_cheats tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
tsr_add_test(tsr-isa-tests tests/isa_tests.c src/isa_emulate.c src/lzcnt_compat.c)
target_compile_options(tsr-isa-tests PRIVATE -Werror)
tsr_add_test(tsr-module-history-tests tests/module_history_tests.c src/module_history.c src/call_site.c src/startup_phase.c)
tsr_add_test(tsr-sdl-compat-tests tests/sdl_compat_tests.cpp)
tsr_add_test(tsr-window-tests tests/window_fit_tests.cpp)
tsr_add_test(tsr-frame-pacing-tests tests/frame_pacing_tests.cpp)
tsr_add_test(tsr-runtime-tests tests/runtime_tests.c src/runtime_mutex.c ${TSR_TEST_COMPAT_SOURCES} ${TSR_TEST_STACK_SOURCES})
target_link_libraries(tsr-runtime-tests PRIVATE ${TSR_TEST_SYSTEM_LIBS})
tsr_add_test(tsr-savedata-tests tests/savedata_tests.c tests/long_paths.cpp src/runtime_file.c ${TSR_TEST_COMPAT_SOURCES} ${TSR_TEST_UTF8_PATHS})
target_compile_definitions(tsr-savedata-tests PRIVATE TSR_SAVEDATA_TEST_ROOT="${CMAKE_BINARY_DIR}/savedata-tests")
target_link_libraries(tsr-savedata-tests PRIVATE ${TSR_TEST_SYSTEM_LIBS})
# What a failure or the end of the process leaves of a save's param.bin.
set(TSR_FAULTY_SAVEDATA "${CMAKE_BINARY_DIR}/savedata-param-defects/runtime_savedata.c")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/savedata-param-defects")
add_custom_command(OUTPUT "${TSR_FAULTY_SAVEDATA}"
    COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_SOURCE_DIR}/src/runtime_savedata.c -DNAME=src/runtime_savedata.c -DOUTPUT=${TSR_FAULTY_SAVEDATA}
        -DDEFECTS=${CMAKE_SOURCE_DIR}/tests/savedata_param -P ${CMAKE_SOURCE_DIR}/tests/ptbr_defects/inject.cmake
    DEPENDS src/runtime_savedata.c tests/ptbr_defects/inject.cmake tests/savedata_param/defects.cmake tests/savedata_param/defects.h VERBATIM)
set_source_files_properties("${TSR_FAULTY_SAVEDATA}" PROPERTIES HEADER_FILE_ONLY ON)
tsr_add_test(tsr-savedata-param-tests tests/savedata_param_tests.c "${TSR_FAULTY_SAVEDATA}" src/runtime_file.c ${TSR_TEST_COMPAT_SOURCES}
    ${TSR_TEST_UTF8_PATHS})
target_compile_definitions(tsr-savedata-param-tests PRIVATE TSR_SAVEDATA_TEST_ROOT="${CMAKE_BINARY_DIR}/savedata-param-tests"
    TSR_RUNTIME_SAVEDATA="${TSR_FAULTY_SAVEDATA}")
target_link_libraries(tsr-savedata-param-tests PRIVATE ${TSR_TEST_SYSTEM_LIBS})
# The game's file calls on files a mod's are laid over.
tsr_add_test(tsr-mod-files-tests tests/file_overlay_tests.c src/runtime_file.c ${TSR_TEST_COMPAT_SOURCES} ${TSR_TEST_UTF8_PATHS})
target_compile_definitions(tsr-mod-files-tests PRIVATE TSR_FILE_OVERLAY_TEST_ROOT="${CMAKE_BINARY_DIR}/file-overlay-tests")
target_link_libraries(tsr-mod-files-tests PRIVATE ${TSR_TEST_SYSTEM_LIBS})
# The same file layer over a host whose reads move the descriptor, with the threads' order chosen by the test.
tsr_add_test(tsr-descriptor-reads-tests tests/descriptor_reads_tests.c ${TSR_TEST_COMPAT_SOURCES} ${TSR_TEST_UTF8_PATHS})
target_compile_definitions(tsr-descriptor-reads-tests PRIVATE TSR_DESCRIPTOR_TEST_ROOT="${CMAKE_BINARY_DIR}/descriptor-reads-tests")
target_link_libraries(tsr-descriptor-reads-tests PRIVATE ${TSR_TEST_SYSTEM_LIBS})
# The Portuguese (Brazil) translation up to the game's own file calls, on made-up games; the same rules with defects put into
# copies of the port's sources; and the player's own files, which are only read.
tsr_add_test(tsr-ptbr-runtime-tests tests/ptbr_runtime_tests.cpp src/runtime_file.c ${TSR_TEST_COMPAT_SOURCES} ${TSR_TEST_UTF8_PATHS})
tsr_add_test(tsr-ptbr-real-tests tests/ptbr_real_tests.cpp tests/ptbr_real_files.cpp tests/text_packs.cpp src/runtime_file.c
    ${TSR_TEST_COMPAT_SOURCES} ${TSR_TEST_UTF8_PATHS})
tsr_add_test(tsr-ptbr-t01-tests tests/ptbr_real_tests.cpp tests/ptbr_real_files.cpp tests/text_packs.cpp src/runtime_file.c
    ${TSR_TEST_COMPAT_SOURCES} ${TSR_TEST_UTF8_PATHS})
target_compile_definitions(tsr-ptbr-t01-tests PRIVATE TSR_PTBR_FIRST_BATCH)
tsr_add_test(tsr-ptbr-storage-tests tests/ptbr_storage_tests.cpp tests/text_packs.cpp src/runtime_file.c ${TSR_TEST_COMPAT_SOURCES}
    ${TSR_TEST_UTF8_PATHS})
set(TSR_PTBR_INJECTED)
foreach(source launcher/localization/game_translation.cpp launcher/localization/font_choice.cpp launcher/localization/text_corpus.cpp launcher/localization/text_rules.cpp
        launcher/localization/latin_letters.cpp launcher/localization/picture_pack.cpp launcher/localization/text_requests.cpp launcher/localization/translation_log.cpp
        launcher/localization/translation_session.cpp launcher/localization/ui_text.cpp launcher/mods/generated_file.cpp launcher/mods/text_table.cpp launcher/mods/mod_game.cpp launcher/mods/mod_runtime.cpp src/runtime_file.c)
    set(injected "${CMAKE_BINARY_DIR}/ptbr-defects/${source}")
    get_filename_component(injected_folder "${injected}" DIRECTORY)
    file(MAKE_DIRECTORY "${injected_folder}")
    add_custom_command(OUTPUT "${injected}"
        COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_SOURCE_DIR}/${source} -DNAME=${source} -DOUTPUT=${injected}
            -P ${CMAKE_SOURCE_DIR}/tests/ptbr_defects/inject.cmake
        DEPENDS ${source} tests/ptbr_defects/inject.cmake tests/ptbr_defects/defects.cmake tests/ptbr_defects/defects.h VERBATIM)
    list(APPEND TSR_PTBR_INJECTED "${injected}")
endforeach()
tsr_add_test(tsr-ptbr-counterproofs tests/ptbr_counterproofs.cpp ${TSR_PTBR_INJECTED} ${TSR_TEST_COMPAT_SOURCES} ${TSR_TEST_UTF8_PATHS})
target_include_directories(tsr-ptbr-counterproofs PRIVATE tests launcher/localization launcher/mods)
# Looks into the program itself, so this one builds it; nothing starts it.
tsr_add_test(tsr-ptbr-product-tests tests/ptbr_product_tests.cpp ${TSR_TEST_UTF8_PATHS})
target_compile_definitions(tsr-ptbr-product-tests PRIVATE TSR_PROGRAM="$<TARGET_FILE:tsr_game>")
add_dependencies(tsr-ptbr-product-tests tsr_game)
foreach(test tsr-ptbr-runtime-tests tsr-ptbr-real-tests tsr-ptbr-t01-tests tsr-ptbr-storage-tests tsr-ptbr-counterproofs tsr-ptbr-product-tests)
    target_link_libraries(${test} PRIVATE tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
endforeach()
find_package(PNG REQUIRED)
find_package(fmt REQUIRED)
# F10's cheat panel through the program's own overlay; the counterproofs build copies of the menu sources with one defect each.
set(TSR_PARITY_MENUS)
foreach(source options_input options_menu cheat_panel)
    list(APPEND TSR_PARITY_MENUS gpu/shim/tsr_${source}.cpp)
endforeach()
set(TSR_PARITY_FAULTY)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/cheats-menu-defects")
foreach(source ${TSR_PARITY_MENUS})
    get_filename_component(file ${source} NAME)
    set(copy "${CMAKE_BINARY_DIR}/cheats-menu-defects/${file}")
    add_custom_command(OUTPUT "${copy}"
        COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_SOURCE_DIR}/${source} -DNAME=${source} -DOUTPUT=${copy}
            -DDEFECTS=${CMAKE_SOURCE_DIR}/tests/cheats_menu_parity -P ${CMAKE_SOURCE_DIR}/tests/ptbr_defects/inject.cmake
        DEPENDS ${source} tests/ptbr_defects/inject.cmake tests/cheats_menu_parity/defects.cmake
            tests/cheats_menu_parity/defects.h VERBATIM)
    list(APPEND TSR_PARITY_FAULTY "${copy}")
endforeach()
tsr_add_test(tsr-cheats-menu-parity-tests tests/cheats_menu_parity_tests.cpp ${TSR_PARITY_MENUS}
    gpu/shim/tsr_cheat_actions.cpp gpu/shim/tsr_settings.cpp)
tsr_add_test(tsr-cheats-menu-parity-counterproofs tests/cheats_menu_parity_counterproofs.cpp ${TSR_PARITY_FAULTY}
    gpu/shim/tsr_cheat_actions.cpp gpu/shim/tsr_settings.cpp)
foreach(test tsr-cheats-menu-parity-tests tsr-cheats-menu-parity-counterproofs)
    target_link_libraries(${test} PRIVATE tsr_overlay_headless tsr_launcher_core trg_launcher_headless ${TSR_TEST_SYSTEM_LIBS})
endforeach()
# The game's input around the menus, by the real menus and the real pad service; the counterproofs build copies with defects.
set(TSR_INPUT_RELEASE_SOURCES tests/input_release/bridge.cpp tests/menu_buttons_guest.c src/runtime_services.c gpu/shim/tsr_options_menu.cpp
    gpu/shim/tsr_cheat_panel.cpp gpu/shim/tsr_cheat_actions.cpp gpu/shim/tsr_settings.cpp ${TSR_HOOK_SOURCES} src/lzcnt_compat.c ${TSR_TEST_COMPAT_SOURCES})
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/input-release-defects")
set(TSR_INPUT_FAULTY)
foreach(source src/runtime_pad.c gpu/shim/tsr_options_input.cpp)
    get_filename_component(file ${source} NAME)
    set(copy "${CMAKE_BINARY_DIR}/input-release-defects/${file}")
    add_custom_command(OUTPUT "${copy}"
        COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_SOURCE_DIR}/${source} -DNAME=${source} -DOUTPUT=${copy}
            -DDEFECTS=${CMAKE_SOURCE_DIR}/tests/input_release -P ${CMAKE_SOURCE_DIR}/tests/ptbr_defects/inject.cmake
        DEPENDS ${source} tests/ptbr_defects/inject.cmake tests/input_release/defects.cmake tests/input_release/defects.h VERBATIM)
    list(APPEND TSR_INPUT_FAULTY "${copy}")
endforeach()
set_source_files_properties("${CMAKE_BINARY_DIR}/input-release-defects/runtime_pad.c" PROPERTIES HEADER_FILE_ONLY ON)
tsr_add_test(tsr-input-release-tests tests/input_release_tests.cpp gpu/shim/tsr_options_input.cpp ${TSR_INPUT_RELEASE_SOURCES})
tsr_add_test(tsr-input-release-counterproofs tests/input_release_counterproofs.cpp ${TSR_INPUT_FAULTY} ${TSR_INPUT_RELEASE_SOURCES})
target_compile_definitions(tsr-input-release-counterproofs PRIVATE TSR_RUNTIME_PAD="${CMAKE_BINARY_DIR}/input-release-defects/runtime_pad.c")
foreach(test tsr-input-release-tests tsr-input-release-counterproofs)
    target_link_libraries(${test} PRIVATE tsr_launcher_core trg_launcher_headless SDL3::SDL3 ${TSR_TEST_SYSTEM_LIBS} $<$<BOOL:${WIN32}>:ws2_32>)
endforeach()
tsr_add_test(tsr-save-image-tests tests/save_image_tests.c tests/png_bridge.cpp gpu/shim/tsr_png.cpp src/runtime_file.c
    ${TSR_TEST_COMPAT_SOURCES} ${TSR_TEST_UTF8_PATHS})
target_compile_definitions(tsr-save-image-tests PRIVATE TSR_SAVE_IMAGE_TEST_ROOT="${CMAKE_BINARY_DIR}/save-image-tests")
target_link_libraries(tsr-save-image-tests PRIVATE PNG::PNG ${TSR_TEST_SYSTEM_LIBS})
# The capture readback up to the renderer: tiler, request matching and hook, with the game's own detiler as the reader.
tsr_add_test(tsr-save-thumbnail-tests tests/save_thumbnail_tests.cpp ${TSR_HOOK_SOURCES} launcher/resolution.c
    gpu/shadps4/video_core/surface_capture.cpp gpu/shadps4/video_core/renderer_opengl/gl_detile.cpp
    gpu/shadps4/video_core/amdgpu/tiling.cpp gpu/shim/common/assert.cpp)
set_target_properties(tsr-save-thumbnail-tests PROPERTIES CXX_STANDARD 23)
target_include_directories(tsr-save-thumbnail-tests PRIVATE launcher gpu/shadps4)
target_compile_definitions(tsr-save-thumbnail-tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(tsr-save-thumbnail-tests PRIVATE tsr_cheats fmt::fmt magic_enum)
tsr_add_test(tsr-ajm-tests tests/ajm_tests.c tests/atrac9_samples.cpp)
target_link_libraries(tsr-ajm-tests PRIVATE tsr_atrac9 tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
tsr_add_test(tsr-graphics-tests tests/graphics_tests.cpp)
target_link_libraries(tsr-graphics-tests PRIVATE tsr_launcher_core)
# The first program of a release run: nothing else means anything without it.
tsr_add_test(tsr-release-smoke-tests tests/release_smoke_tests.cpp)
target_link_libraries(tsr-release-smoke-tests PRIVATE tsr_launcher_core)
tsr_add_test(tsr-build-parity-tests tests/build_parity_tests.cpp ${TSR_HOOK_SOURCES} src/lzcnt_compat.c src/isa_emulate.c)
target_link_libraries(tsr-build-parity-tests PRIVATE tsr_launcher_core)
# The game's own line breaking over the Portuguese texts.
tsr_add_test(tsr-text-layout-tests tests/text_layout_tests.cpp)
target_link_libraries(tsr-text-layout-tests PRIVATE tsr_launcher_core tsr_hooks ${TSR_TEST_SYSTEM_LIBS})
tsr_add_test(tsr-executable-identity-tests tests/executable_identity_tests.cpp ${TSR_HOOK_SOURCES} src/lzcnt_compat.c
    src/isa_emulate.c)
target_link_libraries(tsr-executable-identity-tests PRIVATE tsr_launcher_core)
# Japanese Menu Buttons from the setting to the accepted button and the icon the game picks.
tsr_add_test(tsr-menu-buttons-tests tests/menu_buttons_tests.cpp tests/menu_buttons_guest.c src/runtime_services.c
    ${TSR_HOOK_SOURCES} src/lzcnt_compat.c ${TSR_TEST_COMPAT_SOURCES})
target_link_libraries(tsr-menu-buttons-tests PRIVATE tsr_launcher_core SDL3::SDL3 ${TSR_TEST_SYSTEM_LIBS}
    $<$<BOOL:${WIN32}>:ws2_32>)
# The cheats from the settings file to what the hooks do in the game's own code.
tsr_add_test(tsr-cheats-tests tests/cheats_tests.cpp tests/cheat_guest.c)
target_link_libraries(tsr-cheats-tests PRIVATE tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
tsr_add_test(tsr-ultrawide-tests tests/ultrawide_tests.cpp tests/cheat_guest.c)
target_link_libraries(tsr-ultrawide-tests PRIVATE tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
tsr_add_test(tsr-ultrawide-hooks-tests tests/ultrawide_hooks_tests.cpp tests/cheat_guest.c)
target_link_libraries(tsr-ultrawide-hooks-tests PRIVATE tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
# The whole picture of the title, the scenes and the menus in every build, and its counterproofs.
tsr_add_test(tsr-ultrawide-scenes-tests tests/ultrawide_scenes_tests.cpp tests/cheat_guest.c src/isa_emulate.c)
target_include_directories(tsr-ultrawide-scenes-tests PRIVATE gpu/shadps4)
target_link_libraries(tsr-ultrawide-scenes-tests PRIVATE tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
tsr_add_test(tsr-ultrawide-scenes-counterproofs tests/ultrawide_scenes_counterproofs.cpp
    tests/cheats_window_ultrawide_defects/wide_view.c tests/cheat_guest.c)
target_link_libraries(tsr-ultrawide-scenes-counterproofs PRIVATE tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
# Exit Game on the title and battle files every build reads, and its counterproofs.
tsr_add_test(tsr-exit-game-editions-tests tests/exit_game_editions_tests.cpp tests/cheat_guest.c)
target_link_libraries(tsr-exit-game-editions-tests PRIVATE tsr_launcher_core tsr_hooks ${TSR_TEST_SYSTEM_LIBS})
# Skip Intro in the logo scene's own code of every build, up to the title behind it.
tsr_add_test(tsr-skip-intro-scene-tests tests/skip_intro_scene_tests.cpp tests/cheat_guest.c)
target_include_directories(tsr-skip-intro-scene-tests PRIVATE gpu/shadps4)
target_link_libraries(tsr-skip-intro-scene-tests PRIVATE tsr_launcher_core tsr_hooks ${TSR_TEST_SYSTEM_LIBS})
# The title screen of a wider picture: its layout continued, the frame drawn without a GPU, and the counterproofs.
# title_art_failing.c is the module once more, without memory.
tsr_add_test(tsr-ultrawide-title-tests tests/ultrawide_title_tests.cpp tests/title_art_failing.c tests/cheat_guest.c)
tsr_add_test(tsr-ultrawide-title-card-tests tests/ultrawide_title_card_tests.cpp tests/cheat_guest.c)
foreach(test title-tests title-card-tests)
    target_include_directories(tsr-ultrawide-${test} PRIVATE gpu/shadps4)
    target_link_libraries(tsr-ultrawide-${test} PRIVATE tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
endforeach()
tsr_add_test(tsr-ultrawide-title-counterproofs tests/ultrawide_title_counterproofs.cpp
    tests/cheats_window_ultrawide_defects/wide_view.c tests/cheat_guest.c)
target_include_directories(tsr-ultrawide-title-counterproofs PRIVATE gpu/shadps4)
target_link_libraries(tsr-ultrawide-title-counterproofs PRIVATE tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
# The three rows of the title menu in Brazilian Portuguese, measured on the title files of the nine builds.
tsr_add_test(tsr-ptbr-title-alignment-tests tests/ptbr_title_alignment_tests.cpp tests/cheat_guest.c)
target_include_directories(tsr-ptbr-title-alignment-tests PRIVATE gpu/shadps4)
target_link_libraries(tsr-ptbr-title-alignment-tests PRIVATE tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
# These layouts lie in the guest's memory, as the game's do.
foreach(test ultrawide-title-tests ultrawide-title-card-tests ultrawide-title-counterproofs ultrawide-scenes-tests
        ptbr-title-alignment-tests)
    target_sources(tsr-${test} PRIVATE src/runtime_memory.c tests/guest_card.c)
    if (WIN32)
        target_compile_definitions(tsr-${test} PRIVATE _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000007)
        target_link_libraries(tsr-${test} PRIVATE onecore)
        target_link_options(tsr-${test} PRIVATE -Wl,--disable-high-entropy-va)
    endif()
endforeach()
# The presenters' commands carried out without a graphics card.
tsr_add_test(tsr-ultrawide-renderers-tests tests/ultrawide_renderers_tests.cpp tests/cheat_guest.c src/isa_emulate.c)
set_target_properties(tsr-ultrawide-renderers-tests PROPERTIES CXX_STANDARD 23)
target_include_directories(tsr-ultrawide-renderers-tests PRIVATE gpu/shadps4)
target_link_libraries(tsr-ultrawide-renderers-tests PRIVATE tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
# The game's window with SDL's calls replaced, from its creation to the end of the process.
tsr_add_test(tsr-window-flow-tests tests/window_flow_tests.cpp gpu/shim/tsr_settings.cpp gpu/shim/common/assert.cpp)
set_target_properties(tsr-window-flow-tests PROPERTIES CXX_STANDARD 23)
target_include_directories(tsr-window-flow-tests PRIVATE gpu/shadps4)
target_compile_definitions(tsr-window-flow-tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(tsr-window-flow-tests PRIVATE tsr_launcher_core fmt::fmt ${TSR_TEST_SYSTEM_LIBS})
# How the game's window comes up, over a simulated desktop.
tsr_add_test(tsr-window-startup-tests tests/window_startup_tests.cpp)
target_link_libraries(tsr-window-startup-tests PRIVATE tsr_launcher_core)
tsr_add_test(tsr-ultrawide-presentation-tests tests/ultrawide_presentation_tests.cpp
    gpu/shadps4/video_core/surface_capture.cpp gpu/shadps4/video_core/renderer_opengl/gl_detile.cpp
    gpu/shadps4/video_core/amdgpu/tiling.cpp gpu/shim/common/assert.cpp)
set_target_properties(tsr-ultrawide-presentation-tests PROPERTIES CXX_STANDARD 23)
target_include_directories(tsr-ultrawide-presentation-tests PRIVATE gpu/shadps4)
target_compile_definitions(tsr-ultrawide-presentation-tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(tsr-ultrawide-presentation-tests PRIVATE tsr_launcher_core fmt::fmt magic_enum)
tsr_add_test(tsr-regional-edition-tests tests/regional_edition_tests.cpp)
target_link_libraries(tsr-regional-edition-tests PRIVATE tsr_launcher_core)
# The matrix of every feature in every supported build, from the tables to the real boot images, and its counterproofs.
tsr_add_test(tsr-feature-parity-tests tests/feature_parity_tests.cpp tests/cheat_guest.c)
target_link_libraries(tsr-feature-parity-tests PRIVATE tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
# The "Full log" line of the run scripts, over a stand-in loader with the runtime's log code.
tsr_add_test(tsr-run-log-tests tests/run_log_tests.cpp src/runtime_session_log.c
    $<IF:$<BOOL:${WIN32}>,src/runtime_log.c,src/runtime_log_posix.c> ${TSR_TEST_UTF8_PATHS})
target_link_libraries(tsr-run-log-tests PRIVATE tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS})
# Windows and Linux offer the same features: the shared feature contract of the nine builds and the platform matrix.
tsr_add_test(tsr-platform-parity-tests tests/platform_parity_tests.cpp ${TSR_HOOK_SOURCES} src/lzcnt_compat.c src/isa_emulate.c
    launcher/update_config.cpp launcher/updater/update_platform.cpp launcher/updater/update_paths.cpp
    launcher/updater/sha256.cpp launcher/updater/version.cpp)
target_include_directories(tsr-platform-parity-tests PRIVATE launcher ${CMAKE_BINARY_DIR}/generated)
target_compile_definitions(tsr-platform-parity-tests PRIVATE TSR_PORT_VERSION="${PROJECT_VERSION}"
    TSR_PLATFORM="$<IF:$<BOOL:${WIN32}>,windows,linux>")
target_link_libraries(tsr-platform-parity-tests PRIVATE tsr_launcher_core $<$<BOOL:${WIN32}>:shell32>)
tsr_add_test(tsr-command-snapshot-tests tests/command_snapshot_tests.cpp)
target_include_directories(tsr-command-snapshot-tests PRIVATE gpu/shadps4)
target_link_libraries(tsr-command-snapshot-tests PRIVATE Threads::Threads)
tsr_add_test(tsr-renderer-selection-tests tests/renderer_selection_tests.cpp)
set_target_properties(tsr-renderer-selection-tests PROPERTIES CXX_STANDARD 23)
target_include_directories(tsr-renderer-selection-tests PRIVATE gpu/shadps4)
# The OpenGL fast paths against real page faults and recording entry points; no context.
tsr_add_test(tsr-opengl-perf-tests tests/opengl_perf_tests.cpp)
set_target_properties(tsr-opengl-perf-tests PROPERTIES CXX_STANDARD 23)
target_include_directories(tsr-opengl-perf-tests PRIVATE gpu/shadps4)
target_link_libraries(tsr-opengl-perf-tests PRIVATE SDL3::SDL3 Threads::Threads)
# The detiler and the emitted GLSL through glslangValidator; links the video core, no context.
tsr_add_test(tsr-opengl-backend-tests tests/opengl_backend_tests.cpp)
set_target_properties(tsr-opengl-backend-tests PROPERTIES CXX_STANDARD 23)
target_include_directories(tsr-opengl-backend-tests PRIVATE gpu/shadps4 tests ${CMAKE_BINARY_DIR}/gpu/include
    gpu/third_party/gcn/include gpu/third_party/half/include gpu/third_party/xbyak)
target_compile_definitions(tsr-opengl-backend-tests PRIVATE TSR_GLSLANG="${GLSLANG_COMPILER}")
target_link_libraries(tsr-opengl-backend-tests PRIVATE tsrgpu $<$<BOOL:${WIN32}>:onecore>)
# The renderer from the command processor down over simulated drivers; no loader. The second program is the same tests with
# one chosen defect in the descriptor checks, for the counterproofs of the first.
foreach(part defects tests)
    set(test tsr-bugreports02-${part})
    tsr_add_test(${test} tests/bugreports02_${part}.cpp tests/bugreports02_saves.c src/runtime_file.c ${TSR_TEST_COMPAT_SOURCES})
    set_target_properties(${test} PROPERTIES CXX_STANDARD 23)
    target_include_directories(${test} PRIVATE launcher gpu/shadps4 ${CMAKE_BINARY_DIR}/gpu/include
        gpu/third_party/gcn/include gpu/third_party/half/include gpu/third_party/xbyak)
    target_compile_definitions(${test} PRIVATE TSR_GLSLANG="${GLSLANG_COMPILER}")
    target_link_libraries(${test} PRIVATE tsrgpu tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS} $<$<BOOL:${WIN32}>:onecore>)
    if (WIN32)
        # The simulated guest memory has a fixed address, as the game's.
        target_link_options(${test} PRIVATE -Wl,--disable-high-entropy-va)
    endif()
endforeach()
add_dependencies(tsr-bugreports02-tests tsr-bugreports02-defects)
# Game code with real #UD exceptions as on a processor without MOVBE and BMI1. The last program is the same checks with the
# port's sources rebuilt around one chosen defect.
find_package(Zydis REQUIRED)
set(TSR_BUGREPORTS05_SOURCES isa_emulate.c isa_fault.c lzcnt_compat.c runtime_redzone.c)
tsr_add_test(tsr-bugreports05-tests tests/bugreports05_tests.cpp tests/bugreports05_guest.c)
tsr_add_test(tsr-bugreports05-build-tests tests/bugreports05_build_tests.cpp tests/bugreports05_guest.c)
tsr_add_test(tsr-bugreports05-counterproofs tests/bugreports05_counterproofs.cpp tests/bugreports05_guest.c)
foreach(source ${TSR_BUGREPORTS05_SOURCES})
    target_sources(tsr-bugreports05-tests PRIVATE src/${source})
    target_sources(tsr-bugreports05-build-tests PRIVATE src/${source})
    target_sources(tsr-bugreports05-counterproofs PRIVATE tests/bugreports05_defects/${source})
endforeach()
foreach(test tsr-bugreports05-tests tsr-bugreports05-build-tests tsr-bugreports05-counterproofs)
    target_compile_options(${test} PRIVATE -Werror)
    target_link_libraries(${test} PRIVATE tsr_launcher_core Zydis::Zydis ${TSR_TEST_SYSTEM_LIBS})
endforeach()
# Loops of guest shaders as GLSL, run by an interpreter and judged by the offline compilers, and the OpenGL renderer over a
# simulated ANGLE that forgets failures; no context.
foreach(part shader-tests draw-tests counterproofs corpus-tests review-tests review-counterproofs)
    set(test tsr-bugreports06-${part})
    string(REPLACE "-" "_" source ${part})
    tsr_add_test(${test} tests/bugreports06_${source}.cpp)
    set_target_properties(${test} PROPERTIES CXX_STANDARD 23)
    target_include_directories(${test} PRIVATE launcher gpu/shadps4 ${CMAKE_BINARY_DIR}/gpu/include
        gpu/third_party/gcn/include gpu/third_party/half/include gpu/third_party/xbyak
        gpu/third_party/sirit/externals/SPIRV-Headers/include)
    target_compile_definitions(${test} PRIVATE TSR_GLSLANG="${GLSLANG_COMPILER}")
    target_link_libraries(${test} PRIVATE tsrgpu tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS} $<$<BOOL:${WIN32}>:onecore>)
    if (WIN32)
        target_link_options(${test} PRIVATE -Wl,--disable-high-entropy-va)
    endif()
endforeach()
foreach(part draw-tests counterproofs review-tests review-counterproofs)
    target_sources(tsr-bugreports06-${part} PRIVATE tests/bugreports02_saves.c src/runtime_file.c ${TSR_TEST_COMPAT_SOURCES})
endforeach()
# The recompiler without its two corrections of report 13S-MQVR5U, for the comparison of the nine builds' shaders.
set(TSR_BUGREPORTS06_BEFORE ${CMAKE_BINARY_DIR}/bugreports06_before)
foreach(source frontend/structured_control_flow ir/passes/phi_simplification_pass recompiler)
    set(file ${CMAKE_SOURCE_DIR}/gpu/shadps4/shader_recompiler/${source}.cpp)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${file})
    file(READ ${file} text)
    string(REPLACE "forward_node->type != StatementType::Break" "true" text "${text}")
    string(REPLACE " || op == IR::Opcode::GetUserData" "" text "${text}")
    get_filename_component(name ${source} NAME)
    file(CONFIGURE OUTPUT ${TSR_BUGREPORTS06_BEFORE}/before_${name}.cpp CONTENT "${text}" @ONLY)
endforeach()
target_sources(tsr-bugreports06-corpus-tests PRIVATE tests/bugreports06_before.cpp)
target_include_directories(tsr-bugreports06-corpus-tests PRIVATE ${TSR_BUGREPORTS06_BEFORE})
# The program's own video decoder, without a graphics card.
tsr_add_test(tsr-videodec2-tests tests/videodec2_tests.cpp)
set_target_properties(tsr-videodec2-tests PROPERTIES CXX_STANDARD 23)
target_include_directories(tsr-videodec2-tests PRIVATE gpu/shim gpu/shadps4)
target_link_libraries(tsr-videodec2-tests PRIVATE tsrgpu tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS} $<$<BOOL:${WIN32}>:onecore>)
# The renderer's pipeline cache over a simulated Vulkan driver, and the bug report's scrubber; links the video core, no loader.
tsr_add_test(tsr-bugreports01-tests tests/bugreports01_tests.cpp tests/bugreports01_refusals.cpp)
set_target_properties(tsr-bugreports01-tests PROPERTIES CXX_STANDARD 23)
target_include_directories(tsr-bugreports01-tests PRIVATE gpu/shadps4 ${CMAKE_BINARY_DIR}/gpu/include
    gpu/third_party/gcn/include gpu/third_party/half/include gpu/third_party/xbyak)
target_link_libraries(tsr-bugreports01-tests PRIVATE tsrgpu tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS}
    $<$<BOOL:${WIN32}>:onecore>)
# The launcher without Vulkan: the detection over a simulated driver and in processes of its own, and what PLAY does.
# The linked program is its counterproof, one that needs the loader to start.
tsr_add_test(tsr-launcher-no-vulkan-tests tests/launcher_no_vulkan_tests.cpp)
set_target_properties(tsr-launcher-no-vulkan-tests PROPERTIES CXX_STANDARD 23)
target_include_directories(tsr-launcher-no-vulkan-tests PRIVATE launcher gpu/shadps4 tests ${CMAKE_BINARY_DIR}/gpu/include
    gpu/third_party/gcn/include gpu/third_party/half/include gpu/third_party/xbyak)
target_link_libraries(tsr-launcher-no-vulkan-tests PRIVATE tsrgpu tsr_launcher_core ${TSR_TEST_SYSTEM_LIBS}
    $<$<BOOL:${WIN32}>:onecore>)
find_package(Vulkan REQUIRED)
tsr_add_test(tsr-launcher-no-vulkan-linked tests/launcher_no_vulkan_linked.c)
target_link_libraries(tsr-launcher-no-vulkan-linked PRIVATE Vulkan::Vulkan)
target_compile_definitions(tsr-launcher-no-vulkan-tests PRIVATE
    TSR_VULKAN_LINKED="$<TARGET_FILE:tsr-launcher-no-vulkan-linked>")
add_dependencies(tsr-launcher-no-vulkan-tests tsr-launcher-no-vulkan-linked)

# Stand-ins for the system's Vulkan, loaded by name through the product's dynamic loading, and a program that needs the
# loader only through a library. Only tests build them.
add_library(tsr-launcher-no-vulkan-fake-driver SHARED EXCLUDE_FROM_ALL tests/vulkan_fake_library.cpp)
set_target_properties(tsr-launcher-no-vulkan-fake-driver PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
target_include_directories(tsr-launcher-no-vulkan-fake-driver PRIVATE gpu/shadps4 tests)
target_link_libraries(tsr-launcher-no-vulkan-fake-driver PRIVATE Vulkan::Headers)
target_compile_options(tsr-launcher-no-vulkan-fake-driver PRIVATE -Wall -Wextra)
add_library(tsr-launcher-no-vulkan-empty-driver SHARED EXCLUDE_FROM_ALL tests/vulkan_empty_library.c)
set_target_properties(tsr-launcher-no-vulkan-fake-driver tsr-launcher-no-vulkan-empty-driver PROPERTIES PREFIX "")
add_library(tsr-launcher-no-vulkan-dependency SHARED EXCLUDE_FROM_ALL tests/launcher_no_vulkan_linked.c)
target_compile_definitions(tsr-launcher-no-vulkan-dependency PRIVATE main=tsr_vulkan_dependency)
target_link_libraries(tsr-launcher-no-vulkan-dependency PRIVATE Vulkan::Vulkan)
if (NOT WIN32)
    # The programs have fixed addresses, a shared library cannot.
    foreach(library fake-driver empty-driver dependency)
        target_compile_options(tsr-launcher-no-vulkan-${library} PRIVATE -fPIC)
        set_property(TARGET tsr-launcher-no-vulkan-${library} PROPERTY LINK_OPTIONS "")
    endforeach()
endif()
tsr_add_test(tsr-launcher-no-vulkan-transitive tests/launcher_no_vulkan_transitive.c)
target_link_libraries(tsr-launcher-no-vulkan-transitive PRIVATE tsr-launcher-no-vulkan-dependency)

# The real launcher, window host and loader.c on SDL's dummy video driver. The counterproofs compile launcher.cpp and
# host.cpp again around chosen defects; the loader test sends loader.c's launcher, detection and GPU calls to the test.
add_library(tsr-launcher-no-vulkan-defective OBJECT EXCLUDE_FROM_ALL launcher/launcher.cpp launcher/host.cpp)
set_target_properties(tsr-launcher-no-vulkan-defective PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_include_directories(tsr-launcher-no-vulkan-defective PRIVATE tests gpu/shim)
target_compile_definitions(tsr-launcher-no-vulkan-defective PRIVATE TSR_DEFECTIVE_COPY TSR_PORT_VERSION="${PROJECT_VERSION}")
target_compile_options(tsr-launcher-no-vulkan-defective PRIVATE -Wall -Wextra
    "SHELL:-include \"${CMAKE_SOURCE_DIR}/tests/launcher_no_vulkan_defects.h\"")
target_link_libraries(tsr-launcher-no-vulkan-defective PRIVATE tsr_launcher)
add_library(tsr-launcher-no-vulkan-loader-code OBJECT EXCLUDE_FROM_ALL src/loader.c)
target_compile_definitions(tsr-launcher-no-vulkan-loader-code PRIVATE main=tsr_loader_main
    tsr_gpu_probe_child=tsr_test_probe_child tsr_launcher_run=tsr_test_launcher_run tsrgpu_init=tsr_test_gpu_init
    runtime_memory_prepare=tsr_test_memory_prepare)
target_include_directories(tsr-launcher-no-vulkan-loader-code PRIVATE src launcher gpu/shim ${CMAKE_BINARY_DIR}/generated)
# Without the name main the compiler expects a return after the loader's last call, which ends the process.
target_compile_options(tsr-launcher-no-vulkan-loader-code PRIVATE -Wall -Wextra -Werror -Wno-return-type
    -fno-omit-frame-pointer)
target_link_libraries(tsr-launcher-no-vulkan-loader-code PRIVATE tsr_launcher tsrgpu tsr_cheats tsr_atrac9 SDL3::SDL3
    Freetype::Freetype)
set(TSR_LOADER_TEST_SOURCES ${TSR_GAME_SOURCES})
list(REMOVE_ITEM TSR_LOADER_TEST_SOURCES src/loader.c)

tsr_add_test(tsr-launcher-no-vulkan-integration-tests tests/launcher_no_vulkan_integration_tests.cpp)
tsr_add_test(tsr-launcher-no-vulkan-loading-tests tests/launcher_no_vulkan_loading_tests.cpp)
tsr_add_test(tsr-launcher-no-vulkan-instances-tests tests/launcher_no_vulkan_instances_tests.cpp)
tsr_add_test(tsr-launcher-no-vulkan-loader-tests tests/launcher_no_vulkan_loader_tests.cpp ${TSR_LOADER_TEST_SOURCES}
    $<TARGET_OBJECTS:tsr-launcher-no-vulkan-loader-code>)
tsr_add_test(tsr-launcher-no-vulkan-counterproofs tests/launcher_no_vulkan_counterproofs.cpp
    $<TARGET_OBJECTS:tsr-launcher-no-vulkan-defective>)
foreach(test integration-tests loading-tests instances-tests loader-tests counterproofs)
    set(target tsr-launcher-no-vulkan-${test})
    target_include_directories(${target} PRIVATE launcher tests)
    target_compile_definitions(${target} PRIVATE TSR_FAKE_VULKAN="$<TARGET_FILE:tsr-launcher-no-vulkan-fake-driver>")
    target_link_libraries(${target} PRIVATE tsr_launcher ${TSR_TEST_SYSTEM_LIBS} $<$<BOOL:${WIN32}>:onecore>)
    add_dependencies(${target} tsr-launcher-no-vulkan-fake-driver)
endforeach()
target_compile_definitions(tsr-launcher-no-vulkan-loading-tests PRIVATE
    TSR_EMPTY_VULKAN="$<TARGET_FILE:tsr-launcher-no-vulkan-empty-driver>"
    TSR_VULKAN_LINKED="$<TARGET_FILE:tsr-launcher-no-vulkan-linked>"
    TSR_VULKAN_TRANSITIVE="$<TARGET_FILE:tsr-launcher-no-vulkan-transitive>")
add_dependencies(tsr-launcher-no-vulkan-loading-tests tsr-launcher-no-vulkan-empty-driver tsr-launcher-no-vulkan-linked
    tsr-launcher-no-vulkan-transitive)
# The loader test is the game's program with the test around it.
target_include_directories(tsr-launcher-no-vulkan-loader-tests PRIVATE ${CMAKE_BINARY_DIR}/generated)
target_compile_options(tsr-launcher-no-vulkan-loader-tests PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-Werror -fno-omit-frame-pointer>)
target_link_libraries(tsr-launcher-no-vulkan-loader-tests PRIVATE tsrgpu tsr_cheats tsr_atrac9 SDL3::SDL3 Freetype::Freetype)
if (WIN32)
    target_compile_definitions(tsr-launcher-no-vulkan-loader-code PRIVATE _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000007)
    target_compile_definitions(tsr-launcher-no-vulkan-loader-tests PRIVATE _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000007)
    target_link_libraries(tsr-launcher-no-vulkan-loader-tests PRIVATE bcrypt ws2_32 -pthread)
    target_link_options(tsr-launcher-no-vulkan-loader-tests PRIVATE -Wl,--disable-high-entropy-va
        "SHELL:-Xlinker --stack -Xlinker 16777216,16777216")
else()
    target_link_options(tsr-launcher-no-vulkan-loader-tests PRIVATE -rdynamic)
endif()
