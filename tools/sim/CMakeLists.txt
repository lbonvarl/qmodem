qt_add_executable(qmodem-sim main.cpp)
target_link_libraries(qmodem-sim PRIVATE qmodemcore util)
qt_add_resources(qmodem-sim "sim_data" PREFIX "/sim" FILES wp76.at els61.at eg91.at)
