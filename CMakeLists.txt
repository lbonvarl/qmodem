cmake_minimum_required(VERSION 3.21)

project(qmodem
    VERSION 2.3.1
    DESCRIPTION "Cellular modem workbench"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Network Gui Qml Quick QuickControls2 ShaderTools)
if(NOT WIN32)
    find_package(Qt6 REQUIRED COMPONENTS DBus)
endif()
qt_standard_project_setup(REQUIRES 6.5)

option(QMODEM_BUILD_TESTS "Build the test suite" ON)
option(QMODEM_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
# Shown after the version by the programs; empty for a release.
set(QMODEM_VERSION_SUFFIX "" CACHE STRING "Suffix of the version string (\"-dev\" on development builds)")

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wno-unused-parameter)
elseif(MSVC)
    # String literals hold UTF-8 (…, °, ±). /W4 without C4100 (unreferenced parameter)
    # is the closest to the flags above. C4702 (unreachable code) comes from the code
    # generator in Qt's inline headers, where /external:W0 does not reach.
    add_compile_options(/utf-8 /W4 /wd4100 /wd4702)
endif()
if(WIN32)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

if(QMODEM_ENABLE_SANITIZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "QMODEM_ENABLE_SANITIZERS requires GCC or Clang")
    endif()
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
    add_link_options(-fsanitize=address,undefined)
endif()

# Generated QML modules go to <build>/qml (Qmodem/ next to the qmodem executable would
# collide on case-insensitive macOS disks); Qt's tools use it as their import root.
set(QT_QML_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml)

# Qt's macOS frameworks load through @rpath: an install outside a bundle keeps the Qt
# library directory (qmodem.app carries its own frameworks, see packaging/macos).
if(APPLE)
    set(CMAKE_INSTALL_RPATH_USE_LINK_PATH ON)
endif()

add_subdirectory(src/core)
add_subdirectory(src/app)
add_subdirectory(src/cli)
# qmodem-sim serves PTYs, and named pipes on Windows (serial/PipePort).
add_subdirectory(tools/sim)

if(QMODEM_BUILD_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()
    add_subdirectory(tests)
endif()

include(GNUInstallDirs)
if(UNIX)
    install(FILES packaging/qmodem.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(DIRECTORY data/icons/hicolor DESTINATION ${CMAKE_INSTALL_DATADIR}/icons)
    install(FILES data/icons/qmodem.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
    install(PROGRAMS packaging/qmodem-setup DESTINATION ${CMAKE_INSTALL_LIBDIR}/qmodem)
    install(FILES packaging/78-qmodem.rules DESTINATION ${CMAKE_INSTALL_LIBDIR}/udev/rules.d)
    install(FILES docs/man/qmodem.1 docs/man/qmodemctl.1 DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)
endif()
install(FILES README.md CHANGELOG.md docs/USER-GUIDE.md docs/DEVELOPER.md docs/MODEMS.md docs/ESIM.md docs/NORDIC.md docs/CINTERION.md docs/AT-COMMANDS.md docs/DESIGN.md
        docs/MACOS.md docs/WINDOWS.md data/fonts/FontAwesome-OFL.txt
        LICENSE CONTRIBUTING.md
        DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(FILES tools/nordic/qmodem.conf tools/nordic/serial-modem-1.0.1-nmea.patch
        DESTINATION ${CMAKE_INSTALL_DOCDIR}/firmware/nordic)
install(PROGRAMS tools/nordic/build.sh DESTINATION ${CMAKE_INSTALL_DOCDIR}/firmware/nordic)
