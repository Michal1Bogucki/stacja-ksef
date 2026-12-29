cmake_minimum_required(VERSION 3.21)
project(ksefstation LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Xml Qml Quick QuickControls2 DBus Test)
find_package(OpenSSL REQUIRED)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB ksefstation_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM ksefstation_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(ksefstation_core STATIC ${ksefstation_sources})
target_include_directories(ksefstation_core PUBLIC src)
target_link_libraries(ksefstation_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Xml Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus
  OpenSSL::Crypto)
target_compile_options(ksefstation_core PUBLIC -Wall -Wextra)

add_executable(ksefstation src/main.cpp src/resources.qrc)
target_link_libraries(ksefstation PRIVATE ksefstation_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(ksefstation_tests tests/ksefstation_tests.cpp src/resources.qrc)
target_link_libraries(ksefstation_tests PRIVATE ksefstation_core Qt6::Test)
add_test(NAME ksefstation_tests COMMAND ksefstation_tests)
set_tests_properties(ksefstation_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS ksefstation RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/ksefstation.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/ksefstation.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/ksefstation)
