cmake_minimum_required(VERSION 3.21)
project(ksefstation VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Keep the KSeF Test environment out of end-user releases by default.
option(KSEF_ENABLE_TEST_SERVER "Enable KSeF Test server (api-test.ksef.mf.gov.pl)" OFF)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets PrintSupport Network Xml Qml Quick QuickControls2 Test)
find_package(OpenSSL REQUIRED)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB ksefstation_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM ksefstation_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(ksefstation_core STATIC ${ksefstation_sources})
target_include_directories(ksefstation_core PUBLIC src)
target_compile_definitions(ksefstation_core PUBLIC
  KSEF_ENABLE_TEST_SERVER=$<BOOL:${KSEF_ENABLE_TEST_SERVER}>)
target_link_libraries(ksefstation_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Widgets Qt6::PrintSupport Qt6::Network Qt6::Xml Qt6::Qml Qt6::Quick Qt6::QuickControls2
  OpenSSL::Crypto)
if(WIN32)
  target_link_libraries(ksefstation_core PUBLIC Crypt32)
endif()

if(MSVC)
  # /utf-8 is required on Windows so Polish UTF-8 string literals compile cleanly.
  target_compile_options(ksefstation_core PUBLIC /W4 /utf-8)
else()
  target_compile_options(ksefstation_core PUBLIC -Wall -Wextra)
endif()

set(ksefstation_app_sources src/main.cpp src/resources.qrc)
if(WIN32)
  list(APPEND ksefstation_app_sources share/ksefstation.rc)
endif()

add_executable(ksefstation WIN32 ${ksefstation_app_sources})
target_link_libraries(ksefstation PRIVATE ksefstation_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(ksefstation_tests tests/ksefstation_tests.cpp src/resources.qrc)
target_link_libraries(ksefstation_tests PRIVATE ksefstation_core Qt6::Test)
add_test(NAME ksefstation_tests COMMAND ksefstation_tests)
set_tests_properties(ksefstation_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# Install rules: Windows puts the binary & license into the install prefix root
# (ready for windeployqt); Linux follows GNUInstallDirs + desktop launcher.
include(GNUInstallDirs)
if(WIN32)
  install(TARGETS ksefstation RUNTIME DESTINATION .)
  install(FILES LICENSE DESTINATION .)
else()
  install(TARGETS ksefstation RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES share/ksefstation.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES share/ksefstation.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
  install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/ksefstation)
endif()
