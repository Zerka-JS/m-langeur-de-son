cmake_minimum_required(VERSION 3.24)

project(Console1202 VERSION 0.1.0 LANGUAGES C CXX)

if(NOT (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    message(FATAL_ERROR "Console 1202 ne prend en charge que Windows et Linux.")
endif()

option(CONSOLE1202_BUILD_APP       "Compiler l'application (télécharge JUCE)" ON)
option(CONSOLE1202_BUILD_TESTS     "Compiler les tests" ON)
option(CONSOLE1202_WARNINGS_AS_ERRORS "Traiter les avertissements de notre code comme des erreurs" OFF)
set(CONSOLE1202_VST2_SDK_DIR "" CACHE PATH "Dossier du SDK VST2 (facultatif, voir docs/BUILD.md)")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

include(cmake/Dependencies.cmake)
include(cmake/Warnings.cmake)

# --- Cœur : modèle, DSP, racks, routage. Aucune dépendance à JUCE. ------------------------------
add_library(console1202_core STATIC
    src/core/model/ConsoleState.cpp
    src/core/model/SceneSerializer.cpp
    src/core/dsp/ConsoleEngine.cpp
    src/core/dsp/MultiFx.cpp
    src/core/dsp/ParametricEq.cpp
    src/core/dj/DjEngine.cpp
    src/core/media/AudioAnalysis.cpp
    src/core/media/DiskRecorder.cpp
    src/core/media/WavWriter.cpp
    src/core/rack/Rack.cpp
    src/core/rack/RackSlot.cpp
    src/core/studio/StudioEngine.cpp
    src/core/studio/StudioExport.cpp
    src/core/studio/StudioProject.cpp
    src/control/AppSettings.cpp
    src/control/ConsoleController.cpp
    src/control/DjController.cpp
    src/control/HeadphoneLibrary.cpp
    src/control/MediaPool.cpp
    src/control/StudioController.cpp
    src/routing/BackendFactory.cpp
    src/routing/RouterMixEngine.cpp
    src/routing/SimulatedBackend.cpp
    # Compilé partout : sa logique est testée sous Linux avec un faux Voicemeeter.
    src/routing/voicemeeter/VmrLibraryWindows.cpp
    src/routing/voicemeeter/VoicemeeterBackend.cpp)
target_include_directories(console1202_core PUBLIC src)
target_link_libraries(console1202_core PUBLIC Threads::Threads PRIVATE nlohmann_json::nlohmann_json)
set_target_properties(console1202_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
console1202_enable_warnings(console1202_core)

if(WIN32)
    target_link_libraries(console1202_core PRIVATE advapi32)
else()
    target_sources(console1202_core PRIVATE
        src/routing/linux/JackGraph.cpp
        src/routing/linux/PipeWireGraph.cpp
        src/routing/linux/PipeWireJackBackend.cpp)
    target_link_libraries(console1202_core PRIVATE ${CMAKE_DL_LIBS})
    if(PipeWire_FOUND)
        target_link_libraries(console1202_core PRIVATE PkgConfig::PipeWire)
        target_compile_definitions(console1202_core PRIVATE C1202_HAVE_PIPEWIRE=1)
    else()
        target_compile_definitions(console1202_core PRIVATE C1202_HAVE_PIPEWIRE=0)
    endif()
endif()

if(CONSOLE1202_BUILD_APP)
    add_subdirectory(src/host)
    add_subdirectory(src/app)
endif()

if(CONSOLE1202_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
