idf_component_register(
    SRCS "game_entry.c"
    PRIV_REQUIRES app_game_runtime examples_common ${RAYLIB_LITE_BOARD})
if(TARGET idf::espressif2022__raylib-lite-engine)
    idf_component_get_property(RAYLIB_LITE_ENGINE_ROOT espressif2022__raylib-lite-engine COMPONENT_DIR)
else()
    idf_component_get_property(RAYLIB_LITE_ENGINE_ROOT raylib-lite-engine COMPONENT_DIR)
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE RAYLIB_LITE_GAME_NATIVE=1)
include("${RAYLIB_LITE_ENGINE_ROOT}/tools/cmake/raylib_lite_native_assets.cmake")
raylib_lite_native_embed_assets("${CMAKE_CURRENT_LIST_DIR}/..")

# ESP-IDF hides its own and the project's paths in __FILE__ strings, but the Iris
# build wrapper and the workspace components live outside that project. Map the
# workspace root build-wide (a generator expression, so every component gets it)
# so released firmware never carries the builder's home folder. The wrapper does
# not read this project's top-level CMakeLists.txt, so this belongs here.
get_filename_component(NAME_SWARM_WORKSPACE_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
idf_build_set_property(COMPILE_OPTIONS "-ffile-prefix-map=${NAME_SWARM_WORKSPACE_ROOT}=/WORKSPACE" APPEND)
