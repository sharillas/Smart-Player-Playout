# Utilitários só-Windows partilhados pelo motor e pelo watchdog.
add_library(smartplayer_winutil STATIC crash_handler.cpp displays.cpp gpus.cpp machine_probe.cpp process_tuning.cpp)
target_include_directories(smartplayer_winutil PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(smartplayer_winutil PUBLIC smartplayer_core dbghelp dxgi d3d11 dxguid advapi32 user32)
