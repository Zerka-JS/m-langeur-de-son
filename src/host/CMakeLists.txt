# Modules JUCE et hébergement VST, compilés une seule fois pour l'application et pour les tests.
# Le motif « bibliothèque statique + propriétés en INTERFACE » est celui de la documentation CMake de JUCE.
add_library(console1202_host STATIC
    AudioFiles.cpp
    HostedPlugin.cpp
    PluginCatalog.cpp
    PluginHost.cpp
    PluginScanner.cpp
    PluginWindows.cpp)

target_link_libraries(console1202_host
    PUBLIC console1202_core
    PRIVATE
        juce::juce_audio_formats
        juce::juce_audio_processors
        juce::juce_gui_basics
        juce::juce_recommended_config_flags)

target_compile_definitions(console1202_host PUBLIC
    JUCE_PLUGINHOST_VST3=1
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
    JUCE_MODAL_LOOPS_PERMITTED=1) # sert uniquement aux tests, pour faire tourner la boucle de messages

if(MSVC)
    target_compile_options(console1202_host PRIVATE /utf-8) # les avertissements de JUCE ne sont pas les nôtres
endif()

if(CONSOLE1202_VST2_SDK_DIR)
    if(NOT EXISTS "${CONSOLE1202_VST2_SDK_DIR}/pluginterfaces/vst2.x/aeffect.h")
        message(FATAL_ERROR "CONSOLE1202_VST2_SDK_DIR ne contient pas pluginterfaces/vst2.x/aeffect.h.")
    endif()
    target_include_directories(console1202_host SYSTEM PRIVATE "${CONSOLE1202_VST2_SDK_DIR}")
    target_compile_definitions(console1202_host PUBLIC JUCE_PLUGINHOST_VST=1)
    message(STATUS "Console 1202 : VST2 et VST3")
else()
    message(STATUS "Console 1202 : VST3 seul (indiquez CONSOLE1202_VST2_SDK_DIR pour ajouter VST2)")
endif()

target_include_directories(console1202_host INTERFACE $<TARGET_PROPERTY:console1202_host,INCLUDE_DIRECTORIES>)
target_compile_definitions(console1202_host INTERFACE $<TARGET_PROPERTY:console1202_host,COMPILE_DEFINITIONS>)
