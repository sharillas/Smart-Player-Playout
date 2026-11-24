# Analise de ficheiros de media com FFmpeg (portatil entre maquinas; sem Qt, sem Windows).
find_package(FFmpeg REQUIRED)

add_library(smartplayer_media STATIC
    analyze.cpp
    check_service.cpp
    decode_test.cpp
    optimize_run.cpp
)
target_include_directories(smartplayer_media PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(smartplayer_media
    PUBLIC smartplayer_core
    PRIVATE FFmpeg::avformat FFmpeg::avcodec FFmpeg::avutil FFmpeg::swscale FFmpeg::swresample)
# A sondagem da maquina (GPUs, descodificacao por hardware, disco) so existe no Windows.
if(WIN32)
    target_link_libraries(smartplayer_media PUBLIC smartplayer_winutil)
endif()
