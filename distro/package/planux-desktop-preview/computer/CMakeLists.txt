find_package(Qt6 REQUIRED COMPONENTS OpenGL)
qt_add_executable(plaos-computer-view main.cpp workspace.cpp workspace.h guest_gpu.cpp guest_gpu.h
    "${PLAOS_DESKTOP_SOURCE_DIR}/compositor/client_keyboard.cpp"
    "${PLAOS_DESKTOP_SOURCE_DIR}/src/desktop_input_router.cpp")
target_include_directories(plaos-computer-view PRIVATE
    "${PLAOS_DESKTOP_SOURCE_DIR}/src" "${PLAOS_DESKTOP_SOURCE_DIR}/compositor")
target_link_libraries(plaos-computer-view PRIVATE Qt6::Quick Qt6::WaylandCompositor
    Qt6::Network Qt6::DBus Qt6::OpenGL EGL wayland-server desktop-wayland-pointer plaos-window-controlsplugin)
qt_add_resources(plaos-computer-view preview PREFIX "/computer" OPTIONS --no-zstd FILES Preview.qml Notes.qml plafox-prefs.js)
install(TARGETS plaos-computer-view RUNTIME DESTINATION libexec)
install(PROGRAMS computer.py DESTINATION libexec RENAME plaos-computer)
install(PROGRAMS plaagent-computer DESTINATION bin)
install(PROGRAMS browser-host DESTINATION libexec RENAME planux-browser-host)
install(FILES planux.browser.json DESTINATION lib/mozilla/native-messaging-hosts)
