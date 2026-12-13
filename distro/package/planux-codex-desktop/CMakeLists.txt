cmake_minimum_required(VERSION 3.21)
project(planux-codex-desktop LANGUAGES CXX)
find_package(Qt6 6.4 REQUIRED COMPONENTS Quick QuickControls2 Network DBus)
set(PLANUX_QT_COMMON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../qt-common" CACHE PATH "Shared Planux Qt interfaces")
if(NOT TARGET Planux::FileDialogs)
    add_subdirectory("${PLANUX_QT_COMMON_DIR}" qt-common EXCLUDE_FROM_ALL)
endif()
find_package(PkgConfig REQUIRED)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0)
find_library(WEBP_LIBRARY webp REQUIRED)
set(PLAOS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../3rdparty/plaos/linux-desktop"
    CACHE PATH "Pinned Plaos source directory")
set(CODEX_PROGRAM "/usr/bin/codex" CACHE FILEPATH "Packaged Codex command")
set(PLAOS_MCP_PROGRAM "/usr/libexec/plaos-computer" CACHE FILEPATH "Plaos stdio server")
set(CODEX_WEB_DIR "${CMAKE_INSTALL_PREFIX}/libexec/planux-codex-web" CACHE PATH "Private web companion files")
qt_add_executable(planux-codex main.cpp webbridge.h services.h photos.h ${PLAOS_DIR}/src/desktop_input_router.cpp)
target_compile_features(planux-codex PRIVATE cxx_std_17)
set_target_properties(planux-codex PROPERTIES AUTOMOC ON)
target_include_directories(planux-codex PRIVATE ${PLAOS_DIR}/src)
target_compile_definitions(planux-codex PRIVATE CODEX_WEB_DIR="${CODEX_WEB_DIR}" CODEX_PROGRAM="${CODEX_PROGRAM}"
    PLAOS_MCP_PROGRAM="${PLAOS_MCP_PROGRAM}")
target_link_libraries(planux-codex PRIVATE PkgConfig::GIO Planux::FileDialogs Planux::Finder Qt6::Quick Qt6::QuickControls2 Qt6::Network ${WEBP_LIBRARY})
set_source_files_properties(${PLAOS_DIR}/qml/shared/WindowControls.qml
    PROPERTIES QT_RESOURCE_ALIAS WindowControls.qml)
qt_add_resources(planux-codex desktop PREFIX "/codex"
    FILES Main.qml Client.qml Icon.qml Tool.qml WebPanel.qml WebSession.qml Providers.qml planux-codex.svg
          Preferences.qml ComposerMenu.qml AccessPicker.qml Quota.qml UsageMeter.qml Appearance.qml AppearancePanel.qml SettingRow.qml SettingField.qml SettingGroup.qml Hint.qml
          PhotoStrip.qml PhotoViewer.qml ProjectHistory.qml SidebarState.qml ActivityLog.qml ActivityGroup.qml
          ${PLAOS_DIR}/qml/shared/WindowControls.qml)
install(TARGETS planux-codex RUNTIME DESTINATION libexec)
install(PROGRAMS planux-codex-launch DESTINATION bin RENAME planux-codex)
install(FILES web/server.py web/index.html web/app.js web/style.css planux-codex.svg
        DESTINATION libexec/planux-codex-web)
install(FILES planux-codex.desktop DESTINATION share/applications)
install(FILES planux-codex.svg DESTINATION share/icons/hicolor/scalable/apps)
