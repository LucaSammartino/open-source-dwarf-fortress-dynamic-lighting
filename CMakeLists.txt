project(dflight)

# A plugin with a vmethod interpose must link to lua.
dfhack_plugin(dflight dflight.cpp clouds_sdl.cpp gameplay.cpp glow_d3d9.cpp glow_sdl.cpp
    icons.cpp precip_sdl.cpp sun_shadow_sdl.cpp water_sdl.cpp
    LINK_LIBRARIES lua ${CMAKE_DL_LIBS})
if(BUILD_PLUGINS)
    # SDL headers for types only; the functions are looked up at run time.
    target_include_directories(dflight PRIVATE ${SDL2_INCLUDE_DIRS})
    install(FILES data/chandelier.png DESTINATION ${DFHACK_DATA_DESTINATION}/data/dflight)
    install(DIRECTORY data/icons/ DESTINATION ${DFHACK_DATA_DESTINATION}/data/dflight/icons
        FILES_MATCHING PATTERN "*.png")
endif()
