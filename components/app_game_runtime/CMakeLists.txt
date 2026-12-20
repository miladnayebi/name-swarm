idf_component_register(SRCS "app_game_runtime.c" "game_view.c" "game_view_share.c" "share_service.c" "dot_draw.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "private"
    REQUIRES examples_common
    PRIV_REQUIRES app_game app_share_media app_share_port raylib-lite-engine)
target_compile_definitions(${COMPONENT_LIB} PRIVATE RAYLIB_LITE_GAME_NATIVE=1)
