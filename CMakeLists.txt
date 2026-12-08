project(dflight)

# A plugin with a vmethod interpose must link to lua.
dfhack_plugin(dflight dflight.cpp glow_d3d9.cpp LINK_LIBRARIES lua)
if(BUILD_PLUGINS)
    # SDL headers for types only; the functions are looked up at run time.
    target_include_directories(dflight PRIVATE ${SDL2_INCLUDE_DIRS})
endif()
