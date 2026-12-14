cmake_minimum_required(VERSION 3.24)
project(CppCode VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
include(CTest)
include(GNUInstallDirs)
set(minimum_qt 6.5)
if(APPLE)
    # In Qt 6.12.0, Cocoa can free a selected item during a model update (QTBUG-149612).
    set(minimum_qt 6.12.1)
endif()
find_package(Qt6 ${minimum_qt} REQUIRED COMPONENTS Widgets Concurrent)
find_package(PkgConfig REQUIRED)
pkg_check_modules(VTERM REQUIRED IMPORTED_TARGET vterm>=0.3)

add_library(workbench STATIC
    src/core/files.cpp
    src/core/search.cpp
    src/core/process.cpp
    src/core/trace.cpp
    src/core/protocol.cpp
    src/platform/canvas.cpp
    src/platform/pty.cpp
    src/services/build.cpp
    src/services/debugger.cpp
    src/app/debug_panel.cpp
    src/services/cmake_targets.cpp
    src/app/build_commands.cpp
    src/editor/terminal.cpp
    src/editor/terminal_input.cpp
    src/app/terminal_panel.cpp
    src/services/git.cpp
    src/app/git_panel.cpp
    src/services/clang_tools.cpp
    src/services/language_server.cpp
    src/app/language_commands.cpp
    src/services/completion.cpp
    src/services/refactor.cpp
    src/app/refactor_commands.cpp
    src/app/completion_command.cpp
    src/app/suggestions.cpp
    src/editor/snippet.cpp
    src/services/extensions.cpp
    src/app/extension_commands.cpp
    src/app/clang_commands.cpp
    src/app/theme.cpp
    src/app/main_window.cpp
    src/app/layout.cpp
    src/app/commands.cpp
    src/app/workspace.cpp
    src/app/find_bar.cpp
    src/app/search_panel.cpp
    src/app/workspace_edit.cpp
    src/app/settings.cpp
    src/app/icons.cpp
    src/app/picker.cpp
    src/editor/buffer.cpp
    src/editor/code_editor.cpp
    src/editor/editing.cpp
    src/editor/highlighter.cpp
    src/editor/render.cpp
)
target_include_directories(workbench PUBLIC src)
target_link_libraries(workbench PUBLIC Qt6::Widgets Qt6::Concurrent PkgConfig::VTERM)
target_compile_options(workbench PRIVATE -Wall -Wextra -Wpedantic)
add_executable(cppcode MACOSX_BUNDLE
    src/app/main.cpp
    src/app/automation.cpp
    src/app/automation_editor.cpp
    src/app/automation_widgets.cpp
)
target_link_libraries(cppcode PRIVATE workbench)
qt_add_resources(cppcode "schemas" PREFIX "/" FILES
    schemas/log.schema.json
    schemas/request.schema.json
    schemas/response.schema.json
    schemas/extension.schema.json
    schemas/extension-request.schema.json
    schemas/extension-response.schema.json
)
if(APPLE)
    set(extension_root "${CMAKE_BINARY_DIR}/cppcode.app/Contents/PlugIns/CppCode")
else()
    set_target_properties(cppcode PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    set(extension_root "${CMAKE_BINARY_DIR}/libexec/cppcode/extensions")
endif()
add_executable(text-tools plugins/text-tools/main.cpp)
target_link_libraries(text-tools PRIVATE Qt6::Core)
set_target_properties(text-tools PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${extension_root}/text-tools")
configure_file(schemas/extension.schema.json "${extension_root}/../schemas/extension.schema.json" COPYONLY)
configure_file(plugins/text-tools/plugin.json "${extension_root}/text-tools/plugin.json" COPYONLY)
add_dependencies(cppcode text-tools)
if(NOT APPLE)
    install(TARGETS text-tools RUNTIME DESTINATION libexec/cppcode/extensions/text-tools)
    install(FILES schemas/extension.schema.json DESTINATION libexec/cppcode/schemas)
    install(FILES plugins/text-tools/plugin.json DESTINATION libexec/cppcode/extensions/text-tools)
endif()
set_target_properties(cppcode PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "CppCode"
    MACOSX_BUNDLE_GUI_IDENTIFIER "dev.kexi.cppcode"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
)
install(TARGETS cppcode BUNDLE DESTINATION Applications RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(APPLE)
    option(CPPCODE_METAL4 "Use Metal 4 when available on this device" ON)
    if(CPPCODE_METAL4)
        enable_language(OBJCXX)
        set_target_properties(workbench PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
        target_sources(workbench PRIVATE src/platform/metal.mm)
        set_source_files_properties(src/platform/metal.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(workbench PRIVATE "-framework AppKit" "-framework Metal" "-framework QuartzCore")
        target_compile_definitions(workbench PUBLIC CPPCODE_METAL4)
    endif()
else()
    target_link_libraries(workbench PUBLIC util)
endif()

if(BUILD_TESTING)
    find_package(Qt6 ${minimum_qt} REQUIRED COMPONENTS Test)
    function(cppcode_test name)
        add_executable(${name} tests/${name}.cpp)
        target_link_libraries(${name} PRIVATE workbench Qt6::Test)
        add_test(NAME ${name} COMMAND ${name})
        set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
    endfunction()
    cppcode_test(core_test)
    cppcode_test(git_test)
    cppcode_test(terminal_test)
    cppcode_test(build_test)
    add_executable(dap-fixture tests/dap_fixture.cpp)
    target_link_libraries(dap-fixture PRIVATE workbench)
    cppcode_test(debugger_test)
    add_dependencies(debugger_test dap-fixture)
    target_compile_definitions(debugger_test PRIVATE CPPCODE_DAP_FIXTURE="$<TARGET_FILE:dap-fixture>")
    set_tests_properties(debugger_test PROPERTIES TIMEOUT 120)
    cppcode_test(trace_test)
    cppcode_test(automation_test)
    add_dependencies(automation_test cppcode dap-fixture)
    target_compile_definitions(automation_test PRIVATE
        CPPCODE_DAP_FIXTURE="$<TARGET_FILE:dap-fixture>"
        CPPCODE_EXECUTABLE="$<TARGET_FILE:cppcode>"
        CPPCODE_EXAMPLE="${CMAKE_CURRENT_SOURCE_DIR}/examples/automation/smoke.jsonl"
        CPPCODE_SCHEMA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/schemas")
    set_tests_properties(automation_test PROPERTIES TIMEOUT 120)
    target_compile_definitions(trace_test PRIVATE CPPCODE_SCHEMA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/schemas")
    cppcode_test(canvas_test)
    cppcode_test(editor_test)
    cppcode_test(workbench_test)
    cppcode_test(clang_test)
    cppcode_test(extension_test)
    cppcode_test(search_test)
    cppcode_test(language_test)
    cppcode_test(refactor_test)
    cppcode_test(completion_test)
    if(APPLE)
        enable_language(OBJCXX)
        add_executable(accessibility_test tests/accessibility_test.mm)
        set_target_properties(accessibility_test PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
        target_compile_options(accessibility_test PRIVATE -fobjc-arc)
        target_link_libraries(accessibility_test PRIVATE Qt6::Widgets Qt6::Test "-framework AppKit")
    endif()
    add_dependencies(extension_test text-tools)
    target_compile_definitions(extension_test PRIVATE
        CPPCODE_TEST_EXTENSIONS="${extension_root}"
        CPPCODE_SCHEMA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/schemas")
endif()
