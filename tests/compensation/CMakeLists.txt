set(compensation_source_dir "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl/ProbeControl")
add_executable(test_compensation test_compensation.cpp
    "${compensation_source_dir}/grblheightmap.cpp"
    "${compensation_source_dir}/grblmachinesnapshot.cpp"
)
# testsupport.h references the controller for scan fixtures; compensation does
# not instantiate it, so no controller object code is needed here.
target_sources(test_compensation PRIVATE "${compensation_source_dir}/grblgcodecompensator.cpp"
    "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl/machine/grblparsers.cpp") # jobLineRefused()
target_include_directories(test_compensation PRIVATE "${compensation_source_dir}"
    "${CMAKE_SOURCE_DIR}/src/grbl" # qtgrblcommon.h (header-only helpers)
    "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl") # grblresponse.h
target_link_libraries(test_compensation PRIVATE Qt6::Qml Qt6::Test)
add_test(NAME compensation COMMAND test_compensation)
