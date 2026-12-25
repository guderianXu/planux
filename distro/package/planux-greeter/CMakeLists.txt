cmake_minimum_required(VERSION 3.16)
project(planux-greeter LANGUAGES C CXX)

find_package(Qt6 6.12 REQUIRED COMPONENTS Quick Svg)
set(PLAOS_GREETER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../3rdparty/plaos/linux-desktop/greeter-compositor"
    CACHE PATH "Plaos login compositor source directory")
add_subdirectory("${PLAOS_GREETER_DIR}" greeter-compositor)
find_library(PAM_LIBRARY pam REQUIRED)
find_library(FDISK_LIBRARY fdisk REQUIRED)
add_executable(planux-gpt-edit gpt-edit.c)
target_link_libraries(planux-gpt-edit PRIVATE ${FDISK_LIBRARY})
install(TARGETS planux-gpt-edit RUNTIME DESTINATION libexec)

add_executable(planux-boot-splash boot-splash.cpp boot-scene.cpp)
target_link_libraries(planux-boot-splash PRIVATE Qt6::Svg)
install(TARGETS planux-boot-splash RUNTIME DESTINATION libexec)
install(FILES boot-mark.svg DESTINATION share/planux)

add_executable(planux-greeter-broker greeter-broker.c)
target_link_libraries(planux-greeter-broker PRIVATE ${PAM_LIBRARY})

qt_add_executable(planux-greeter-ui main.cpp)
set_target_properties(planux-greeter-ui PROPERTIES AUTOMOC ON)
target_link_libraries(planux-greeter-ui PRIVATE Qt6::Quick)
qt_add_resources(planux-greeter-ui screen PREFIX "/greeter" FILES
    Greeter.qml Installer.qml boot-mark.svg moonlake.png install-drive.svg try-desktop.svg)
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
