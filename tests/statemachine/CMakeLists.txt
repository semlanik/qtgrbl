find_package(Qt6 COMPONENTS Gui Quick REQUIRED)
add_executable(test_statemachine test_statemachine.cpp ../support/fakebackend.h)
target_include_directories(test_statemachine PRIVATE "${CMAKE_SOURCE_DIR}/src/policystatemachine"
    "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(test_statemachine PRIVATE QtGrbl QtGrblCommon PolicyStateMachine Qt6::Test Qt6::Quick)
# grblHAL's $ES reply for the settings view's layout.
target_compile_definitions(test_statemachine PRIVATE
    QTGRBL_GRBLHAL_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../data/grblhal")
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

# The Russian and German catalogues, at the path GrblLanguage loads from.
find_package(Qt6 COMPONENTS LinguistTools REQUIRED)
qt_add_lrelease(
    LRELEASE_TARGET state_test_lrelease
    TS_FILES "${CMAKE_SOURCE_DIR}/src/grbl/i18n/qtgrbl_ru.ts" "${CMAKE_SOURCE_DIR}/src/grbl/i18n/qtgrbl_de.ts"
    QM_FILES_OUTPUT_VARIABLE state_test_qm_files)
qt_add_resources(test_statemachine state_test_i18n
    PREFIX "/qtgrbl/i18n"
    BASE "${CMAKE_CURRENT_BINARY_DIR}"
    FILES ${state_test_qm_files}
)
add_dependencies(test_statemachine state_test_lrelease)

# Job recovery UI (design 2026-12-20 §6.3, §6.4): a QQmlEngine of its own.
add_executable(test_recoveryui test_recoveryui.cpp)
target_include_directories(test_recoveryui PRIVATE "${CMAKE_SOURCE_DIR}/src/policystatemachine"
    "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(test_recoveryui PRIVATE QtGrbl QtGrblCommon PolicyStateMachine Qt6::Test Qt6::Quick)
add_test(NAME recoveryui COMMAND test_recoveryui)
set_tests_properties(recoveryui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The probe dialog filled from the loaded file: a QQmlEngine of its own.
add_executable(test_probedialog test_probedialog.cpp ../support/fakebackend.h)
target_include_directories(test_probedialog PRIVATE "${CMAKE_SOURCE_DIR}/src/policystatemachine"
    "${CMAKE_CURRENT_SOURCE_DIR}/..")
# In the application's style, for the widths of its buttons.
find_package(Qt6 COMPONENTS QuickControls2 REQUIRED)
target_link_libraries(test_probedialog PRIVATE QtGrbl QtGrblCommon PolicyStateMachine
    BlueprintTheme BlueprintStyle Qt6::Test Qt6::Quick Qt6::QuickControls2)
qt_add_resources(test_probedialog probe_test_i18n
    PREFIX "/qtgrbl/i18n"
    BASE "${CMAKE_CURRENT_BINARY_DIR}"
    FILES ${state_test_qm_files}
)
add_dependencies(test_probedialog state_test_lrelease)
add_test(NAME probedialog COMMAND test_probedialog)
set_tests_properties(probedialog PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
