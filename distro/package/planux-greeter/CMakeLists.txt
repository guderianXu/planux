cmake_minimum_required(VERSION 3.16)
project(planux-greeter LANGUAGES C CXX)

find_package(Qt6 6.12 REQUIRED COMPONENTS Quick Svg)
if(NOT DEFINED PLAOS_GREETER_DIR)
    set(PLAOS_GREETER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../3rdparty/plaos/linux-desktop/greeter-compositor")
endif()
add_subdirectory("${PLAOS_GREETER_DIR}" greeter-compositor)
find_library(PAM_LIBRARY pam REQUIRED)
find_library(FDISK_LIBRARY fdisk REQUIRED)
add_executable(planux-gpt-edit gpt-edit.c)
target_link_libraries(planux-gpt-edit PRIVATE ${FDISK_LIBRARY})
install(TARGETS planux-gpt-edit RUNTIME DESTINATION libexec)

add_executable(planux-boot-splash boot-splash.cpp boot-scene.cpp)
target_link_libraries(planux-boot-splash PRIVATE Qt6::Svg)
install(TARGETS planux-boot-splash RUNTIME DESTINATION libexec)
set(boot_mark boot-mark.svg)
if(PLAOS_BUILD_GREETER_TESTS)
    # Source-tree builds share Planux headers and generate resources inside
    # the desktop build directory, leaving both checkouts untouched.
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(boot_mark "${CMAKE_CURRENT_BINARY_DIR}/boot-mark.svg")
    set(moonveil "${PLANUX_DESKTOP_PACKAGE}/assets/moonveil/Moonveil-Intro.svg")
    add_custom_command(OUTPUT "${boot_mark}"
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/boot-mark.py" "${moonveil}" "${boot_mark}"
        DEPENDS boot-mark.py "${moonveil}" VERBATIM)
    set_source_files_properties("${boot_mark}" PROPERTIES QT_RESOURCE_ALIAS "boot-mark.svg")
endif()
install(FILES "${boot_mark}" DESTINATION share/planux)

add_executable(planux-greeter-broker greeter-broker.c)
if(PLAOS_BUILD_GREETER_TESTS)
    target_include_directories(planux-greeter-broker PRIVATE "${PLANUX_DISTRO_DIR}/src")
endif()
target_link_libraries(planux-greeter-broker PRIVATE ${PAM_LIBRARY})

qt_add_executable(planux-greeter-ui main.cpp)
set_target_properties(planux-greeter-ui PROPERTIES AUTOMOC ON)
target_link_libraries(planux-greeter-ui PRIVATE Qt6::Quick)
qt_add_resources(planux-greeter-ui screen PREFIX "/greeter" FILES
    Greeter.qml Installer.qml "${boot_mark}" moonlake.png install-drive.svg try-desktop.svg)
install(FILES installer.py DESTINATION libexec RENAME planux-installer)

install(TARGETS planux-greeter-broker planux-greeter-ui RUNTIME DESTINATION libexec)
install(PROGRAMS planux-greeter DESTINATION libexec)

option(PLANUX_TEST_GREETER "Build an isolated login display test" OFF)
if(PLANUX_TEST_GREETER)
    enable_testing()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    find_package(Qt6 REQUIRED COMPONENTS Test WaylandCompositor)
    add_executable(greeter-display-test "${PLAOS_GREETER_DIR}/main.cpp" tests/display.cpp)
    target_link_libraries(greeter-display-test PRIVATE Qt6::Quick Qt6::WaylandCompositor Qt6::Test)
    add_test(NAME login-display COMMAND Python3::Interpreter
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/display.py" "${CMAKE_CURRENT_BINARY_DIR}")
endif()
