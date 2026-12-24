add_executable(console1202_unit_tests
    unit/main.cpp
    unit/ConsoleControllerTests.cpp
    unit/ConsoleEngineTests.cpp
    unit/DspTests.cpp
    unit/FakeVoicemeeter.cpp
    unit/RackTests.cpp
    unit/RouterMixEngineTests.cpp
    unit/SceneTests.cpp
    unit/VoicemeeterBackendTests.cpp)
target_link_libraries(console1202_unit_tests PRIVATE console1202_core doctest::doctest nlohmann_json::nlohmann_json)
target_include_directories(console1202_unit_tests PRIVATE unit)
console1202_enable_warnings(console1202_unit_tests)

# Une entrée CTest par suite : elles s'exécutent en parallèle et un échec se localise d'un coup d'œil.
foreach(suite IN ITEMS scene dsp rack mix engine voicemeeter controller)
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
