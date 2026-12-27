set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# PcbCam's internal headers use Clipper2 types, so these link it directly.
foreach(name geometry macroexpression aperture gerberlexer gerberparser gerberrefusals
        excellonparser boardoutline options isolation narrowgaps outlinecut ordering gcodewriter job drilltools)
    add_executable(test_pcb_${name} test_${name}.cpp)
    target_include_directories(test_pcb_${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(test_pcb_${name} PRIVATE PcbCam Clipper2 Qt6::Test)
    target_compile_definitions(test_pcb_${name} PRIVATE
        PCB_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data/pcb")
    add_test(NAME pcb_${name} COMMAND test_pcb_${name})
endforeach()

# The command-line tool as a process.
add_executable(test_pcb_cli test_cli.cpp)
target_link_libraries(test_pcb_cli PRIVATE Qt6::Test)
target_compile_definitions(test_pcb_cli PRIVATE
    PCB_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data/pcb" PCB_CLI="$<TARGET_FILE:qtgrbl-pcb>")
add_dependencies(test_pcb_cli qtgrbl-pcb)
add_test(NAME pcb_cli COMMAND test_pcb_cli)

# The generated files against the app's own G-code rules and height-map compensation.
add_executable(test_pcb_gcoderules test_gcoderules.cpp)
target_link_libraries(test_pcb_gcoderules PRIVATE PcbCam QtGrbl QtGrblCommon Qt6::Test Qt6::Qml)
target_compile_definitions(test_pcb_gcoderules PRIVATE
    PCB_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data/pcb")
add_test(NAME pcb_gcoderules COMMAND test_pcb_gcoderules)
