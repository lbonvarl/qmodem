qt_add_executable(qmodem-sim main.cpp)
target_link_libraries(qmodem-sim PRIVATE Qt6::Core util)
