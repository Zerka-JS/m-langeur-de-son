juce_add_gui_app(Console1202
    PRODUCT_NAME "Console1202"
    VERSION ${PROJECT_VERSION}
    BUNDLE_ID org.console1202.app)

target_sources(Console1202 PRIVATE
    Main.cpp
    ../ui/ChannelStrip.cpp
    ../ui/Controls.cpp
    ../ui/DiagnosticPanel.cpp
    ../ui/DjView.cpp
    ../ui/EffectList.cpp
    ../ui/EffectPicker.cpp
    ../ui/EqPanel.cpp
    ../ui/LatencyPanel.cpp
    ../ui/MainView.cpp
    ../ui/MasterSection.cpp
    ../ui/MediaUi.cpp
    ../ui/MixerColumn.cpp
    ../ui/MixerView.cpp
    ../ui/RackView.cpp
    ../ui/SettingsPanel.cpp
    ../ui/SideMixer.cpp
    ../ui/StudioTimeline.cpp
    ../ui/StudioTracks.cpp
    ../ui/StudioView.cpp
    ../ui/Theme.cpp
    ../ui/TrackBrowser.cpp)
target_link_libraries(Console1202 PRIVATE console1202_host)
target_compile_definitions(Console1202 PRIVATE CONSOLE1202_VERSION="${PROJECT_VERSION}")
console1202_enable_warnings(Console1202)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(GNUInstallDirs)
    install(TARGETS Console1202 RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT console1202)
    install(FILES ../../packaging/linux/console1202.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications COMPONENT console1202)
endif()
