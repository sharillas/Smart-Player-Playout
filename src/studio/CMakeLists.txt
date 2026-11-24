find_package(Qt6 6.5 QUIET COMPONENTS Widgets Network LinguistTools)
if(NOT Qt6_FOUND)
    message(WARNING "Qt 6 não encontrado: o Smart Player Studio não vai ser compilado. "
                    "Defina CMAKE_PREFIX_PATH para a instalação do Qt (ex. C:/Qt/6.8.3/msvc2022_64).")
    return()
endif()

qt_standard_project_setup()
add_subdirectory(ui)

qt_add_executable(smartplayer-studio WIN32
    main.cpp
    main_window.cpp
    main_window.h
    engine_client.cpp
    engine_client.h
    settings_dialog.cpp
    settings_dialog.h
    update_checker.cpp
    update_checker.h
    update_dialog.cpp
    update_dialog.h
    app_info.h
    autostart.cpp
    autostart.h
    prefs.h
    outputs_dialog.cpp
    outputs_dialog.h
    media_cache.cpp
    media_cache.h
    preview_widget.cpp
    preview_widget.h
    playlist_view.cpp
    playlist_view.h
    inspector_panel.cpp
    inspector_panel.h
    waveform_view.cpp
    waveform_view.h
    osc_server.cpp
    osc_server.h
    system_stats.cpp
    system_stats.h
    show_view.cpp
    show_view.h
)
target_link_libraries(smartplayer-studio PRIVATE smartplayer_ui smartplayer_core Qt6::Widgets Qt6::Network)
if(WIN32)
    target_sources(smartplayer-studio PRIVATE ${SMARTPLAYER_APP_RC})
    # Mesma deteção de ecrãs que o motor (ids iguais: "\\.\DISPLAY2").
    target_link_libraries(smartplayer-studio PRIVATE smartplayer_winutil)
endif()

# Logótipo (ícone da janela e Definições → Sobre).
qt_add_resources(smartplayer-studio "branding"
    PREFIX "/branding"
    BASE "${CMAKE_SOURCE_DIR}/assets/logo"
    FILES "${CMAKE_SOURCE_DIR}/assets/logo/smartplayer-icon-256.png" "${CMAKE_SOURCE_DIR}/assets/logo/smartplayer-logo.png")

# Verificar ficheiros ("Check file..."): analise + teste de descodificacao no computador.
if(TARGET smartplayer_media)
    target_sources(smartplayer-studio PRIVATE check_file_dialog.cpp check_file_dialog.h optimize_dialog.cpp optimize_dialog.h)
    target_link_libraries(smartplayer-studio PRIVATE smartplayer_media)
    target_compile_definitions(smartplayer-studio PRIVATE SMARTPLAYER_HAVE_MEDIA_CHECK)
endif()

# Miniaturas e duração das media: o Studio usa as mesmas DLLs do FFmpeg que o motor.
find_package(FFmpeg QUIET)
if(FFmpeg_FOUND)
    target_link_libraries(smartplayer-studio PRIVATE FFmpeg::avformat FFmpeg::avcodec FFmpeg::avutil FFmpeg::swscale FFmpeg::swresample)
    target_compile_definitions(smartplayer-studio PRIVATE SMARTPLAYER_HAVE_FFMPEG)
endif()

# PT e EN: o código-fonte está em inglês; a tradução portuguesa fica em pt_PT.ts.
# Regra do projecto: qualquer texto novo na interface tem de ser traduzido aqui.
# A biblioteca smartplayer_ui (src/studio/ui) tem texto traduzivel proprio: entra no lupdate.
file(GLOB SMARTPLAYER_UI_TR_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/ui/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/ui/*.h")
qt_add_translations(smartplayer-studio
    TS_FILES translations/smartplayer_studio_pt_PT.ts
    SOURCES ${SMARTPLAYER_UI_TR_SOURCES}
    RESOURCE_PREFIX "/i18n"
    LUPDATE_OPTIONS -no-obsolete)
