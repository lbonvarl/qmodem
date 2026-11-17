function(qmodem_test name)
    qt_add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE qmodemcore Qt6::Test)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
endfunction()

qmodem_test(tst_parsers)
qmodem_test(tst_nmea)
qmodem_test(tst_euicc)
qmodem_test(tst_toml)
qmodem_test(tst_paths)
qmodem_test(tst_redact)
qmodem_test(tst_library)
qmodem_test(tst_system)
qmodem_test(tst_sierra)
qmodem_test(tst_cinterion)
qmodem_test(tst_eg91)
target_include_directories(tst_sierra PRIVATE ${PROJECT_SOURCE_DIR}/tools/sim)
target_include_directories(tst_cinterion PRIVATE ${PROJECT_SOURCE_DIR}/tools/sim)
target_include_directories(tst_eg91 PRIVATE ${PROJECT_SOURCE_DIR}/tools/sim)
qmodem_test(tst_esim)

# Suites that drive PTYs or qmodem-sim (PTYs too). Windows has neither until the
# simulator serves named pipes (docs/WINDOWS-PORT.md, phase 4): build them there then.
# tst_esim runs on Windows and skips its cases that need qmodem-sim.
if(NOT WIN32)
    qmodem_test(tst_pty)
    qmodem_test(tst_atengine)
    qmodem_test(tst_cmux)
    qmodem_test(tst_session)
    qmodem_test(tst_nordic)
    add_dependencies(tst_nordic qmodem-sim qmodemctl)
    target_compile_definitions(tst_nordic PRIVATE QMODEM_SIM_PATH="$<TARGET_FILE:qmodem-sim>" QMODEM_CTL_PATH="$<TARGET_FILE:qmodemctl>")
    add_dependencies(tst_session qmodem-sim)
    target_compile_definitions(tst_session PRIVATE QMODEM_SIM_PATH="$<TARGET_FILE:qmodem-sim>")
    add_dependencies(tst_esim qmodem-sim)
    target_compile_definitions(tst_esim PRIVATE QMODEM_SIM_PATH="$<TARGET_FILE:qmodem-sim>")
else()
    # The Win32 SerialPort backend against a named pipe server, and discovery from
    # Windows' device tree.
    qmodem_test(tst_serialport)
    qmodem_test(tst_windiscovery)
endif()

# Theme lives in the app; its reload policy is tested without the QML engine.
qmodem_test(tst_theme)
target_sources(tst_theme PRIVATE ${PROJECT_SOURCE_DIR}/src/app/Theme.cpp ${PROJECT_SOURCE_DIR}/src/app/Theme.h)
target_include_directories(tst_theme PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
target_link_libraries(tst_theme PRIVATE Qt6::Gui)
set_tests_properties(tst_theme PROPERTIES ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1;QT_QPA_PLATFORM=offscreen")

# tools/screenshots.sh drives qmodem-sim: on Windows from phase 4 (see above). There,
# find_program may also find WSL's bash before Git's.
if(NOT WIN32)
    find_program(QMODEM_BASH_EXECUTABLE bash REQUIRED)
    add_test(NAME tst_screenshots COMMAND ${QMODEM_BASH_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tst_screenshots.sh)
    set_tests_properties(tst_screenshots PROPERTIES TIMEOUT 30)
endif()
