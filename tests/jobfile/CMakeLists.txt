add_executable(test_jobfile test_jobfile.cpp)
target_link_libraries(test_jobfile PRIVATE QtGrbl QtGrblCommon Qt6::Test Qt6::Qml)
add_test(NAME jobfile COMMAND test_jobfile)
