# Qmodem.Core: the C++ types QML uses (App, Theme, charts), declared at build time
# so qmllint and qmlcachegen check and compile every binding against them.
qt_add_library(qmodemui STATIC
    AppContext.cpp AppContext.h
    Theme.cpp Theme.h
    LineChart.cpp LineChart.h
    SkyPlot.cpp SkyPlot.h
    QmlTypes.cpp QmlTypes.h
)
qt_add_qml_module(qmodemui
    URI Qmodem.Core
    VERSION 1.0
    DEPENDENCIES QtQuick
)
target_include_directories(qmodemui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(qmodemui PUBLIC
    qmodemcore
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick)

qt_add_executable(qmodem
    main.cpp
    TileNetwork.cpp TileNetwork.h
)

file(GLOB QMODEM_QML_FILES CONFIGURE_DEPENDS
    RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
    qml/*.qml qml/components/*.qml qml/pages/*.qml)

set_source_files_properties(qml/Fmt.qml qml/Icons.qml qml/Ui.qml
    PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

# Components and pages live in sub-directories but are types of the one module.
foreach(file IN LISTS QMODEM_QML_FILES)
    get_filename_component(name ${file} NAME)
    set_source_files_properties(${file} PROPERTIES QT_RESOURCE_ALIAS ${name})
endforeach()

qt_add_qml_module(qmodem
    URI Qmodem
    VERSION 1.0
    QML_FILES ${QMODEM_QML_FILES}
    DEPENDENCIES Qmodem.Core
)

# Icon fallback where no Nerd Font is installed (see Theme.cpp).
qt_add_resources(qmodem "qmodem_fonts"
    PREFIX "/qmodem"
    BASE ${PROJECT_SOURCE_DIR}/data
    FILES ${PROJECT_SOURCE_DIR}/data/fonts/fontawesome-webfont.ttf
)

# The window icon; desktop entries name the installed one (Icon=qmodem).
qt_add_resources(qmodem "qmodem_icons"
    PREFIX "/qmodem"
    BASE ${PROJECT_SOURCE_DIR}/data
    FILES
        ${PROJECT_SOURCE_DIR}/data/icons/hicolor/16x16/apps/qmodem.png
        ${PROJECT_SOURCE_DIR}/data/icons/hicolor/22x22/apps/qmodem.png
        ${PROJECT_SOURCE_DIR}/data/icons/hicolor/24x24/apps/qmodem.png
        ${PROJECT_SOURCE_DIR}/data/icons/hicolor/32x32/apps/qmodem.png
        ${PROJECT_SOURCE_DIR}/data/icons/hicolor/48x48/apps/qmodem.png
        ${PROJECT_SOURCE_DIR}/data/icons/hicolor/64x64/apps/qmodem.png
        ${PROJECT_SOURCE_DIR}/data/icons/hicolor/128x128/apps/qmodem.png
        ${PROJECT_SOURCE_DIR}/data/icons/hicolor/256x256/apps/qmodem.png
)

qt_add_shaders(qmodem "qmodem_shaders"
    PREFIX "/qmodem"
    FILES shaders/maptint.frag
)

target_link_libraries(qmodem PRIVATE
    qmodemui
    qmodemuiplugin
    qmodemcore
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2)

set_target_properties(qmodem PROPERTIES
    WIN32_EXECUTABLE OFF
    MACOSX_BUNDLE OFF)
# The executable's icon in Explorer.
if(WIN32)
    target_sources(qmodem PRIVATE ${PROJECT_SOURCE_DIR}/packaging/windows/qmodem.rc)
endif()

include(GNUInstallDirs)
install(TARGETS qmodem RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
