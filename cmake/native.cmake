# Included by the RD_NATIVE branch. The host supplies the f3mem shim.
# (RD_NATIVE=OFF builds the interpreter-only fallback without Taitof3Decomp.)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

get_filename_component(_rd_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
# Taitof3Decomp is a separate repository and is not part of this project's source: point RD_DECOMP_DIR at your own
# checkout (default: the optional submodule external/Taitof3Decomp). Nothing ROM-derived is stored here or shipped.
set(RD_DECOMP_DIR "${_rd_root}/external/Taitof3Decomp" CACHE PATH "Taitof3Decomp checkout used by RD_NATIVE")
if(NOT EXISTS "${RD_DECOMP_DIR}/Makefile" AND EXISTS "${_rd_root}/.gitmodules")
  find_package(Git QUIET)
  if(GIT_FOUND)
    message(STATUS "Fetching the Taitof3Decomp submodule")
    execute_process(COMMAND "${GIT_EXECUTABLE}" submodule update --init --depth 1 external/Taitof3Decomp
                    WORKING_DIRECTORY "${_rd_root}")
  endif()
endif()
if(NOT EXISTS "${RD_DECOMP_DIR}/Makefile" OR NOT EXISTS "${RD_DECOMP_DIR}/elvactr/tests/fn_auto.inc")
  message(FATAL_ERROR "RD_NATIVE=ON needs a Taitof3Decomp checkout with the elvactr sources: set "
                      "-DRD_DECOMP_DIR=<path> (or run tools/build_native.sh). Not found: ${RD_DECOMP_DIR}")
endif()
set(_rd_decomp "${RD_DECOMP_DIR}")
set(_rd_generator "${_rd_root}/tools/gen_native_table.py")
set(_rd_table "${CMAKE_CURRENT_BINARY_DIR}/generated/rd_native_table.c")

# Every translated Elevator Action Returns routine lives in elvactr/src: the
# game is 100% decompiled, so the table is the whole program and there is no
# kernel or support code shared with another game to link.
file(GLOB _rd_sources CONFIGURE_DEPENDS "${_rd_decomp}/elvactr/src/*.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${_rd_generator}"
  "${_rd_decomp}/elvactr/tests/fn_auto.inc"
  "${_rd_decomp}/elvactr/src/ea_auto.h"
  "${_rd_decomp}/work/functions.tsv"
  "${_rd_decomp}/work/not_code.tsv")

execute_process(
  COMMAND "${Python3_EXECUTABLE}" "${_rd_generator}" "${_rd_decomp}" "${_rd_table}"
  COMMAND_ERROR_IS_FATAL ANY)

add_library(rdnative STATIC "${_rd_table}" ${_rd_sources})
target_compile_features(rdnative PRIVATE c_std_11)
target_compile_options(rdnative PRIVATE -w)
target_include_directories(rdnative
  PUBLIC "${_rd_root}/src/native" "${_rd_decomp}/src/common"
  PRIVATE "${_rd_decomp}" "${_rd_decomp}/elvactr/src" "${_rd_decomp}/src/auto" "${_rd_decomp}/src/objects")
