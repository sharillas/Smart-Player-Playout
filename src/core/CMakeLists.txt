# Núcleo portátil: sem Windows, sem Qt. Partilhado por motor, watchdog e Studio.
add_library(smartplayer_core STATIC
    api_codec.cpp
    api_state.cpp
    atomic_file.cpp
    autostart_task.cpp
    countdown.cpp
    hap_format.cpp
    cue_end.cpp
    engine_config.cpp
    hold_fade.cpp
    layer_props.cpp
    log.cpp
    loudness.cpp
    mapping.cpp
    media_model.cpp
    meter.cpp
    optimize_plan.cpp
    optimize_rules.cpp
    optimized_media.cpp
    osc.cpp
    output_placement.cpp
    outputs_overview.cpp
    paths.cpp
    pixel_format.cpp
    playback_policy.cpp
    project.cpp
    protocol.cpp
    show_state.cpp
    snappy.cpp
    startup.cpp
    time_state.cpp
    verdict.cpp
    version.cpp
)
target_include_directories(smartplayer_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(smartplayer_core PUBLIC nlohmann_json::nlohmann_json)
