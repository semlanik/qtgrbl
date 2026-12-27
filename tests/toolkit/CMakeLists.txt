find_package(Qt6 COMPONENTS Gui Quick REQUIRED)

# The user's tools: values and limits, their file, the list, and the dialog with the drawing.
foreach(name tool toolfile toolkit dialog)
    add_executable(test_toolkit_${name} test_${name}.cpp)
    target_link_libraries(test_toolkit_${name} PRIVATE QtGrbl QtGrblCommon Qt6::Test Qt6::Quick)
    add_test(NAME toolkit_${name} COMMAND test_toolkit_${name})
    set_tests_properties(toolkit_${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endforeach()
