add_executable(test_response test_response.cpp)
target_link_libraries(test_response PRIVATE QtGrbl QtGrblCommon Qt6::Test Qt6::Qml)
add_test(NAME response COMMAND test_response)
