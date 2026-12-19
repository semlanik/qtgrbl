find_package(Qt6 COMPONENTS Gui SerialPort REQUIRED)
add_executable(test_backend test_backend.cpp ../support/fakebackend.h)
target_include_directories(test_backend PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(test_backend PRIVATE QtGrbl QtGrblCommon Qt6::Test Qt6::Qml Qt6::Gui
    Qt6::SerialPort)
# The leak scan reads the engine's sources.
get_filename_component(QTGRBL_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
target_compile_definitions(test_backend PRIVATE QTGRBL_SOURCE_DIR="${QTGRBL_SOURCE_DIR}")
add_test(NAME backend COMMAND test_backend)
set_tests_properties(backend PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
