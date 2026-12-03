find_package(Qt6 REQUIRED COMPONENTS GuiPrivate WaylandClient WaylandClientPrivate)
find_library(PLANUX_PAM_LIB pam REQUIRED)

add_library(planux-session-lock MODULE session-lock.cpp)
set_target_properties(planux-session-lock PROPERTIES AUTOMOC ON)
target_link_libraries(planux-session-lock PRIVATE
    Qt6::GuiPrivate Qt6::WaylandClientPrivate ${PLANUX_PAM_LIB})
qt6_generate_wayland_protocol_client_sources(planux-session-lock PRIVATE_CODE
    FILES "${PLANUX_WAYLAND_PROTOCOLS_DIR}/staging/ext-session-lock/ext-session-lock-v1.xml")
install(TARGETS planux-session-lock LIBRARY DESTINATION lib/qt6/plugins/wayland-shell-integration)
