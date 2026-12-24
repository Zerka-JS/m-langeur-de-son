# Modules JUCE et hébergement VST, compilés une seule fois pour l'application et pour les tests.
# Le motif « bibliothèque statique + propriétés en INTERFACE » est celui de la documentation CMake de JUCE.
add_library(mixeur2027_host STATIC
    HostedPlugin.cpp
    PluginCatalog.cpp
    PluginHost.cpp
    PluginScanner.cpp
    PluginWindows.cpp)

target_link_libraries(mixeur2027_host
    PUBLIC mixeur2027_core
    PRIVATE
        juce::juce_audio_processors
        juce::juce_gui_basics
        juce::juce_recommended_config_flags)

target_compile_definitions(mixeur2027_host PUBLIC
    JUCE_PLUGINHOST_VST3=1
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
    JUCE_MODAL_LOOPS_PERMITTED=1) # sert uniquement aux tests, pour faire tourner la boucle de messages

if(MSVC)
    target_compile_options(mixeur2027_host PRIVATE /utf-8) # les avertissements de JUCE ne sont pas les nôtres
endif()

if(MIXEUR2027_VST2_SDK_DIR)
    if(NOT EXISTS "${MIXEUR2027_VST2_SDK_DIR}/pluginterfaces/vst2.x/aeffect.h")
        message(FATAL_ERROR "MIXEUR2027_VST2_SDK_DIR ne contient pas pluginterfaces/vst2.x/aeffect.h.")
    endif()
    target_include_directories(mixeur2027_host SYSTEM PRIVATE "${MIXEUR2027_VST2_SDK_DIR}")
    target_compile_definitions(mixeur2027_host PUBLIC JUCE_PLUGINHOST_VST=1)
    message(STATUS "Mixeur 2027 : VST2 et VST3")
else()
    message(STATUS "Mixeur 2027 : VST3 seul (indiquez MIXEUR2027_VST2_SDK_DIR pour ajouter VST2)")
endif()

target_include_directories(mixeur2027_host INTERFACE $<TARGET_PROPERTY:mixeur2027_host,INCLUDE_DIRECTORIES>)
target_compile_definitions(mixeur2027_host INTERFACE $<TARGET_PROPERTY:mixeur2027_host,COMPILE_DEFINITIONS>)
