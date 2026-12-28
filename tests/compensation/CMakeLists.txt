add_executable(test_compensation test_compensation.cpp)
target_include_directories(test_compensation PRIVATE
    "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl/ProbeControl"
    "${CMAKE_SOURCE_DIR}/src/grbl"
    "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl")
# The compensator uses the shared job rules and parsers, which need the dialects: link the
# library rather than compiling its sources one by one.
target_link_libraries(test_compensation PRIVATE QtGrbl QtGrblCommon Qt6::Qml Qt6::Test)
add_test(NAME compensation COMMAND test_compensation)
add_executable(test_arcextremes test_arcextremes.cpp)
target_link_libraries(test_arcextremes PRIVATE QtGrbl QtGrblCommon Qt6::Qml Qt6::Test)
add_test(NAME arcextremes COMMAND test_arcextremes)
