cmake_minimum_required(VERSION 3.24)
project(JotLiteNative VERSION 0.3.12 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/utf-8 /Zc:__cplusplus)
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS
    Core
    Gui
    Widgets
    Network
    PrintSupport
    Svg
    Concurrent
)

# Locate pre-built Rust jot_ffi library (built via `cargo build -p jot-ffi` or `--release`).
set(JOT_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(JOT_FFI_INCLUDE_DIR "${JOT_REPO_ROOT}/crates/jot-ffi/include")

if(NOT DEFINED JOT_FFI_LIB_DIR)
    if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
        set(JOT_FFI_LIB_DIR "${JOT_REPO_ROOT}/target/release")
    else()
        set(JOT_FFI_LIB_DIR "${JOT_REPO_ROOT}/target/debug")
    endif()
endif()

if(WIN32)
    set(JOT_FFI_IMPORT_LIB "${JOT_FFI_LIB_DIR}/jot_ffi.dll.lib")
    set(JOT_FFI_RUNTIME_DLL "${JOT_FFI_LIB_DIR}/jot_ffi.dll")
elseif(APPLE)
    set(JOT_FFI_IMPORT_LIB "${JOT_FFI_LIB_DIR}/libjot_ffi.dylib")
    set(JOT_FFI_RUNTIME_DLL "${JOT_FFI_LIB_DIR}/libjot_ffi.dylib")
else()
    set(JOT_FFI_IMPORT_LIB "${JOT_FFI_LIB_DIR}/libjot_ffi.so")
    set(JOT_FFI_RUNTIME_DLL "${JOT_FFI_LIB_DIR}/libjot_ffi.so")
endif()

set(JOTLITE_CORE_SOURCES
    src/core/JotClient.h
    src/core/JotClient.cpp
    src/core/I18n.h
    src/core/I18n.cpp
    src/core/JoplinSort.h
    src/core/IconProvider.h
    src/core/IconProvider.cpp
    src/core/ThemeManager.h
    src/core/ThemeManager.cpp
    src/core/DateFormatter.h
    src/core/DateFormatter.cpp
    src/core/KeymapManager.h
    src/core/KeymapManager.cpp
)

set(JOTLITE_WIDGET_SOURCES
    src/widgets/SidebarWidget.h
    src/widgets/SidebarWidget.cpp
    src/widgets/NoteListWidget.h
    src/widgets/NoteListWidget.cpp
    src/widgets/MarkdownHighlighter.h
    src/widgets/MarkdownHighlighter.cpp
    src/widgets/MarkdownCodeEditor.h
    src/widgets/MarkdownCodeEditor.cpp
    src/widgets/JotTextDocument.h
    src/widgets/JotTextDocument.cpp
    src/widgets/MarkdownPreview.h
    src/widgets/MarkdownPreview.cpp
    src/widgets/WysiwygEditor.h
    src/widgets/WysiwygEditor.cpp
    src/widgets/EditorToolbar.h
    src/widgets/EditorToolbar.cpp
    src/widgets/FindReplaceBar.h
    src/widgets/FindReplaceBar.cpp
    src/widgets/TagStatusBar.h
    src/widgets/TagStatusBar.cpp
    src/widgets/OutlineBacklinksPanel.h
    src/widgets/OutlineBacklinksPanel.cpp
)

set(JOTLITE_DIALOG_SOURCES
    src/dialogs/SettingsDialog.h
    src/dialogs/SettingsDialog.cpp
    src/dialogs/AttachmentsDialog.h
    src/dialogs/AttachmentsDialog.cpp
    src/dialogs/SyncStatusDialog.h
    src/dialogs/SyncStatusDialog.cpp
    src/dialogs/HistoryDialog.h
    src/dialogs/HistoryDialog.cpp
    src/dialogs/ShareDialog.h
    src/dialogs/ShareDialog.cpp
    src/dialogs/NotePropertiesDialog.h
    src/dialogs/NotePropertiesDialog.cpp
    src/dialogs/InfoDialog.h
    src/dialogs/InfoDialog.cpp
    src/dialogs/GotoAnythingDialog.h
    src/dialogs/GotoAnythingDialog.cpp
    src/dialogs/NoteWindow.h
    src/dialogs/NoteWindow.cpp
    src/dialogs/ImageLightboxDialog.h
    src/dialogs/ImageLightboxDialog.cpp
)

set(JOTLITE_PLATFORM_SOURCES
    src/platform/CrashLogger.h
    src/platform/CrashLogger.cpp
    src/platform/SingleInstanceGuard.h
    src/platform/SingleInstanceGuard.cpp
    src/platform/TrayAndHotkey.h
    src/platform/TrayAndHotkey.cpp
)

set(JOTLITE_APP_SOURCES
    src/main.cpp
    src/MainWindow.h
    src/MainWindow.cpp
    resources/app.qrc
    ${JOTLITE_CORE_SOURCES}
    ${JOTLITE_WIDGET_SOURCES}
    ${JOTLITE_DIALOG_SOURCES}
    ${JOTLITE_PLATFORM_SOURCES}
)

if(WIN32)
    add_executable(jotlite WIN32 ${JOTLITE_APP_SOURCES} resources/jotlite.rc)
else()
    add_executable(jotlite ${JOTLITE_APP_SOURCES})
endif()

target_include_directories(jotlite PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${JOT_FFI_INCLUDE_DIR}"
)

target_link_libraries(jotlite PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::PrintSupport
    Qt6::Svg
    Qt6::Concurrent
    "${JOT_FFI_IMPORT_LIB}"
)

if(WIN32)
    target_link_libraries(jotlite PRIVATE user32)
endif()

if(UNIX AND NOT APPLE)
    set_target_properties(jotlite PROPERTIES
        BUILD_RPATH "$ORIGIN:$ORIGIN/../lib:${JOT_FFI_LIB_DIR}"
        INSTALL_RPATH "$ORIGIN:$ORIGIN/../lib"
    )
endif()

# Copy jot_ffi shared library next to the executable after build.
add_custom_command(TARGET jotlite POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${JOT_FFI_RUNTIME_DLL}"
        "$<TARGET_FILE_DIR:jotlite>"
    COMMENT "Copying jot_ffi runtime library next to jotlite executable"
)

# Optional Qt Test suite
option(JOTLITE_BUILD_TESTS "Build Qt native unit tests" ON)
if(JOTLITE_BUILD_TESTS)
    find_package(Qt6 QUIET COMPONENTS Test)
    if(Qt6Test_FOUND)
        enable_testing()
        add_executable(jotlite_qt_tests
            tests/test_native_core.cpp
            resources/app.qrc
            src/MainWindow.h
            src/MainWindow.cpp
            ${JOTLITE_CORE_SOURCES}
            ${JOTLITE_WIDGET_SOURCES}
            ${JOTLITE_DIALOG_SOURCES}
            ${JOTLITE_PLATFORM_SOURCES}
        )
        target_include_directories(jotlite_qt_tests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
            "${JOT_FFI_INCLUDE_DIR}"
        )
        target_link_libraries(jotlite_qt_tests PRIVATE
            Qt6::Core
            Qt6::Gui
            Qt6::Widgets
            Qt6::Network
            Qt6::PrintSupport
            Qt6::Svg
            Qt6::Concurrent
            Qt6::Test
            "${JOT_FFI_IMPORT_LIB}"
        )
        if(WIN32)
            target_link_libraries(jotlite_qt_tests PRIVATE user32)
        endif()
        if(UNIX AND NOT APPLE)
            set_target_properties(jotlite_qt_tests PROPERTIES
                BUILD_RPATH "$ORIGIN:${JOT_FFI_LIB_DIR}"
            )
        endif()
        add_custom_command(TARGET jotlite_qt_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${JOT_FFI_RUNTIME_DLL}"
                "$<TARGET_FILE_DIR:jotlite_qt_tests>"
        )
        add_test(NAME jotlite_qt_tests COMMAND jotlite_qt_tests -o -,txt)
    endif()
endif()
