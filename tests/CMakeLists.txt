# Pruebas del núcleo (no requieren Qt).
add_executable(adza_core_tests
    test_main.cpp
    test_geometry.cpp
    test_gerber.cpp
    test_excellon.cpp
    test_classifier.cpp
    test_machine.cpp
    test_tools_board.cpp
    test_cam.cpp
    test_post.cpp
    test_sim.cpp
    test_calib.cpp
    test_grbl.cpp
    test_doubleside.cpp
    test_sections.cpp
)
target_include_directories(adza_core_tests PRIVATE ${PROJECT_SOURCE_DIR}/external/doctest)
target_link_libraries(adza_core_tests PRIVATE adza_core)
target_compile_definitions(adza_core_tests PRIVATE ADZA_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
add_test(NAME core COMMAND adza_core_tests)

# Pruebas de los servicios de la aplicación (requieren Qt Core).
if(ADZA_BUILD_APP)
    add_executable(adza_app_tests
        test_main.cpp
        test_app_services.cpp
    )
    target_include_directories(adza_app_tests PRIVATE ${PROJECT_SOURCE_DIR}/external/doctest)
    target_link_libraries(adza_app_tests PRIVATE adza_app_services)
    target_compile_definitions(adza_app_tests PRIVATE ADZA_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
    add_test(NAME app_services COMMAND adza_app_tests)
    set_tests_properties(app_services PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # Enlace con GRBL (Etapa G): emulador por bytes y puerto serie (pseudoterminal en Linux)
    add_executable(adza_link_tests test_grbl_link.cpp)
    target_include_directories(adza_link_tests PRIVATE ${PROJECT_SOURCE_DIR}/external/doctest)
    target_link_libraries(adza_link_tests PRIVATE adza_app_services)
    if(UNIX AND NOT APPLE)
        target_link_libraries(adza_link_tests PRIVATE util)
    endif()
    add_test(NAME grbl_link COMMAND adza_link_tests)
    set_tests_properties(grbl_link PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # Pruebas de interfaz (sin pantalla: plataforma offscreen)
    add_executable(adza_ui_tests test_ui.cpp)
    target_include_directories(adza_ui_tests PRIVATE ${PROJECT_SOURCE_DIR}/external/doctest)
    target_link_libraries(adza_ui_tests PRIVATE adza_app_ui)
    add_test(NAME ui COMMAND adza_ui_tests)
    set_tests_properties(ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
