cmake_minimum_required(VERSION 3.25)
project(Dweep CXX C)

# x86recomp: a copy of MacNativeGames' windows_games/ra2/third_party/x86recomp
# (upstream 1c90fe3 plus that project's changes), patched here where Dweep
# needs more of Win32.
set(X86RECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/x86recomp" CACHE PATH "")
set(CMAKE_LINK_DEPENDS_NO_SHARED ON)
enable_testing()
add_subdirectory("${X86RECOMP_DIR}" x86recomp)

set(GAME_DIR "${CMAKE_CURRENT_SOURCE_DIR}/game/install" CACHE PATH "")

# The lifted Dweep.exe, generated from the player's own file (git-ignored).
set(DWEEP_GENERATED "${CMAKE_CURRENT_SOURCE_DIR}/game/generated/dweep" CACHE PATH "")
recomp_add_lifted(dweep_lifted "${DWEEP_GENERATED}")
if(NOT TARGET dweep_lifted)
  message(STATUS "no lifted code in ${DWEEP_GENERATED}: building x86recomp only")
  return()
endif()

add_executable(dweep src/main.cpp $<TARGET_OBJECTS:dweep_lifted>)
target_compile_features(dweep PRIVATE cxx_std_20)
target_include_directories(dweep PRIVATE "${X86RECOMP_DIR}/src")
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
  target_compile_definitions(dweep PRIVATE DWEEP_DEFAULT_GAME_DIR="${GAME_DIR}")
endif()
# Dweep.exe imports DDRAW (DirectDrawCreate) and DSOUND (#1).
recomp_link_hle(dweep recomp_runtime recomp_d3d7 recomp_dsound)

# iOS: an app bundle (scripts/ios/build_ipa.sh configures this build and
# copies the game files into it).
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  set(DWEEP_BUNDLE_ID "local.xdweep.dweep" CACHE STRING "iOS bundle identifier")
  set_target_properties(dweep PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/src/ios/Info.plist.in"
    MACOSX_BUNDLE_GUI_IDENTIFIER "${DWEEP_BUNDLE_ID}"
    MACOSX_BUNDLE_BUNDLE_NAME "Dweep Gold"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "0.1"
    MACOSX_BUNDLE_BUNDLE_VERSION "1")
endif()
