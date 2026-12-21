# Job recovery (design: docs/superpowers/orchestrator/2026-12-20-job-recovery).
find_package(Qt6 COMPONENTS Gui REQUIRED)
foreach(name checkpoint modalstate resumeplan recoveryfacade)
    add_executable(test_${name} test_${name}.cpp)
    target_link_libraries(test_${name} PRIVATE QtGrbl QtGrblCommon Qt6::Test Qt6::Qml Qt6::Gui)
    add_test(NAME jobrecovery_${name} COMMAND test_${name})
    set_tests_properties(jobrecovery_${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endforeach()
# The engine cases drive GrblEngine through the fake backend (a QObject: AUTOMOC needs it).
target_sources(test_recoveryfacade PRIVATE ../support/fakebackend.h)
