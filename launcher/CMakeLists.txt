# The launcher: TRG Launcher (third_party/trg-launcher, fetched by tools\build.ps1) in a window of its own that is
# closed before the loader creates the game window.
set(TRG_DIR ${PROJECT_SOURCE_DIR}/third_party/trg-launcher)
if (NOT EXISTS ${TRG_DIR}/include/trg/launcher.h)
    message(FATAL_ERROR "TRG Launcher is missing: run tools\\build.ps1, which fetches it (gpu\\deps.txt).")
endif()
set(IMGUI_DIR ${PROJECT_SOURCE_DIR}/gpu/third_party/imgui)

# TRG's settings file, platform helpers and HTTPS downloads do not need Dear ImGui.
add_library(trg_core STATIC ${TRG_DIR}/src/settings.cpp ${TRG_DIR}/src/platform.cpp ${TRG_DIR}/src/download.cpp)
target_include_directories(trg_core PUBLIC ${TRG_DIR}/include)
target_compile_definitions(trg_core PRIVATE _CRT_SECURE_NO_WARNINGS)
if (WIN32)
    target_link_libraries(trg_core PRIVATE shell32 ole32 comdlg32 winhttp)
else()
    target_link_libraries(trg_core PRIVATE Threads::Threads)
endif()

# The launcher draws with the Dear ImGui compiled into the video core library.
add_library(trg_launcher STATIC ${TRG_DIR}/src/launcher.cpp ${TRG_DIR}/src/headers.cpp)
target_include_directories(trg_launcher PUBLIC ${IMGUI_DIR})
target_compile_definitions(trg_launcher PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(trg_launcher PUBLIC trg_core tsrgpu)

# Written for C++17: in C++20 and later u8string() is a different type.
set_target_properties(trg_core trg_launcher PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)

add_library(tsr_imgui_sdl STATIC ${IMGUI_DIR}/backends/imgui_impl_sdl3.cpp ${IMGUI_DIR}/backends/imgui_impl_sdlrenderer3.cpp)
target_include_directories(tsr_imgui_sdl PUBLIC ${IMGUI_DIR})
target_link_libraries(tsr_imgui_sdl PUBLIC SDL3::SDL3)

# Game files (check, PKG unpacking, install, boot image), the trophies (src/trophies), the settings file and the Display
# options: no window needed (tests link only this).
find_package(ZLIB REQUIRED)
add_library(tsr_launcher_core STATIC aspect.c boot_image.cpp build_diagnostics.cpp build_map.cpp build_survey.cpp controller_prompts.cpp cpk_patch.cpp
    language_support.cpp
    executable_identity.cpp file_browser.cpp folder_dialog.cpp game_files.cpp game_install.cpp
    game_process.cpp game_profile.cpp gpu_probe_process.cpp graphics_probe.cpp header_art.cpp http_post.cpp incident_client.cpp incident_report.cpp install_fs.cpp
    install_lock.cpp install_report.cpp install_source.cpp installed_files.cpp instance_marker.cpp json_lite.cpp
    localization/font_choice.cpp localization/game_translation.cpp localization/latin_letters.cpp localization/picture_pack.cpp localization/text_corpus.cpp localization/text_requests.cpp localization/text_rules.cpp
    localization/translation_log.cpp localization/translation_session.cpp
    log_scrubber.cpp mods/generated_file.cpp mods/glyph_tables.cpp mods/mod_game.cpp mods/mod_import.cpp mods/mod_manifest.cpp mods/mod_plan.cpp
    mods/mod_prompts.cpp mods/mod_runtime.cpp mods/mod_store.cpp mods/text_table.cpp
    options.cpp page_icons.cpp paths.cpp pkg_extract.cpp report_history.cpp report_log.cpp resolution.c segment_references.cpp settings.cpp title_facts.cpp
    trophy_content.cpp
    ${PROJECT_SOURCE_DIR}/src/trophies/trophy_data.cpp ${PROJECT_SOURCE_DIR}/src/trophies/trophy_key.cpp
    ${PROJECT_SOURCE_DIR}/src/trophies/trophy_pack.cpp ${PROJECT_SOURCE_DIR}/src/trophies/trophy_runtime.cpp
    ${PROJECT_SOURCE_DIR}/src/trophies/trophy_service.cpp ${PROJECT_SOURCE_DIR}/src/trophies/trophy_store.cpp
    ${PROJECT_SOURCE_DIR}/src/trophies/trophy_view.cpp ${PROJECT_SOURCE_DIR}/src/trophies/trp_archive.cpp)
target_include_directories(tsr_launcher_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(tsr_launcher_core PRIVATE TSR_PORT_VERSION="${PROJECT_VERSION}")
target_link_libraries(tsr_launcher_core PUBLIC trg_core SDL3::SDL3 tsr_keys tsr_startup_phase tsr_cheats tsr_ui_text PRIVATE tsr_hooks ZLIB::ZLIB)
# Hashes and ciphers, and the Bug Report's HTTPS: CNG and WinHTTP on Windows, OpenSSL elsewhere.
if (WIN32)
    target_sources(tsr_launcher_core PRIVATE crypto_win.cpp)
    target_link_libraries(tsr_launcher_core PRIVATE bcrypt ole32 shell32 uuid winhttp)
else()
    find_package(OpenSSL REQUIRED COMPONENTS SSL Crypto)
    target_sources(tsr_launcher_core PRIVATE crypto_openssl.cpp)
    target_link_libraries(tsr_launcher_core PRIVATE OpenSSL::SSL OpenSSL::Crypto Threads::Threads)
endif()

# The sidebar's page icons (assets/launcher/icons/*.svg) as a table of byte arrays, page_icons.cpp.
file(GLOB TSR_PAGE_ICONS CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/assets/launcher/icons/*.svg)
list(SORT TSR_PAGE_ICONS)
set(TSR_PAGE_ICON_LIST ${CMAKE_BINARY_DIR}/generated/page_icons.txt)
file(CONFIGURE OUTPUT ${TSR_PAGE_ICON_LIST} CONTENT "${TSR_PAGE_ICONS}")
set(TSR_PAGE_ICON_SOURCE ${CMAKE_BINARY_DIR}/generated/page_icon_data.cpp)
add_custom_command(OUTPUT ${TSR_PAGE_ICON_SOURCE}
    COMMAND ${CMAKE_COMMAND} -DINPUT_LIST=${TSR_PAGE_ICON_LIST} -DOUTPUT=${TSR_PAGE_ICON_SOURCE} -DSYMBOL=kPageIconFiles
            -P ${CMAKE_CURRENT_SOURCE_DIR}/embed_files.cmake
    DEPENDS ${TSR_PAGE_ICON_LIST} ${TSR_PAGE_ICONS} ${CMAKE_CURRENT_SOURCE_DIR}/embed_files.cmake
    COMMENT "Embedding the page icons")
target_sources(tsr_launcher_core PRIVATE ${TSR_PAGE_ICON_SOURCE})

# The Portuguese (Brazil) corpus, localization/pt-BR: its texts and hashes, and its pictures (localization/text_corpus.h).
file(GLOB TSR_PTBR_TEXTS CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/localization/pt-BR/texts/*.json
    ${PROJECT_SOURCE_DIR}/localization/pt-BR/sources/*.json)
list(SORT TSR_PTBR_TEXTS)
list(PREPEND TSR_PTBR_TEXTS ${PROJECT_SOURCE_DIR}/localization/pt-BR/language.json)
file(GLOB TSR_PTBR_VISUALS CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/localization/pt-BR/visual/*.pic)
list(SORT TSR_PTBR_VISUALS)
foreach(entry texts=kPortugueseCorpusFiles=ON visuals=kPortugueseVisualFiles=OFF) # a picture pack is compressed already
    string(REPLACE "=" ";" parts ${entry})
    list(GET parts 0 key)
    list(GET parts 1 symbol)
    list(GET parts 2 compress)
    string(TOUPPER ${key} files)
    set(files ${TSR_PTBR_${files}})
    set(list_file ${CMAKE_BINARY_DIR}/generated/pt_br_${key}.txt)
    file(CONFIGURE OUTPUT ${list_file} CONTENT "${files}")
    set(list_source ${CMAKE_BINARY_DIR}/generated/pt_br_${key}.cpp)
    add_custom_command(OUTPUT ${list_source}
        COMMAND ${CMAKE_COMMAND} -DINPUT_LIST=${list_file} -DOUTPUT=${list_source} -DSYMBOL=${symbol}
                -DCOMPRESS=${compress} -P ${CMAKE_CURRENT_SOURCE_DIR}/embed_files.cmake
        DEPENDS ${list_file} ${files} ${CMAKE_CURRENT_SOURCE_DIR}/embed_files.cmake
        COMMENT "Embedding the Portuguese (Brazil) ${key}")
    target_sources(tsr_launcher_core PRIVATE ${list_source})
endforeach()

# The Xbox controller icon patches (prompts/xbox-prompts-<key>.dcpx) as byte arrays, prompts_patch.h: key=symbol.
foreach(entry 1.00=100 1.02=102 eu-1.00=Europe100 jp-1.00=Japan100 jp-1.03=Japan103 jp-1.04=Japan104 asia-1.00=Asia100 russian=Russian)
    string(REPLACE "=" ";" parts ${entry})
    list(GET parts 0 key)
    list(GET parts 1 symbol)
    set(patch ${CMAKE_CURRENT_SOURCE_DIR}/prompts/xbox-prompts-${key}.dcpx)
    set(patch_source ${CMAKE_BINARY_DIR}/generated/xbox_prompts_${symbol}.cpp)
    add_custom_command(OUTPUT ${patch_source}
        COMMAND ${CMAKE_COMMAND} -DINPUT=${patch} -DOUTPUT=${patch_source} -DSYMBOL=kXboxPrompts${symbol}Patch
                -P ${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake
        DEPENDS ${patch} ${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake
        COMMENT "Embedding prompts/xbox-prompts-${key}.dcpx")
    target_sources(tsr_launcher_core PRIVATE ${patch_source})
endforeach()
target_include_directories(tsr_launcher_core PRIVATE ${PROJECT_SOURCE_DIR}/gpu/shim)

add_library(tsr_launcher STATIC aspect_rows.cpp cheats_page.cpp game_install_ui.cpp graphics_card_row.cpp host.cpp incident_page.cpp launcher.cpp menu_buttons_row.cpp mods_page.cpp
    my_reports_page.cpp package_browser.cpp problem_dialog.cpp shift_key.cpp text_language_row.cpp trophy_page.cpp update_config.cpp
    updater/github_release.cpp updater/json.cpp updater/sha256.cpp updater/third_party/miniz/miniz.c
    updater/update_controller.cpp updater/update_job.cpp updater/update_paths.cpp updater/update_platform.cpp
    updater/update_ui.cpp updater/update_zip.cpp updater/version.cpp)
set_source_files_properties(updater/third_party/miniz/miniz.c PROPERTIES COMPILE_OPTIONS "-w")
target_compile_definitions(tsr_launcher PRIVATE TSR_PORT_VERSION="${PROJECT_VERSION}")
target_include_directories(tsr_launcher PRIVATE ${PROJECT_SOURCE_DIR}/gpu/shim)
target_link_libraries(tsr_launcher PUBLIC tsr_launcher_core trg_launcher tsr_imgui_sdl ${CMAKE_DL_LIBS})

# Windows helper that replaces the port's files after the launcher exits.
if (WIN32)
    add_executable(trg-updater WIN32 updater/helper_main.cpp updater/install_transaction.cpp updater/sha256.cpp
        updater/update_job.cpp updater/update_paths.cpp updater/update_platform.cpp)
    target_include_directories(trg-updater PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(trg-updater PRIVATE shell32)
    target_link_options(trg-updater PRIVATE -static)
    set_target_properties(trg-updater PROPERTIES OUTPUT_NAME "trg-updater" CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    target_compile_options(trg-updater PRIVATE -Wall -Wextra)

    add_executable(tsr-update-restart-marker EXCLUDE_FROM_ALL WIN32 ../tests/update_restart_marker.cpp)
    target_link_libraries(tsr-update-restart-marker PRIVATE shell32)
    target_link_options(tsr-update-restart-marker PRIVATE -static)
    set_target_properties(tsr-update-restart-marker PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)

    add_executable(tsr-update-helper-tests EXCLUDE_FROM_ALL ../tests/update_helper_tests.cpp)
    target_compile_definitions(tsr-update-helper-tests PRIVATE
        TSR_UPDATER_EXE="$<TARGET_FILE:trg-updater>"
        TSR_MARKER_EXE="$<TARGET_FILE:tsr-update-restart-marker>")
    add_dependencies(tsr-update-helper-tests trg-updater tsr-update-restart-marker)
    set_target_properties(tsr-update-helper-tests PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    target_compile_options(tsr-update-helper-tests PRIVATE -Wall -Wextra)
endif()

# Focused updater tests: versions, release JSON, SHA-256, ZIP safety, staging, jobs, rollback and the 13S release
# contract; no network.
add_executable(tsr-update-tests EXCLUDE_FROM_ALL ../tests/update_tests.cpp update_config.cpp
    updater/github_release.cpp updater/install_transaction.cpp updater/json.cpp updater/sha256.cpp
    updater/update_job.cpp updater/update_paths.cpp updater/update_platform.cpp updater/update_zip.cpp
    updater/version.cpp updater/third_party/miniz/miniz.c)
target_include_directories(tsr-update-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(tsr-update-tests PRIVATE TSR_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    TSR_UPDATER_SRC_DIR="${CMAKE_CURRENT_SOURCE_DIR}" TSR_PORT_VERSION="${PROJECT_VERSION}")
target_link_libraries(tsr-update-tests PRIVATE trg_core $<$<BOOL:${WIN32}>:shell32>)
set_target_properties(tsr-update-tests PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_compile_options(tsr-update-tests PRIVATE -Wall -Wextra)

# Update failures against a scripted loopback HTTP server: 504, dropped connections, stalls, redirects and retries.
add_executable(tsr-update-network-tests EXCLUDE_FROM_ALL ../tests/update_network_tests.cpp
    updater/github_release.cpp updater/install_transaction.cpp updater/json.cpp updater/sha256.cpp
    updater/update_controller.cpp updater/update_job.cpp updater/update_paths.cpp updater/update_platform.cpp
    updater/update_zip.cpp updater/version.cpp updater/third_party/miniz/miniz.c)
target_include_directories(tsr-update-network-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tsr-update-network-tests PRIVATE trg_core $<$<BOOL:${WIN32}>:shell32 ws2_32>)
set_target_properties(tsr-update-network-tests PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_compile_options(tsr-update-network-tests PRIVATE -Wall -Wextra)

set_target_properties(tsr_launcher_core tsr_launcher PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_compile_options(tsr_launcher_core PRIVATE -Wall -Wextra)
target_compile_options(tsr_launcher PRIVATE -Wall -Wextra)

# Focused tests with synthetic data and temporary folders (tools\test.ps1); no window, no network, not part of the
# default build. TSR_TEST_PACKAGES names a folder with the real packages, which are only opened.
add_executable(tsr-game-profile-tests EXCLUDE_FROM_ALL ../tests/game_profile_tests.cpp)
target_compile_definitions(tsr-game-profile-tests PRIVATE TSR_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(tsr-game-profile-tests PRIVATE tsr_launcher_core)
set_target_properties(tsr-game-profile-tests PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_compile_options(tsr-game-profile-tests PRIVATE -Wall -Wextra)

add_executable(tsr-launcher-tests EXCLUDE_FROM_ALL ../tests/launcher_tests.cpp)
target_compile_definitions(tsr-launcher-tests PRIVATE TSR_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(tsr-launcher-tests PRIVATE tsr_launcher_core)
set_target_properties(tsr-launcher-tests PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_compile_options(tsr-launcher-tests PRIVATE -Wall -Wextra)

# TRG's launcher on Dear ImGui alone: the tests draw real frames without a window, a renderer or the video core.
set(TSR_TEST_IMGUI ${IMGUI_DIR}/imgui.cpp ${IMGUI_DIR}/imgui_draw.cpp ${IMGUI_DIR}/imgui_tables.cpp ${IMGUI_DIR}/imgui_widgets.cpp)
set_source_files_properties(${TSR_TEST_IMGUI} PROPERTIES COMPILE_OPTIONS "-w")
add_library(trg_launcher_headless STATIC EXCLUDE_FROM_ALL ${TRG_DIR}/src/launcher.cpp ${TSR_TEST_IMGUI})
target_include_directories(trg_launcher_headless PUBLIC ${IMGUI_DIR})
target_compile_definitions(trg_launcher_headless PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(trg_launcher_headless PUBLIC trg_core $<$<BOOL:${WIN32}>:imm32>)
set_target_properties(trg_launcher_headless PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)

# Installing from an extracted folder: the installer on made-up games in temporary folders, and the choice before it.
add_executable(tsr-folder-install-tests EXCLUDE_FROM_ALL ../tests/folder_install_tests.cpp)
target_link_libraries(tsr-folder-install-tests PRIVATE tsr_launcher_core)
add_executable(tsr-install-source-tests EXCLUDE_FROM_ALL ../tests/install_source_tests.cpp game_install_ui.cpp package_browser.cpp)
target_link_libraries(tsr-install-source-tests PRIVATE tsr_launcher_core trg_launcher_headless)
# The diagnosis of a version the port does not support, up to the page that offers its report.
add_executable(tsr-build-diagnosis-tests EXCLUDE_FROM_ALL ../tests/build_diagnosis_tests.cpp game_install_ui.cpp incident_page.cpp
    my_reports_page.cpp)
target_link_libraries(tsr-build-diagnosis-tests PRIVATE tsr_launcher_core trg_launcher_headless)
target_include_directories(tsr-build-diagnosis-tests PRIVATE ${PROJECT_SOURCE_DIR}/gpu/shim)
# The European base game whose executable is not known. The counterproofs link the launcher's rules with a defect that a
# scenario switches on; those files stand in for the library's, which stay as they are.
add_executable(tsr-bugreports03-tests EXCLUDE_FROM_ALL ../tests/bugreports03_tests.cpp game_install_ui.cpp package_browser.cpp incident_page.cpp
    my_reports_page.cpp)
target_link_libraries(tsr-bugreports03-tests PRIVATE tsr_launcher_core trg_launcher_headless)
target_include_directories(tsr-bugreports03-tests PRIVATE ${PROJECT_SOURCE_DIR}/gpu/shim)
set(TSR_FAULTY_RULES)
foreach(rule executable_identity game_files game_install game_profile install_fs install_report)
    list(APPEND TSR_FAULTY_RULES ../tests/bugreports03_defects/${rule}.cpp)
endforeach()
add_executable(tsr-bugreports03-counterproofs EXCLUDE_FROM_ALL ../tests/bugreports03_counterproofs.cpp ${TSR_FAULTY_RULES})
target_link_libraries(tsr-bugreports03-counterproofs PRIVATE tsr_launcher_core)
target_include_directories(tsr-bugreports03-counterproofs PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# Unsupported Asian versions, incomplete installations and unreadable packages; the counterproofs as above.
add_executable(tsr-bugreports04-install-tests EXCLUDE_FROM_ALL ../tests/bugreports04_install_tests.cpp game_install_ui.cpp package_browser.cpp)
target_link_libraries(tsr-bugreports04-install-tests PRIVATE tsr_launcher_core trg_launcher_headless ZLIB::ZLIB)
add_executable(tsr-bugreports04-package-tests EXCLUDE_FROM_ALL ../tests/bugreports04_package_tests.cpp)
target_link_libraries(tsr-bugreports04-package-tests PRIVATE tsr_launcher_core ZLIB::ZLIB)
set(TSR_FAULTY_RULES)
foreach(rule executable_identity game_files game_install install_fs install_report installed_files pkg_extract)
    list(APPEND TSR_FAULTY_RULES ../tests/bugreports04_defects/${rule}.cpp)
endforeach()
add_executable(tsr-bugreports04-counterproofs EXCLUDE_FROM_ALL ../tests/bugreports04_counterproofs.cpp ${TSR_FAULTY_RULES})
target_link_libraries(tsr-bugreports04-counterproofs PRIVATE tsr_launcher_core ZLIB::ZLIB)
target_include_directories(tsr-bugreports04-counterproofs PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# Two launchers and a running game on one set of files. The installer's sources are copies with defects behind a switch.
set(TSR_FAULTY_INSTALLER)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/install-concurrency-defects")
foreach(source game_install install_lock controller_prompts install_fs cpk_patch)
    set(copy "${CMAKE_BINARY_DIR}/install-concurrency-defects/${source}.cpp")
    add_custom_command(OUTPUT "${copy}"
        COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/${source}.cpp -DNAME=launcher/${source}.cpp -DOUTPUT=${copy}
            -DDEFECTS=${PROJECT_SOURCE_DIR}/tests/install_concurrency -P ${PROJECT_SOURCE_DIR}/tests/ptbr_defects/inject.cmake
        DEPENDS ${source}.cpp ../tests/ptbr_defects/inject.cmake ../tests/install_concurrency/defects.cmake
            ../tests/install_concurrency/defects.h VERBATIM)
    list(APPEND TSR_FAULTY_INSTALLER "${copy}")
endforeach()
add_executable(tsr-install-concurrency-tests EXCLUDE_FROM_ALL ../tests/install_concurrency_tests.cpp ${TSR_FAULTY_INSTALLER})
target_link_libraries(tsr-install-concurrency-tests PRIVATE tsr_launcher_core ZLIB::ZLIB)
target_include_directories(tsr-install-concurrency-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# The metadata entries of a package, pull request 9, and the trophies that need them; the counterproofs as above.
foreach(part metadata install trophy)
    add_executable(tsr-pr09-${part}-tests EXCLUDE_FROM_ALL ../tests/pr09_${part}_tests.cpp)
endforeach()
set(TSR_FAULTY_RULES)
foreach(rule game_files game_install install_fs trophy_pack)
    list(APPEND TSR_FAULTY_RULES ../tests/pr09_defects/${rule}.cpp)
endforeach()
add_executable(tsr-pr09-counterproofs EXCLUDE_FROM_ALL ../tests/pr09_counterproofs.cpp ${TSR_FAULTY_RULES})
target_include_directories(tsr-pr09-counterproofs PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
foreach(test tsr-pr09-metadata-tests tsr-pr09-install-tests tsr-pr09-trophy-tests tsr-pr09-counterproofs)
    target_link_libraries(${test} PRIVATE tsr_launcher_core ZLIB::ZLIB)
endforeach()
# The build map of an unsupported game and its way into a report; the counterproofs as above.
add_executable(tsr-bugreports04-map-tests EXCLUDE_FROM_ALL ../tests/bugreports04_map_tests.cpp)
target_link_libraries(tsr-bugreports04-map-tests PRIVATE tsr_launcher_core ZLIB::ZLIB)
add_executable(tsr-bugreports04-report-tests EXCLUDE_FROM_ALL ../tests/bugreports04_report_tests.cpp game_install_ui.cpp incident_page.cpp
    my_reports_page.cpp)
set(TSR_FAULTY_RULES)
foreach(rule build_diagnostics build_map build_survey executable_identity incident_report log_scrubber)
    list(APPEND TSR_FAULTY_RULES ../tests/bugreports04_map_defects/${rule}.cpp)
endforeach()
add_executable(tsr-bugreports04-map-counterproofs EXCLUDE_FROM_ALL ../tests/bugreports04_map_counterproofs.cpp game_install_ui.cpp
    incident_page.cpp my_reports_page.cpp ${TSR_FAULTY_RULES})
# Long logs in a report, sent and read back; the counterproofs as above.
add_executable(tsr-bugreports04-logs-tests EXCLUDE_FROM_ALL ../tests/bugreports04_logs_tests.cpp game_install_ui.cpp incident_page.cpp
    my_reports_page.cpp)
set(TSR_FAULTY_RULES)
foreach(rule build_diagnostics incident_client incident_report log_scrubber report_log)
    list(APPEND TSR_FAULTY_RULES ../tests/bugreports04_logs_defects/${rule}.cpp)
endforeach()
add_executable(tsr-bugreports04-logs-counterproofs EXCLUDE_FROM_ALL ../tests/bugreports04_logs_counterproofs.cpp game_install_ui.cpp
    incident_page.cpp my_reports_page.cpp ${TSR_FAULTY_RULES})
# Code and letters looked for without their reference, and the diagnosis kept whole in a log's report; the counterproofs as above.
add_executable(tsr-bugreports04-discovery-tests EXCLUDE_FROM_ALL ../tests/bugreports04_discovery_tests.cpp)
target_link_libraries(tsr-bugreports04-discovery-tests PRIVATE tsr_launcher_core tsr_hooks ZLIB::ZLIB)
add_executable(tsr-bugreports04-preservation-tests EXCLUDE_FROM_ALL ../tests/bugreports04_preservation_tests.cpp game_install_ui.cpp
    incident_page.cpp my_reports_page.cpp)
set(TSR_FAULTY_RULES)
foreach(rule build_map build_survey incident_report log_scrubber report_log)
    list(APPEND TSR_FAULTY_RULES ../tests/bugreports04_discovery_defects/${rule}.cpp)
endforeach()
add_executable(tsr-bugreports04-discovery-counterproofs EXCLUDE_FROM_ALL ../tests/bugreports04_discovery_counterproofs.cpp
    game_install_ui.cpp incident_page.cpp my_reports_page.cpp ${TSR_FAULTY_RULES})
target_link_libraries(tsr-bugreports04-discovery-counterproofs PRIVATE tsr_hooks)
foreach(test tsr-bugreports04-report-tests tsr-bugreports04-map-counterproofs tsr-bugreports04-logs-tests tsr-bugreports04-logs-counterproofs
        tsr-bugreports04-preservation-tests tsr-bugreports04-discovery-counterproofs)
    target_link_libraries(${test} PRIVATE tsr_launcher_core trg_launcher_headless ZLIB::ZLIB)
    target_include_directories(${test} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/gpu/shim)
endforeach()
# The developer's replies and test requests: with launcher 0.1.0 beside this one, and My Reports in the real launcher frame.
add_executable(tsr-bug-report-feedback-tests EXCLUDE_FROM_ALL ../tests/bug_report_feedback_tests.cpp
    ../tests/legacy_report_history/legacy_report_history.cpp)
target_link_libraries(tsr-bug-report-feedback-tests PRIVATE tsr_launcher_core)
add_executable(tsr-bug-report-ui-tests EXCLUDE_FROM_ALL ../tests/bug_report_ui_tests.cpp incident_page.cpp my_reports_page.cpp)
target_link_libraries(tsr-bug-report-ui-tests PRIVATE tsr_launcher_core trg_launcher_headless)
# The Japanese Menu Buttons row in the real launcher frame.
add_executable(tsr-menu-buttons-ui-tests EXCLUDE_FROM_ALL ../tests/menu_buttons_ui_tests.cpp menu_buttons_row.cpp)
target_link_libraries(tsr-menu-buttons-ui-tests PRIVATE tsr_launcher_core trg_launcher_headless)
# The Graphics card row while Vulkan is detected, missing or failing (LauncherNoVulkan).
add_executable(tsr-launcher-no-vulkan-ui-tests EXCLUDE_FROM_ALL ../tests/launcher_no_vulkan_ui_tests.cpp graphics_card_row.cpp)
target_link_libraries(tsr-launcher-no-vulkan-ui-tests PRIVATE tsr_launcher_core trg_launcher_headless)
target_include_directories(tsr-launcher-no-vulkan-ui-tests PRIVATE ${PROJECT_SOURCE_DIR}/gpu/shim)
# The in-game menus: the Options menu and the cheat panel.
set(TSR_MENU_SOURCES)
foreach(source options_input options_menu cheat_panel cheat_actions settings)
    list(APPEND TSR_MENU_SOURCES ${PROJECT_SOURCE_DIR}/gpu/shim/tsr_${source}.cpp)
endforeach()
# The Cheats pages of the launcher and of the in-game Options menu.
add_executable(tsr-cheats-ui-tests EXCLUDE_FROM_ALL ../tests/cheats_ui_tests.cpp cheats_page.cpp
    ${TSR_MENU_SOURCES})
target_link_libraries(tsr-cheats-ui-tests PRIVATE tsr_launcher_core trg_launcher_headless)
target_include_directories(tsr-cheats-ui-tests PRIVATE ${PROJECT_SOURCE_DIR}/gpu/shim)
# The Cheats key from the settings file to the page it opens; the counterproofs compile the port's files with one defect each.
add_executable(tsr-cheats-hotkey-tests EXCLUDE_FROM_ALL ../tests/cheats_hotkey_tests.cpp cheats_page.cpp
    ${TSR_MENU_SOURCES})
set(TSR_FAULTY_RULES)
foreach(rule cheats_page tsr_options_input tsr_settings)
    list(APPEND TSR_FAULTY_RULES ../tests/cheats_window_ultrawide_defects/${rule}.cpp)
endforeach()
add_executable(tsr-cheats-hotkey-counterproofs EXCLUDE_FROM_ALL ../tests/cheats_hotkey_counterproofs.cpp
    ${PROJECT_SOURCE_DIR}/gpu/shim/tsr_options_menu.cpp ${PROJECT_SOURCE_DIR}/gpu/shim/tsr_cheat_panel.cpp
    ${PROJECT_SOURCE_DIR}/gpu/shim/tsr_cheat_actions.cpp ${TSR_FAULTY_RULES})
foreach(test tsr-cheats-hotkey-tests tsr-cheats-hotkey-counterproofs)
    target_link_libraries(${test} PRIVATE tsr_launcher_core trg_launcher_headless)
    target_include_directories(${test} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/gpu/shim)
endforeach()
# Aspect Ratio, True Ultrawide and True Aspect Ratio in the launcher and in the in-game Options menu.
add_executable(tsr-ultrawide-ui-tests EXCLUDE_FROM_ALL ../tests/ultrawide_ui_tests.cpp aspect_rows.cpp
    ${TSR_MENU_SOURCES})
target_link_libraries(tsr-ultrawide-ui-tests PRIVATE tsr_launcher_core trg_launcher_headless)
target_include_directories(tsr-ultrawide-ui-tests PRIVATE ${PROJECT_SOURCE_DIR}/gpu/shim)
# Mods: on made-up games, on the real Russian translation (only read, skipped without it), the localization tools with what
# they make, and the Mods page in the real launcher frame.
add_executable(tsr-mods-tests EXCLUDE_FROM_ALL ../tests/mods_tests.cpp)
add_executable(tsr-mod-install-tests EXCLUDE_FROM_ALL ../tests/mod_install_tests.cpp)
add_executable(tsr-russian-translation-tests EXCLUDE_FROM_ALL ../tests/russian_translation_tests.cpp)
add_executable(tsr-localization-tests EXCLUDE_FROM_ALL ../tests/localization_tests.cpp)
add_executable(tsr-ptbr-tools-tests EXCLUDE_FROM_ALL ../tests/ptbr_tools_tests.cpp)
foreach(test tsr-mods-tests tsr-mod-install-tests tsr-russian-translation-tests tsr-localization-tests tsr-ptbr-tools-tests)
    target_link_libraries(${test} PRIVATE tsr_launcher_core)
endforeach()
# Its Mods page is a copy with defects behind a switch, off unless a counterproof turns one on.
set(TSR_MODS_PAGE "${CMAKE_BINARY_DIR}/ptbr-defects/launcher/mods_page.cpp")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/ptbr-defects/launcher")
add_custom_command(OUTPUT "${TSR_MODS_PAGE}"
    COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/mods_page.cpp -DNAME=launcher/mods_page.cpp -DOUTPUT=${TSR_MODS_PAGE}
        -P ${PROJECT_SOURCE_DIR}/tests/ptbr_defects/inject.cmake
    DEPENDS mods_page.cpp ../tests/ptbr_defects/inject.cmake ../tests/ptbr_defects/defects.cmake ../tests/ptbr_defects/defects.h VERBATIM)
add_executable(tsr-mods-ui-tests EXCLUDE_FROM_ALL ../tests/mods_ui_tests.cpp ${TSR_MODS_PAGE} text_language_row.cpp game_install_ui.cpp
    package_browser.cpp)
target_include_directories(tsr-mods-ui-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/tests/ptbr_defects)
target_link_libraries(tsr-mods-ui-tests PRIVATE tsr_launcher_core trg_launcher_headless)
# The pages in Portuguese (Brazil), at the resolutions players have.
add_executable(tsr-ptbr-ui-tests EXCLUDE_FROM_ALL ../tests/ptbr_ui_tests.cpp cheats_page.cpp problem_dialog.cpp)
target_link_libraries(tsr-ptbr-ui-tests PRIVATE tsr_launcher_core trg_launcher_headless)
target_include_directories(tsr-ptbr-ui-tests PRIVATE ${PROJECT_SOURCE_DIR}/gpu/shim)
foreach(test tsr-install-concurrency-tests tsr-folder-install-tests tsr-install-source-tests tsr-build-diagnosis-tests tsr-bugreports03-tests tsr-bugreports03-counterproofs
        tsr-bugreports04-install-tests tsr-bugreports04-package-tests tsr-bugreports04-counterproofs
        tsr-pr09-metadata-tests tsr-pr09-install-tests tsr-pr09-trophy-tests tsr-pr09-counterproofs
        tsr-bugreports04-map-tests tsr-bugreports04-report-tests tsr-bugreports04-map-counterproofs
        tsr-bugreports04-logs-tests tsr-bugreports04-logs-counterproofs
        tsr-bugreports04-discovery-tests tsr-bugreports04-preservation-tests tsr-bugreports04-discovery-counterproofs
        tsr-bug-report-feedback-tests tsr-bug-report-ui-tests
        tsr-menu-buttons-ui-tests tsr-launcher-no-vulkan-ui-tests
        tsr-cheats-ui-tests tsr-cheats-hotkey-tests tsr-cheats-hotkey-counterproofs
        tsr-ultrawide-ui-tests tsr-mods-tests tsr-mod-install-tests tsr-russian-translation-tests tsr-localization-tests tsr-ptbr-tools-tests tsr-mods-ui-tests
        tsr-ptbr-ui-tests)
    target_compile_definitions(${test} PRIVATE TSR_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    set_target_properties(${test} PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    target_compile_options(${test} PRIVATE -Wall -Wextra)
endforeach()

# The game's archives are only read: the patch is applied to small archives of the entries it changes, in the temporary folder.
add_executable(tsr-game-feature-tests EXCLUDE_FROM_ALL ../tests/game_feature_tests.cpp)
target_compile_definitions(tsr-game-feature-tests PRIVATE TSR_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(tsr-game-feature-tests PRIVATE tsr_launcher_core tsr_hooks)
set_target_properties(tsr-game-feature-tests PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_compile_options(tsr-game-feature-tests PRIVATE -Wall -Wextra)

# The Bug Report page's logic against a stand-in transport and synthetic logs: no window, no network.
add_executable(tsr-bug-report-tests EXCLUDE_FROM_ALL ../tests/bug_report_tests.cpp)
target_compile_definitions(tsr-bug-report-tests PRIVATE TSR_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(tsr-bug-report-tests PRIVATE tsr_launcher_core)
set_target_properties(tsr-bug-report-tests PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_compile_options(tsr-bug-report-tests PRIVATE -Wall -Wextra)
