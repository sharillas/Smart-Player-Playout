# Biblioteca de interface do Studio: tema e widgets desenhados a mao.
# Fica separada do executavel para poder ser testada sem ecra (tests/ui_tests.cpp).
qt_add_library(smartplayer_ui STATIC
    check_report.cpp
    check_report.h
    theme.cpp
    theme.h
    stage_button.cpp
    stage_button.h
    panic_button.cpp
    panic_button.h
    hardware_meter.cpp
    hardware_meter.h
    time_band.cpp
    time_band.h
    end_behavior_bar.cpp
    end_behavior_bar.h
    stage_actions_bar.cpp
    stage_actions_bar.h
    show_playlist.cpp
    show_playlist.h
    show_mapping.cpp
    show_mapping.h
    side_drawer.cpp
    side_drawer.h
)
target_include_directories(smartplayer_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(smartplayer_ui PUBLIC Qt6::Widgets smartplayer_core)
