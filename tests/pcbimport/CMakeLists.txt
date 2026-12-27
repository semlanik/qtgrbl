find_package(Qt6 COMPONENTS Gui Quick REQUIRED)

# The import dialog: its controller, and the dialog itself over a fake engine.
foreach(name controller dialog tools)
    add_executable(test_pcbimport_${name} test_${name}.cpp)
    target_include_directories(test_pcbimport_${name} PRIVATE
        "${CMAKE_SOURCE_DIR}/src/policystatemachine")
    target_link_libraries(test_pcbimport_${name} PRIVATE QtGrbl QtGrblCommon PcbCam
        PolicyStateMachine Qt6::Test Qt6::Quick)
    target_compile_definitions(test_pcbimport_${name} PRIVATE
        PCB_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data/pcb")
    add_test(NAME pcbimport_${name} COMMAND test_pcbimport_${name})
    set_tests_properties(pcbimport_${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endforeach()
