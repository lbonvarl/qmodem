cmake_minimum_required(VERSION 3.21)

project(qmodem
    VERSION 2.0.0
    DESCRIPTION "Cellular modem workbench for Linux"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Network DBus Gui Qml Quick QuickControls2 ShaderTools)
qt_standard_project_setup(REQUIRES 6.5)

option(QMODEM_BUILD_TESTS "Build the test suite" ON)
# Shown after the version by the programs; empty for a release.
set(QMODEM_VERSION_SUFFIX "-dev" CACHE STRING "Suffix of the version string (\"-dev\" on development builds)")

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

add_subdirectory(src/core)
add_subdirectory(src/app)
add_subdirectory(src/cli)
add_subdirectory(tools/sim)

if(QMODEM_BUILD_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()
    add_subdirectory(tests)
endif()

include(GNUInstallDirs)
install(FILES packaging/qmodem.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(PROGRAMS packaging/qmodem-setup DESTINATION ${CMAKE_INSTALL_LIBDIR}/qmodem)
install(FILES packaging/78-qmodem.rules DESTINATION ${CMAKE_INSTALL_LIBDIR}/udev/rules.d)
install(FILES docs/man/qmodem.1 docs/man/qmodemctl.1 DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)
install(FILES README.md CHANGELOG.md docs/USER-GUIDE.md docs/DEVELOPER.md docs/MODEMS.md docs/ESIM.md docs/NORDIC.md docs/CINTERION.md docs/AT-COMMANDS.md docs/DESIGN.md
        DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(FILES tools/nordic/qmodem.conf tools/nordic/serial-modem-1.0.1-nmea.patch
        DESTINATION ${CMAKE_INSTALL_DOCDIR}/firmware/nordic)
