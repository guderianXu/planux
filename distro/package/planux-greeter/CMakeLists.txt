cmake_minimum_required(VERSION 3.16)
project(planux-greeter LANGUAGES C CXX)

find_package(Qt6 6.12 REQUIRED COMPONENTS Quick)
find_library(PAM_LIBRARY pam REQUIRED)

add_executable(planux-greeter-broker greeter-broker.c)
target_link_libraries(planux-greeter-broker PRIVATE ${PAM_LIBRARY})

qt_add_executable(planux-greeter-ui main.cpp)
set_target_properties(planux-greeter-ui PROPERTIES AUTOMOC ON)
target_link_libraries(planux-greeter-ui PRIVATE Qt6::Quick)
qt_add_resources(planux-greeter-ui screen PREFIX "/greeter" FILES Greeter.qml)

install(TARGETS planux-greeter-broker planux-greeter-ui RUNTIME DESTINATION libexec)
install(PROGRAMS planux-greeter DESTINATION libexec)
