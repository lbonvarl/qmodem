qt_add_executable(qmodem
    main.cpp
    AppContext.cpp AppContext.h
    Theme.cpp Theme.h
    LineChart.cpp LineChart.h
    SkyPlot.cpp SkyPlot.h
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
)

# Icon fallback where no Nerd Font is installed (see Theme.cpp).
qt_add_resources(qmodem "qmodem_fonts"
    PREFIX "/qmodem"
    BASE ${PROJECT_SOURCE_DIR}/data
    FILES ${PROJECT_SOURCE_DIR}/data/fonts/fontawesome-webfont.ttf
)

qt_add_shaders(qmodem "qmodem_shaders"
    PREFIX "/qmodem"
    FILES shaders/maptint.frag
)

target_link_libraries(qmodem PRIVATE
    qmodemcore
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2)

set_target_properties(qmodem PROPERTIES
    WIN32_EXECUTABLE OFF
    MACOSX_BUNDLE OFF)

include(GNUInstallDirs)
install(TARGETS qmodem RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
