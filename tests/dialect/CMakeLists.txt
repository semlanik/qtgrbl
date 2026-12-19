add_executable(test_dialect test_dialect.cpp)
target_include_directories(test_dialect PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
# Transcripts of $I, $ES, $EG, $EA and $EE replies.
target_compile_definitions(test_dialect PRIVATE
    QTGRBL_DIALECT_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../data/grblhal")
target_link_libraries(test_dialect PRIVATE QtGrbl QtGrblCommon Qt6::Test Qt6::Qml)
add_test(NAME dialect COMMAND test_dialect)
set_tests_properties(dialect PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
