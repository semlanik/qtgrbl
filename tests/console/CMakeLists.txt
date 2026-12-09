add_executable(test_console test_console.cpp)
target_link_libraries(test_console PRIVATE QtGrbl QtGrblCommon Qt6::Test Qt6::Qml)
add_test(NAME console COMMAND test_console)
