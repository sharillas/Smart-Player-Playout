add_executable(smartplayer-watchdog WIN32 main.cpp)
target_link_libraries(smartplayer-watchdog PRIVATE smartplayer_core smartplayer_winutil)

target_sources(smartplayer-watchdog PRIVATE ${SMARTPLAYER_APP_RC})
