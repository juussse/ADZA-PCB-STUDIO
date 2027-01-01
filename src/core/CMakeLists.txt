# Núcleo de Adza PCB Studio: C++17 puro, sin Qt.
add_library(adza_core STATIC
    Diagnostics.h
    geometry/Geometry.h            geometry/Geometry.cpp
    gerber/GerberLayer.h           gerber/GerberParser.cpp
    gerber/ApertureMacro.h         gerber/ApertureMacro.cpp
    excellon/DrillLayer.h          excellon/ExcellonParser.cpp
    layers/LayerClassifier.h       layers/LayerClassifier.cpp
    machine/MachineProfile.h       machine/MachineProfile.cpp
    machine/GrblCommands.h         machine/GrblCommands.cpp
    tools/Tool.h                   tools/Tool.cpp
    board/BoardSetup.h             board/BoardSetup.cpp
    board/Placement.h              board/Placement.cpp
    board/Fiducials.h              board/Fiducials.cpp
    board/WorkMaterial.h           board/WorkMaterial.cpp
    cam/Toolpath.h                 cam/Toolpath.cpp
    cam/Operation.h                cam/Operations.cpp
    cam/GrblPost.h                 cam/GrblPost.cpp
    gcode/GcodeProgram.h           gcode/GcodeProgram.cpp
    gcode/StandardJob.h            gcode/StandardJob.cpp
    gcode/Tabs.h                   gcode/Tabs.cpp
    gcode/Transform.h              gcode/Transform.cpp
    sim/MaterialSim.h              sim/MaterialSim.cpp
    sim/VirtualCnc.h               sim/VirtualCnc.cpp
    calib/Calibration.h            calib/Calibration.cpp
    calib/ProbeRoutines.h          calib/ProbeRoutines.cpp
    calib/Sections.h               calib/Sections.cpp
    calib/GcodeCorrector.h         calib/GcodeCorrector.cpp
    calib/DoubleSide.h             calib/DoubleSide.cpp
    grbl/GrblProtocol.h            grbl/GrblProtocol.cpp
    grbl/GrblStreamer.h            grbl/GrblStreamer.cpp
    grbl/GrblEmulator.h            grbl/GrblEmulator.cpp
)
target_include_directories(adza_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(adza_core PUBLIC clipper2)
target_compile_features(adza_core PUBLIC cxx_std_17)
if(NOT MSVC)
    target_compile_options(adza_core PRIVATE -Wall -Wextra)
endif()
