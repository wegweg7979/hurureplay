cmake_minimum_required(VERSION 3.21)
project(hurureplay LANGUAGES CXX)

# The version lives in the spec, and the binary reads it from there: two places
# would drift, and the published 0.1.1 reported 0.1.0 because they did.
file(STRINGS "${CMAKE_SOURCE_DIR}/rpm/hurureplay.spec" hurureplay_spec_version REGEX "^Version:")
string(REGEX REPLACE "^Version:[ \t]+" "" HURUREPLAY_VERSION "${hurureplay_spec_version}")
# (applied to the executable below, where the target exists)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# No Network: everything the app needs is a local process (the replay command and
# rpm-ostree) and files on disk.
find_package(Qt6 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Test)

# Everything but main.cpp goes into a static library so the tests link the exact
# code the window runs.
file(GLOB hurureplay_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM hurureplay_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(hurureplay_core STATIC ${hurureplay_sources})
target_include_directories(hurureplay_core PUBLIC src)
target_link_libraries(hurureplay_core PUBLIC Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2)
target_compile_options(hurureplay_core PUBLIC -Wall -Wextra)

qt_add_executable(hurureplay src/main.cpp)
target_link_libraries(hurureplay PRIVATE hurureplay_core)
target_compile_definitions(hurureplay PRIVATE HURUREPLAY_VERSION="${HURUREPLAY_VERSION}")

# `cmake --install` used to be a no-op (the spec hand-installed everything).
# The QML module is compiled into the binary, so the target plus the desktop
# files and icon are the whole install.
include(GNUInstallDirs)
install(TARGETS hurureplay RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES pkgbuild/hurureplay.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES pkgbuild/hurureplay.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES pkgbuild/hurureplay-autostart.desktop
        DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}/xdg/autostart)

set(hurureplay_qml_files
  Main.qml
  PayloadRow.qml
  FlagRow.qml
  ActionButton.qml
  FlatpaksPage.qml
  WhatsNewPage.qml)
set(hurureplay_qml_sources "")
foreach(qml IN LISTS hurureplay_qml_files)
  set_source_files_properties(src/${qml} PROPERTIES QT_RESOURCE_ALIAS ${qml})
  list(APPEND hurureplay_qml_sources src/${qml})
endforeach()
qt_add_qml_module(hurureplay
  URI hurureplay
  VERSION 1.0
  RESOURCE_PREFIX /qt/qml
  # Not the build root: the executable lands there, and this directory would
  # collide with it.
  OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/qml/hurureplay
  QML_FILES ${hurureplay_qml_sources})

enable_testing()
add_executable(hurureplay_tests tests/hurureplay_tests.cpp)
target_link_libraries(hurureplay_tests PRIVATE hurureplay_core Qt6::Test)
add_test(NAME hurureplay_tests COMMAND hurureplay_tests)
# Headless by property, not by whoever runs it: mock has no platform plugin, so an
# unset QT_QPA_PLATFORM aborts the test binary with no useful message. This is what
# makes %ctest in the spec a real gate.
set_tests_properties(hurureplay_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
