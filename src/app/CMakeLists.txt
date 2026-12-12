# Servicios de la aplicación (Qt Core/Gui, sin widgets): reutilizables y probados.
add_library(adza_app_services STATIC
    services/ArchiveReader.h        services/ArchiveReader.cpp
    services/ImportService.h        services/ImportService.cpp
    services/MachineProfileStore.h  services/MachineProfileStore.cpp
    services/ProjectModel.h         services/ProjectModel.cpp
    services/ProjectFile.h          services/ProjectFile.cpp
    services/UndoHistory.h          services/UndoHistory.cpp
    services/ToolLibraryStore.h     services/ToolLibraryStore.cpp
    services/CamContextBuilder.h    services/CamContextBuilder.cpp
    services/ToolpathGraphics.h     services/ToolpathGraphics.cpp
    services/GcodeExport.h          services/GcodeExport.cpp
    services/MachineLink.h          services/MachineLink.cpp
    services/JobSender.h            services/JobSender.cpp
    services/GrblLink.h             services/GrblLink.cpp
    services/JogController.h        services/JogController.cpp
    services/HeightMapHistory.h     services/HeightMapHistory.cpp
    services/UsageLog.h             services/UsageLog.cpp
    services/RecentProjects.h       services/RecentProjects.cpp
    services/Updater.h              services/Updater.cpp
)
target_include_directories(adza_app_services PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(adza_app_services PUBLIC adza_core miniz Qt6::Core Qt6::Gui)
# Conexión serie con la CNC (Etapa G): Qt Serial Port es opcional. Sin él, la
# aplicación compila igual, pero solo puede usar la máquina simulada y el emulador.
if(TARGET Qt6::SerialPort)
    target_link_libraries(adza_app_services PUBLIC Qt6::SerialPort)
    target_compile_definitions(adza_app_services PUBLIC ADZA_HAVE_SERIALPORT)
endif()
# Actualizaciones desde GitHub (Qt Network, opcional: sin él solo no se puede descargar)
if(TARGET Qt6::Network)
    target_link_libraries(adza_app_services PUBLIC Qt6::Network)
    target_compile_definitions(adza_app_services PUBLIC ADZA_HAVE_NETWORK)
endif()
set_target_properties(adza_app_services PROPERTIES AUTOMOC ON)

# Interfaz (widgets), separada del ejecutable para poder probarla.
add_library(adza_app_ui STATIC
    ui/MainWindow.h            ui/MainWindow.cpp
    ui/PcbViewer.h             ui/PcbViewer.cpp
    ui/ViewerTiles.h           ui/ViewerTiles.cpp
    ui/LayerPanel.h            ui/LayerPanel.cpp
    ui/MessagesPanel.h         ui/MessagesPanel.cpp
    ui/MachineProfileDialog.h  ui/MachineProfileDialog.cpp
    ui/CenterFrameTool.h       ui/CenterFrameTool.cpp
    ui/BoardSetupPanel.h       ui/BoardSetupPanel.cpp
    ui/MaterialPanel.h         ui/MaterialPanel.cpp
    ui/GcodeJobPanel.h         ui/GcodeJobPanel.cpp
    ui/SectionPanel.h          ui/SectionPanel.cpp
    ui/PcbViewer3D.h           ui/PcbViewer3D.cpp
    ui/ViewCube.h              ui/ViewCube.cpp
    ui/Render3D.h              ui/Render3D.cpp
    ui/ReliefRender.h          ui/ReliefRender.cpp
    ui/ToolLibraryDialog.h     ui/ToolLibraryDialog.cpp
    ui/DesignTransformPanel.h  ui/DesignTransformPanel.cpp
    ui/OperationEditor.h       ui/OperationEditor.cpp
    ui/OperationsPage.h        ui/OperationsPage.cpp
    ui/GcodeExportDialog.h     ui/GcodeExportDialog.cpp
    ui/SimulationView.h        ui/SimulationView.cpp
    ui/SimulationPage.h        ui/SimulationPage.cpp
    ui/CalibrationPage.h       ui/CalibrationPage.cpp
    ui/CncPage.h               ui/CncPage.cpp
    ui/SafetyDialogs.h         ui/SafetyDialogs.cpp
    ui/ToolChangeDialog.h      ui/ToolChangeDialog.cpp
    ui/Theme.h                 ui/Theme.cpp
    ui/Controls.h              ui/Controls.cpp
    ui/SendJobDialog.h         ui/SendJobDialog.cpp
    ui/Icons.h                 ui/Icons.cpp
    ui/GrblSettingsDialog.h    ui/GrblSettingsDialog.cpp
    ui/JogKeysDialog.h         ui/JogKeysDialog.cpp
    ui/FlipDialog.h            ui/FlipDialog.cpp
    ui/FiducialEditor.h        ui/FiducialEditor.cpp
    ui/Notifications.h         ui/Notifications.cpp
    ui/UsageMonitor.h          ui/UsageMonitor.cpp
    ui/kit/CommandRegistry.h   ui/kit/CommandRegistry.cpp
    ui/kit/Fields.h            ui/kit/Fields.cpp
    ui/kit/ViewBar.h           ui/kit/ViewBar.cpp
    ui/kit/ShortcutsDialog.h   ui/kit/ShortcutsDialog.cpp
    ui/kit/ErrorReportDialog.h ui/kit/ErrorReportDialog.cpp
    ui/kit/NavigatorPanel.h    ui/kit/NavigatorPanel.cpp
    ui/kit/Ribbon.h            ui/kit/Ribbon.cpp
    ui/HomePage.h              ui/HomePage.cpp
    ui/UpdateDialog.h          ui/UpdateDialog.cpp
)
target_link_libraries(adza_app_ui PUBLIC adza_app_services Qt6::Widgets Qt6::Concurrent)
target_compile_definitions(adza_app_ui PRIVATE ADZA_VERSION="${PROJECT_VERSION}")
set_target_properties(adza_app_ui PROPERTIES AUTOMOC ON)
# Dibujo de la placa y de la simulación: bucles por píxel y por celda que sin
# optimizar (Debug) van varias veces más lentos. Se optimizan también en Debug.
if(ADZA_OPTIMIZE_CORE_IN_DEBUG AND NOT MSVC)
    set_source_files_properties(ui/ViewerTiles.cpp ui/SimulationView.cpp ui/Render3D.cpp ui/ReliefRender.cpp ui/PcbViewer3D.cpp
        PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
endif()

# Ejecutable
qt_add_executable(Adza_pcb_studio main.cpp)
target_link_libraries(Adza_pcb_studio PRIVATE adza_app_ui)
target_compile_definitions(Adza_pcb_studio PRIVATE ADZA_VERSION="${PROJECT_VERSION}")
set_target_properties(Adza_pcb_studio PROPERTIES
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
)

include(GNUInstallDirs)
install(TARGETS Adza_pcb_studio
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
