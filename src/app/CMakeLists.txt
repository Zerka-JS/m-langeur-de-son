juce_add_gui_app(Mixeur2027
    PRODUCT_NAME "Mixeur 2027"
    ICON_BIG   "${PROJECT_SOURCE_DIR}/assets/logo-512.png"
    ICON_SMALL "${PROJECT_SOURCE_DIR}/assets/logo-32.png" # dessin simplifié pour 16 et 32 pixels
    VERSION ${PROJECT_VERSION}
    BUNDLE_ID org.mixeur2027.app)
set_target_properties(Mixeur2027 PROPERTIES OUTPUT_NAME Mixeur2027) # nom du fichier sans espace

juce_add_binary_data(mixeur2027_assets NAMESPACE assets HEADER_NAME Assets.h
    SOURCES "${PROJECT_SOURCE_DIR}/assets/logo.svg" "${PROJECT_SOURCE_DIR}/assets/logo-512.png")

target_sources(Mixeur2027 PRIVATE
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
target_link_libraries(Mixeur2027 PRIVATE mixeur2027_host mixeur2027_assets)
target_compile_definitions(Mixeur2027 PRIVATE MIXEUR2027_VERSION="${PROJECT_VERSION}")
mixeur2027_enable_warnings(Mixeur2027)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(GNUInstallDirs)
    install(TARGETS Mixeur2027 RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT mixeur2027)
    install(FILES ../../packaging/linux/mixeur2027.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications COMPONENT mixeur2027)
    install(FILES ../../assets/logo.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
            RENAME mixeur2027.svg COMPONENT mixeur2027)
endif()
