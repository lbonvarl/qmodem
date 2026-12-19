file(GLOB_RECURSE QMODEM_CORE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/*.h)

qt_add_library(qmodemcore STATIC ${QMODEM_CORE_SOURCES})

target_include_directories(qmodemcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# Type information for Qmodem.Core (src/app/QmlTypes.h registers these classes).
qt_extract_metatypes(qmodemcore)
target_link_libraries(qmodemcore PUBLIC Qt6::Core Qt6::Network)
if(NOT WIN32)
    target_link_libraries(qmodemcore PUBLIC Qt6::DBus)
endif()
# macOS finds USB serial ports through the I/O Registry (Linux reads sysfs).
if(APPLE)
    target_link_libraries(qmodemcore PRIVATE "-framework IOKit" "-framework CoreFoundation")
endif()
# Windows reads its device tree (SetupAPI, the configuration manager), follows
# plug and unplug through CM_Register_Notification, finds the APDU bridge's
# client in the TCP table (IP Helper), and drives host data through the mobile
# broadband service (COM, mbnapi).
if(WIN32)
    target_link_libraries(qmodemcore PUBLIC setupapi cfgmgr32 iphlpapi mbnapi_uuid ole32 oleaut32)
endif()
target_compile_definitions(qmodemcore PUBLIC
    QMODEM_VERSION="${PROJECT_VERSION}${QMODEM_VERSION_SUFFIX}"
    QMODEM_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

file(GLOB QMODEM_THEME_FILES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/data/themes/*.toml)
file(GLOB QMODEM_MODEM_FILES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/data/modems/*.json)
qt_add_resources(qmodemcore "qmodem_data"
    PREFIX "/qmodem"
    BASE ${PROJECT_SOURCE_DIR}/data
    FILES
        ${PROJECT_SOURCE_DIR}/data/commands.json
        ${QMODEM_THEME_FILES}
        ${QMODEM_MODEM_FILES})
