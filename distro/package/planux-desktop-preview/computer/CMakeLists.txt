qt_add_executable(plaos-computer-view main.cpp workspace.cpp workspace.h
    ../compositor/client_keyboard.cpp ../src/desktop_input_router.cpp)
target_include_directories(plaos-computer-view PRIVATE ../src ../compositor)
target_link_libraries(plaos-computer-view PRIVATE Qt6::Quick Qt6::WaylandCompositor
    Qt6::Network wayland-server macos-window-controlsplugin)
qt_add_resources(plaos-computer-view preview PREFIX "/computer" FILES Preview.qml Notes.qml firefox-prefs.js)
install(TARGETS plaos-computer-view RUNTIME DESTINATION libexec)
install(PROGRAMS computer.py DESTINATION libexec RENAME plaos-computer)
install(PROGRAMS codex-computer DESTINATION bin)
