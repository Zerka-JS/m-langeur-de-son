# Modules JUCE et hébergement VST, compilés une seule fois pour l'application et pour les tests.
# Le motif « bibliothèque statique + propriétés en INTERFACE » est celui de la documentation CMake de JUCE.
add_library(mixeur2027_host STATIC
    AudioFiles.cpp
    HostedPlugin.cpp
    PluginCatalog.cpp
    PluginHost.cpp
    PluginScanner.cpp
    PluginWindows.cpp
    WebFetcher.cpp)

target_link_libraries(mixeur2027_host
    PUBLIC mixeur2027_core
    PRIVATE
        juce::juce_audio_formats
        juce::juce_audio_processors
        juce::juce_gui_basics
        juce::juce_recommended_config_flags)

# Téléchargements : Windows a ce qu'il faut ; sous Linux, JUCE passe par libcurl, chargée à l'exécution.
set(use_curl 0)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_path(CURL_INCLUDE_DIR curl/curl.h)
    if(CURL_INCLUDE_DIR)
        set(use_curl 1)
        target_include_directories(mixeur2027_host SYSTEM PRIVATE "${CURL_INCLUDE_DIR}")
    else()
        message(WARNING "curl/curl.h introuvable : la recherche de casques sera indisponible. Installez libcurl4-openssl-dev (Debian/Ubuntu) ou libcurl-devel (Fedora).")
    endif()
endif()

# Ne sert qu'à compiler juce_core, ici : les programmes JUCE ont déjà leur propre valeur.
target_compile_definitions(mixeur2027_host PRIVATE JUCE_USE_CURL=${use_curl} JUCE_LOAD_CURL_SYMBOLS_LAZILY=1)
target_compile_definitions(mixeur2027_host PUBLIC
    JUCE_PLUGINHOST_VST3=1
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
target_compile_definitions(mixeur2027_host INTERFACE $<FILTER:$<TARGET_PROPERTY:mixeur2027_host,COMPILE_DEFINITIONS>,EXCLUDE,JUCE_USE_CURL>)
