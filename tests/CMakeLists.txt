add_executable(smartplayer_core_tests core_tests.cpp)
target_link_libraries(smartplayer_core_tests PRIVATE smartplayer_core)
add_test(NAME core COMMAND smartplayer_core_tests)

# Testes da interface (widgets desenhados a mao): sem ecra, plataforma "offscreen".
if(TARGET smartplayer_ui)
    find_package(Qt6 6.5 QUIET COMPONENTS Widgets)
    add_executable(smartplayer_ui_tests ui_tests.cpp)
    target_link_libraries(smartplayer_ui_tests PRIVATE smartplayer_ui Qt6::Widgets)
    add_test(NAME ui COMMAND smartplayer_ui_tests)
    # O plugin "offscreen" vive na instalacao do Qt, nao ao lado dos testes.
    get_filename_component(SMARTPLAYER_QT_PLATFORMS "${Qt6_DIR}/../../../plugins/platforms" ABSOLUTE)
    set_tests_properties(ui PROPERTIES
        TIMEOUT 60
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORM_PLUGIN_PATH=${SMARTPLAYER_QT_PLATFORMS}")
endif()

# Testes dos caminhos de reproducao do motor (renderer + descodificador; precisam de Direct3D 11).
# Sem dispositivo D3D11 dizem "sem GPU" e passam. Clips minusculos, nunca 4K.
if(WIN32 AND SMARTPLAYER_BUILD_ENGINE)
    add_executable(smartplayer_playback_tests playback_tests.cpp)
    target_link_libraries(smartplayer_playback_tests PRIVATE smartplayer_playback)
    target_compile_definitions(smartplayer_playback_tests PRIVATE
        SMARTPLAYER_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
    add_test(NAME playback COMMAND smartplayer_playback_tests)
    set_tests_properties(playback PROPERTIES TIMEOUT 120)
    foreach(dll IN LISTS FFMPEG_DLLS)
        add_custom_command(TARGET smartplayer_playback_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dll}" "$<TARGET_FILE_DIR:smartplayer_playback_tests>")
    endforeach()
endif()

# Testes da analise de media (precisam do FFmpeg). Ficheiros de teste minusculos em tests/fixtures.
if(TARGET smartplayer_media)
    add_executable(smartplayer_media_tests media_tests.cpp)
    target_link_libraries(smartplayer_media_tests PRIVATE smartplayer_media)
    target_compile_definitions(smartplayer_media_tests PRIVATE
        SMARTPLAYER_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
        SMARTPLAYER_NOTCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/NotchLC"
        SMARTPLAYER_CLIENT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/client")
    if(TARGET smartplayer_winutil)
        target_link_libraries(smartplayer_media_tests PRIVATE smartplayer_winutil)
        target_compile_definitions(smartplayer_media_tests PRIVATE SMARTPLAYER_HAVE_WINUTIL)
    endif()
    # O processo que converte (fase D): os testes lancam-no e leem os eventos JSON.
    if(TARGET smartplayer-optimizer)
        target_compile_definitions(smartplayer_media_tests PRIVATE
            SMARTPLAYER_OPTIMIZER_EXE="$<TARGET_FILE:smartplayer-optimizer>")
        add_dependencies(smartplayer_media_tests smartplayer-optimizer)
    endif()
    add_test(NAME media COMMAND smartplayer_media_tests)
    set_tests_properties(media PROPERTIES TIMEOUT 120)
    # As DLLs do FFmpeg ficam junto do executavel (o motor pode nao estar a ser compilado).
    foreach(dll IN LISTS FFMPEG_DLLS)
        add_custom_command(TARGET smartplayer_media_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dll}" "$<TARGET_FILE_DIR:smartplayer_media_tests>")
    endforeach()
endif()

# Janela "Otimizar video" do Studio (fase D): analisa e converte de verdade, offscreen, com o otimizador real.
if(TARGET smartplayer_media AND TARGET smartplayer-optimizer AND DEFINED SMARTPLAYER_QT_PLATFORMS)
    add_executable(smartplayer_optimize_ui_tests optimize_dialog_tests.cpp
        ${CMAKE_SOURCE_DIR}/src/studio/optimize_dialog.cpp ${CMAKE_SOURCE_DIR}/src/studio/optimize_dialog.h)
    set_target_properties(smartplayer_optimize_ui_tests PROPERTIES AUTOMOC ON)
    target_include_directories(smartplayer_optimize_ui_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/studio)
    target_link_libraries(smartplayer_optimize_ui_tests PRIVATE smartplayer_media Qt6::Widgets)
    target_compile_definitions(smartplayer_optimize_ui_tests PRIVATE
        SMARTPLAYER_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
    add_dependencies(smartplayer_optimize_ui_tests smartplayer-optimizer)
    add_test(NAME optimize_ui COMMAND smartplayer_optimize_ui_tests)
    set_tests_properties(optimize_ui PROPERTIES
        TIMEOUT 240
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORM_PLUGIN_PATH=${SMARTPLAYER_QT_PLATFORMS}")
    foreach(dll IN LISTS FFMPEG_DLLS)
        add_custom_command(TARGET smartplayer_optimize_ui_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dll}" "$<TARGET_FILE_DIR:smartplayer_optimize_ui_tests>")
    endforeach()
endif()
