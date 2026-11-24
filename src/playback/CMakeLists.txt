# Caminhos de reproducao do motor (renderer Direct3D 11 + descodificador de video) numa biblioteca,
# para o motor e os testes (tests/playback_tests.cpp) usarem exactamente o mesmo codigo.
# Os ficheiros continuam em src/engine; esta biblioteca lista-os por caminho.
find_package(FFmpeg REQUIRED)

add_library(smartplayer_playback STATIC
    ../engine/renderer.cpp
    ../engine/video_convert.cpp
    ../engine/hw_decode.cpp
    ../engine/hap_decoder.cpp
    ../engine/video_decoder.cpp
    ../engine/reaper.cpp
)
target_include_directories(smartplayer_playback PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../engine)
target_link_libraries(smartplayer_playback PUBLIC
    smartplayer_core
    smartplayer_winutil
    FFmpeg::avformat FFmpeg::avcodec FFmpeg::avutil FFmpeg::swscale
    d3d11 dxgi d3dcompiler)
