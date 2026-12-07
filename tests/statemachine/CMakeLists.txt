find_package(Qt6 COMPONENTS Gui Quick REQUIRED)
add_executable(test_statemachine test_statemachine.cpp)
target_include_directories(test_statemachine PRIVATE "${CMAKE_SOURCE_DIR}/src/policystatemachine")
target_link_libraries(test_statemachine PRIVATE QtGrbl QtGrblCommon PolicyStateMachine Qt6::Test Qt6::Quick)
add_test(NAME statemachine COMMAND test_statemachine)
set_tests_properties(statemachine PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

qt_add_resources(test_statemachine state_test_assets
    PREFIX "/qtgrbl"
    BASE "${CMAKE_SOURCE_DIR}/src/grbl"
    FILES
        "${CMAKE_SOURCE_DIR}/src/grbl/fonts/DSEG14.ttf"
        "${CMAKE_SOURCE_DIR}/src/grbl/res/jog-up-48.png"
        "${CMAKE_SOURCE_DIR}/src/grbl/res/jog-down-48.png"
        "${CMAKE_SOURCE_DIR}/src/grbl/res/jog-left-48.png"
        "${CMAKE_SOURCE_DIR}/src/grbl/res/jog-right-48.png"
        "${CMAKE_SOURCE_DIR}/src/grbl/res/x-y-axis-48.png"
        "${CMAKE_SOURCE_DIR}/src/grbl/res/z-axis-48.png"
)
