# Copyright (c) 2026 Greg
cmake_minimum_required(VERSION 3.21)
project(pcmx LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Concurrent Test)
find_package(PkgConfig REQUIRED)
pkg_check_modules(TAGLIB REQUIRED IMPORTED_TARGET taglib)

# Всё, кроме main.cpp, общее для приложения и тестов: каждый исходник
# компилируется один раз, и новый файл в src/ не требует строки здесь.
file(GLOB pcmx_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM pcmx_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(pcmx_core STATIC ${pcmx_sources})
target_include_directories(pcmx_core PUBLIC src)
target_link_libraries(pcmx_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus Qt6::Concurrent
  PkgConfig::TAGLIB)
target_compile_options(pcmx_core PUBLIC -Wall -Wextra)

add_executable(pcmx src/main.cpp src/resources.qrc)
target_link_libraries(pcmx PRIVATE pcmx_core)

# Тесты загружают настоящий Main.qml, поэтому в них тоже есть ресурсы.
enable_testing()
add_executable(pcmx_tests tests/pcmx_tests.cpp src/resources.qrc)
target_link_libraries(pcmx_tests PRIVATE pcmx_core Qt6::Test)
add_test(NAME pcmx_tests COMMAND pcmx_tests)
set_tests_properties(pcmx_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` кладёт приложение в лаунчер до
# упаковки; пакет устанавливает те же файлы в /usr.
include(GNUInstallDirs)
install(TARGETS pcmx RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/pcmx.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/pcmx.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/pcmx)
