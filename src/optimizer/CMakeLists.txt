# Processo que converte um ficheiro de video para HAP / H.264 so frames chave (fase D, "Otimizar video").
# Consola (sem janela) para o Studio ler os eventos JSON do stdout.
find_package(FFmpeg REQUIRED)

add_executable(smartplayer-optimizer main.cpp)
target_link_libraries(smartplayer-optimizer PRIVATE smartplayer_media smartplayer_core smartplayer_winutil)

# Copia as DLLs do FFmpeg para junto do executavel.
foreach(dll IN LISTS FFMPEG_DLLS)
    add_custom_command(TARGET smartplayer-optimizer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dll}" "$<TARGET_FILE_DIR:smartplayer-optimizer>")
endforeach()

target_sources(smartplayer-optimizer PRIVATE ${SMARTPLAYER_APP_RC})
