# God Hand (NTSC-U)

cmake_minimum_required(VERSION 3.25)
project(GodHand LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(sdk/cmake/Ps2Recomp.cmake)

file(GLOB PS2_HOST_SOURCES CONFIGURE_DEPENDS src/*/*.cpp)
list(FILTER PS2_HOST_SOURCES EXCLUDE REGEX "/src/game/")
if(ANDROID)
    # ImGui and WIC: the custom OPTIONS screen is desktop only (options_screen.cpp falls back to the game's).
    list(FILTER PS2_HOST_SOURCES EXCLUDE REGEX "/src/options/screen_draw\\.cpp$")
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS config/game.toml)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/config/game.toml)
    file(STRINGS config/game.toml GAME_PARTITIONS REGEX "^partitions *=")
    string(REGEX MATCH "[0-9]+" GAME_PARTITIONS "${GAME_PARTITIONS}")
endif()
if(NOT GAME_PARTITIONS)
    set(GAME_PARTITIONS 64)
endif()

# target = GAME_EXE in build.bat, elf = GAME_ELF in assets/
add_elf_image(GodHand SLUS_215.03 game.toml ${GAME_PARTITIONS} game)
if(ANDROID)
    return() # libmain.so is complete; movies use libmpeg2 there (PS2RECOMP_NO_FFMPEG)
endif()
set_source_files_properties(src/game/movie.cpp PROPERTIES INCLUDE_DIRECTORIES "${ffmpeg_SOURCE_DIR}/include")
foreach(lib avformat avcodec avutil swscale)
    target_link_libraries(GodHand PRIVATE "${ffmpeg_SOURCE_DIR}/lib/${lib}.lib")
endforeach()
file(GLOB AVFORMAT_DLL "${ffmpeg_SOURCE_DIR}/bin/avformat-*.dll")
add_custom_command(TARGET GodHand POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${AVFORMAT_DLL} $<TARGET_FILE_DIR:GodHand>
    # the OPTIONS screen's fonts and pictures (src/options)
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/resources $<TARGET_FILE_DIR:GodHand>/resources)
