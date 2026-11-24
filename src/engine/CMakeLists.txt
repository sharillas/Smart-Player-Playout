find_package(FFmpeg REQUIRED)

add_executable(smartplayer-engine WIN32
    main.cpp
    engine_app.cpp
    output_window.cpp
    audio_decoder.cpp
    audio_output.cpp
    cue_player.cpp
    ipc_server.cpp
    api_server.cpp
    ndi_output.cpp
)
target_link_libraries(smartplayer-engine PRIVATE
    smartplayer_playback
    smartplayer_core
    smartplayer_winutil
    FFmpeg::avformat FFmpeg::avcodec FFmpeg::avutil FFmpeg::swscale FFmpeg::swresample
    d3d11 dxgi d3dcompiler winmm ole32 avrt ws2_32)

# Copia as DLLs do FFmpeg para junto do executável.
foreach(dll IN LISTS FFMPEG_DLLS)
    add_custom_command(TARGET smartplayer-engine POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dll}" "$<TARGET_FILE_DIR:smartplayer-engine>")
endforeach()
# d3dcompiler_47.dll faz parte do Windows 10/11; não é preciso distribuir.

target_sources(smartplayer-engine PRIVATE ${SMARTPLAYER_APP_RC})
