cmake_minimum_required(VERSION 4.2)
project(AnimationMaker LANGUAGES NONE)
# Machine locations come from CMakeUserPresets.json; the repository carries no defaults.
set(NIFSKOPE_SOURCE_DIR "" CACHE PATH "Read-only native engine source (nifskope-cli checkout)")
set(QT_BIN "" CACHE PATH "MSYS2 UCRT64 bin folder holding qmake6 and mingw32-make")
# Collision hulls use Reload Maker's concavity decomposition and ROCK's
# header-only gap partition it builds on; both are read-only sources.
set(RELOAD_MAKER_SOURCE_DIR "" CACHE PATH "Read-only Reload Maker source")
set(ROCK_SOURCE_DIR "" CACHE PATH "Read-only ROCK source")
set(INTERACTIVE_OBJECTS_SOURCE_DIR "" CACHE PATH "Read-only ROCK Interactive Objects source")
foreach(required IN ITEMS NIFSKOPE_SOURCE_DIR QT_BIN RELOAD_MAKER_SOURCE_DIR ROCK_SOURCE_DIR INTERACTIVE_OBJECTS_SOURCE_DIR)
  if(NOT ${required})
    message(FATAL_ERROR "Set ${required} in CMakeUserPresets.json")
  endif()
endforeach()
# The MSYS2 kit keeps its shell tools in <msys root>/usr/bin, two levels above the UCRT64 bin folder.
get_filename_component(MSYS_USR_BIN "${QT_BIN}/../../usr/bin" ABSOLUTE)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(STAGED "${CMAKE_BINARY_DIR}/native-engine")
set(DIST "${CMAKE_BINARY_DIR}/dist/AnimationMaker" CACHE PATH "Standalone application output directory")
file(MAKE_DIRECTORY "${CMAKE_SOURCE_DIR}/local/tmp")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/prepare_build.py" "${NIFSKOPE_SOURCE_DIR}" "${STAGED}" "${CMAKE_SOURCE_DIR}" "${RELOAD_MAKER_SOURCE_DIR}" "${ROCK_SOURCE_DIR}" "${INTERACTIVE_OBJECTS_SOURCE_DIR}" COMMAND_ERROR_IS_FATAL ANY)
add_custom_target(AnimationMaker ALL
  COMMAND "${CMAKE_COMMAND}" -E env "PATH=${QT_BIN}\;${MSYS_USR_BIN}\;$ENV{PATH}" "TEMP=${CMAKE_SOURCE_DIR}/local/tmp" "TMP=${CMAKE_SOURCE_DIR}/local/tmp" "${QT_BIN}/qmake6.exe" "${STAGED}/NifSkope.pro" "CONFIG+=release"
  COMMAND "${CMAKE_COMMAND}" -E env "PATH=${QT_BIN}\;${MSYS_USR_BIN}\;$ENV{PATH}" "TEMP=${CMAKE_SOURCE_DIR}/local/tmp" "TMP=${CMAKE_SOURCE_DIR}/local/tmp" "${QT_BIN}/mingw32-make.exe" -s -j2
  COMMAND "${CMAKE_COMMAND}" -DSTAGE_SOURCE=${STAGED}/release -DSTAGE_DESTINATION=${DIST} -P "${CMAKE_SOURCE_DIR}/cmake/StageDistribution.cmake"
  WORKING_DIRECTORY "${STAGED}" VERBATIM)
