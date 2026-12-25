add_executable(console1202_unit_tests
    unit/main.cpp
    unit/ConsoleControllerTests.cpp
    unit/ConsoleEngineTests.cpp
    unit/DjTests.cpp
    unit/DspTests.cpp
    unit/EqTests.cpp
    unit/FakeVoicemeeter.cpp
    unit/MediaTests.cpp
    unit/RackTests.cpp
    unit/RouterMixEngineTests.cpp
    unit/SceneTests.cpp
    unit/StudioTests.cpp
    unit/VoicemeeterBackendTests.cpp)
target_link_libraries(console1202_unit_tests PRIVATE console1202_core doctest::doctest nlohmann_json::nlohmann_json)
target_include_directories(console1202_unit_tests PRIVATE unit)
console1202_enable_warnings(console1202_unit_tests)

# Une entrée CTest par suite : elles s'exécutent en parallèle et un échec se localise d'un coup d'œil.
foreach(suite IN ITEMS scene dsp eq rack mix engine voicemeeter controller media dj studio)
    add_test(NAME unit.${suite} COMMAND console1202_unit_tests --test-suite=${suite} --no-skipped-summary)
    set_tests_properties(unit.${suite} PROPERTIES TIMEOUT 60)
endforeach()

# Tests sur de vrais serveurs audio. Chaque test démarre les siens, isolés de la session courante.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND PipeWire_FOUND)
    add_executable(console1202_linux_audio_tests integration/LinuxAudioTests.cpp)
    target_link_libraries(console1202_linux_audio_tests PRIVATE console1202_core doctest::doctest)
    target_include_directories(console1202_linux_audio_tests PRIVATE unit)
    console1202_enable_warnings(console1202_linux_audio_tests)

    find_program(DBUS_RUN_SESSION dbus-run-session)
    if(DBUS_RUN_SESSION)
        foreach(server IN ITEMS PipeWire JACK)
            add_test(NAME integration.${server} COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:console1202_linux_audio_tests> "--test-case=${server}*")
            set_tests_properties(integration.${server} PROPERTIES TIMEOUT 90)
        endforeach()
    endif()
endif()

# Hébergement VST3, avec un vrai plugin et deux plugins défaillants compilés ici.
if(CONSOLE1202_BUILD_APP)
    juce_add_plugin(Console1202TestPlugin
        FORMATS VST3
        PRODUCT_NAME "Console Test"
        COMPANY_NAME "Console 1202"
        BUNDLE_ID org.console1202.testplugin
        PLUGIN_MANUFACTURER_CODE C120
        PLUGIN_CODE Tst1)
    target_sources(Console1202TestPlugin PRIVATE plugins/TestPlugin.cpp)
    target_compile_definitions(Console1202TestPlugin PUBLIC JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(Console1202TestPlugin PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)

    if(WIN32)
        set(vst3_arch x86_64-win)
        set(vst3_suffix .vst3)
    else()
        set(vst3_arch ${CMAKE_SYSTEM_PROCESSOR}-linux)
        set(vst3_suffix .so)
    endif()
    foreach(kind IN ITEMS Crashing Hanging)
        add_library(Console1202${kind}Plugin MODULE plugins/BrokenPlugin.cpp)
        target_compile_definitions(Console1202${kind}Plugin PRIVATE C1202_HANG=$<STREQUAL:${kind},Hanging>)
        set_target_properties(Console1202${kind}Plugin PROPERTIES
            PREFIX "" OUTPUT_NAME ${kind} SUFFIX ${vst3_suffix}
            LIBRARY_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}/broken/${kind}.vst3/Contents/${vst3_arch}>")
    endforeach()

    add_executable(console1202_host_tests integration/PluginHostTests.cpp integration/AudioFileTests.cpp integration/WebFetcherTests.cpp)
    target_link_libraries(console1202_host_tests PRIVATE console1202_host doctest::doctest)
    target_compile_definitions(console1202_host_tests PRIVATE "C1202_TEST_DATA=\"${CMAKE_CURRENT_SOURCE_DIR}/data\"")
    console1202_enable_warnings(console1202_host_tests)
    add_dependencies(console1202_host_tests Console1202TestPlugin_VST3 Console1202CrashingPlugin Console1202HangingPlugin)
    target_compile_definitions(console1202_host_tests PRIVATE
        "C1202_TEST_PLUGIN=\"$<TARGET_FILE_DIR:Console1202TestPlugin_VST3>/../..\""
        "C1202_CRASHING_PLUGIN=\"${CMAKE_CURRENT_BINARY_DIR}/broken/Crashing.vst3\""
        "C1202_HANGING_PLUGIN=\"${CMAKE_CURRENT_BINARY_DIR}/broken/Hanging.vst3\"")
    add_test(NAME integration.PluginHost COMMAND console1202_host_tests)
    set_tests_properties(integration.PluginHost PROPERTIES TIMEOUT 120)
endif()
