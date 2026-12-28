project(dflight)

set(DFLIGHT_DIRS src src/light src/glow src/sky src/weather src/game)

# A plugin with a vmethod interpose must link to lua.
dfhack_plugin(dflight
    src/dflight.cpp
    src/game/conflicts.cpp
    src/game/weather_mods.cpp
    src/game/gameplay.cpp
    src/game/flames.cpp
    src/game/icons.cpp
    src/game/map_reader.cpp
    src/game/permissions.cpp
    src/glow/glow_d3d9.cpp
    src/glow/glow_sdl.cpp
    src/sky/sun_shadow_sdl.cpp
    src/weather/clouds_sdl.cpp
    src/weather/precip_sdl.cpp
    src/weather/water_sdl.cpp
    LINK_LIBRARIES lua ${CMAKE_DL_LIBS})
if(BUILD_PLUGINS)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # GNU unique statics can keep the old plugin mapped across dlclose.
        target_compile_options(dflight PRIVATE -fno-gnu-unique)
    endif()
    # SDL headers for types only; the functions are looked up at run time.
    target_include_directories(dflight PRIVATE ${DFLIGHT_DIRS} ${SDL2_INCLUDE_DIRS})
    install(FILES data/chandelier.png DESTINATION ${DFHACK_DATA_DESTINATION}/data/dflight)
    install(DIRECTORY data/icons/ DESTINATION ${DFHACK_DATA_DESTINATION}/data/dflight/icons
        FILES_MATCHING PATTERN "*.png")
    install(FILES workshop/dflight-uninstall.lua DESTINATION ${DFHACK_DATA_DESTINATION}/scripts)
endif()
