qt_add_executable(qmodemctl main.cpp)
target_link_libraries(qmodemctl PRIVATE qmodemcore)

include(GNUInstallDirs)
install(TARGETS qmodemctl RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
