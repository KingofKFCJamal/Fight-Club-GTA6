cmake_minimum_required(VERSION 3.21)
project(FightClub CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
# Static CRT: no VC++ redist needed on the player's PC (same choice ViceHook makes).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(FightClub SHARED src/fightclub.cpp)
target_include_directories(FightClub PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/vendor/inc)
target_link_libraries(FightClub PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/vendor/lib/ViceHook.lib)
target_compile_options(FightClub PRIVATE /W4 /permissive- /EHa)
set_target_properties(FightClub PROPERTIES OUTPUT_NAME "FightClub" SUFFIX ".asi")
