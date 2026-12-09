cmake_minimum_required(VERSION 3.21)
project(Breath_Of_Fire_Dragon_Quarter_Recomp LANGUAGES CXX)

# Breath of Fire: Dragon Quarter (NTSC-U, SLUS-20499) on BozoEngine: the game's EE code recompiled by bozo-recomp, every library and kernel
# call answered natively by the engine's runtime. No PS2 hardware model.
# The ELF comes from the player's own disc (scripts/extract_iso.sh puts it in game/).
#
# Laid out as Onimusha_Recomp's (the same Capcom libraries): the resident image prepared at configure time, the
# externals from the ELF's symbols and the port's overrides, bozo-recomp's translation, the port's runtime.

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

set(BOFDQ_GAME_DIR "${CMAKE_SOURCE_DIR}/game" CACHE PATH "User-owned extracted disc files")
set(BOFDQ_ISO "${CMAKE_SOURCE_DIR}/Breath of Fire - Dragon Quarter (USA).iso" CACHE FILEPATH "User-owned NTSC-U disc image")
if(NOT EXISTS "${BOFDQ_ISO}")
  # (The runners take --iso too; without an image they stop at once: the game reads its data through the disc.)
  message(WARNING "${BOFDQ_ISO}: no disc image there; the runners will need --iso FILE (or set -DBOFDQ_ISO=FILE)")
endif()
# BozoEngine: the release cmake/bozo_engine.json pins, fetched into BozoEngine/ (cmake/bozo_engine_fetch.cmake), unless
# BOZO_ENGINE_DIR names another tree (development: a BozoEngine checkout).
set(BOZO_ENGINE_DIR "" CACHE PATH "BozoEngine's source tree (default: the release cmake/bozo_engine.json pins, in BozoEngine/)")
if(NOT BOZO_ENGINE_DIR OR BOZO_ENGINE_DIR STREQUAL "${CMAKE_SOURCE_DIR}/BozoEngine")
  include("${CMAKE_SOURCE_DIR}/cmake/bozo_engine_fetch.cmake")
  set(BOZO_ENGINE_DIR "${bozo_engine_tree}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/cmake/bozo_engine.json")
endif()
option(BOFDQ_WINDOW "Build the SDL3 native game window (bofdq) next to bofdq-headless" ON)
option(BOFDQ_GUI_SUBSYSTEM "bofdq.exe without a console window (the release's build, tools/bofdq_build.py)" OFF)
set(BOZO_APP ${BOFDQ_WINDOW} CACHE BOOL "" FORCE)
set(BOZO_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
# FFmpeg: the movies' MPEG-2 (BozoEngine's libmpeg). The minimal static build of scripts/build_ffmpeg.sh, handed to
# BozoEngine as BOZO_FFMPEG_ROOT.
set(BOFDQ_FFMPEG_ROOT "${CMAKE_SOURCE_DIR}/build/ffmpeg" CACHE PATH "Minimal static FFmpeg (scripts/build_ffmpeg.sh)")
if(NOT EXISTS "${BOFDQ_FFMPEG_ROOT}/lib/libavcodec.a")
  message(FATAL_ERROR "${BOFDQ_FFMPEG_ROOT}: run scripts/build_ffmpeg.sh first (FFmpeg for the movies)")
endif()
set(BOZO_FFMPEG_ROOT "${BOFDQ_FFMPEG_ROOT}" CACHE PATH "FFmpeg folder (include/, lib/) for libmpeg's decoder" FORCE)
set(BOZO_REQUIRE_FFMPEG ON CACHE BOOL "The movies need native decoding" FORCE)
add_subdirectory("${BOZO_ENGINE_DIR}" BozoEngine)

find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(bofdq_elf ${BOFDQ_GAME_DIR}/SLUS_204.99)
# bofdq_prep: the prepared image and lists; bofdq_gen: bozo-recomp's output only (it removes any other <prefix>_* file).
set(bofdq_prep ${CMAKE_BINARY_DIR}/bofdq_prep)
set(bofdq_gen ${CMAKE_BINARY_DIR}/bofdq_gen)
file(MAKE_DIRECTORY ${bofdq_prep} ${bofdq_gen})

if(NOT EXISTS ${bofdq_elf})
  message(FATAL_ERROR "${bofdq_elf} not found: run scripts/extract_iso.sh <iso> first")
endif()
execute_process(
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/bofdq_prepare.py ${BOFDQ_GAME_DIR} ${bofdq_prep}
  RESULT_VARIABLE bofdq_prepare_result OUTPUT_VARIABLE bofdq_prepare_output)
if(NOT bofdq_prepare_result EQUAL 0)
  message(FATAL_ERROR "tools/bofdq_prepare.py failed:\n${bofdq_prepare_output}")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  ${CMAKE_SOURCE_DIR}/tools/bofdq_prepare.py ${CMAKE_SOURCE_DIR}/tools/wrap_elf.py ${bofdq_elf})
# The overlay modules (game00.bin, commu00.bin, the magic, the areas): one generated image each, listed from the disc at
# configure time (re-run cmake after changing tools/bofdq_prepare.py).
include(${bofdq_prep}/bofdq_modules.cmake) # bofdq_modules: name:files ...

file(GLOB bofdq_port_sources CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/runtime/bofdq_*.cpp)

# The externals: library and kernel functions named by the ELF's own symbols become stubs the runtime answers; every
# address the port registers (tools/bofdq_overrides_list.py scans runtime/) becomes an override.
set(bofdq_externals ${bofdq_prep}/bofdq_externals.txt)
add_custom_command(OUTPUT ${bofdq_externals}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/bofdq_overrides_list.py ${CMAKE_SOURCE_DIR}/runtime ${bofdq_prep}/bofdq_overrides.txt
  COMMAND bozo-externals ${bofdq_prep}/bofdq.elf ${bofdq_externals} --overrides ${bofdq_prep}/bofdq_overrides.txt
  DEPENDS bozo-externals ${bofdq_prep}/bofdq.elf ${CMAKE_SOURCE_DIR}/tools/bofdq_overrides_list.py ${bofdq_port_sources}
  COMMENT "Listing the externals of SLUS_204.99")
# The overlays share the resident program's stubs and overrides, not its native instruction sites (resident addresses).
set(bofdq_overlay_externals ${bofdq_prep}/bofdq_overlay_externals.txt)
add_custom_command(OUTPUT ${bofdq_overlay_externals}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/bofdq_overlay_externals.py ${bofdq_externals} ${bofdq_overlay_externals}
  DEPENDS ${bofdq_externals} ${CMAKE_SOURCE_DIR}/tools/bofdq_overlay_externals.py)

set(bofdq_chunks 32)
set(bofdq_sources ${bofdq_gen}/bofdq_functions.h ${bofdq_gen}/bofdq_table.cpp)
math(EXPR last "${bofdq_chunks} - 1")
foreach(i RANGE ${last})
  if(i LESS 10)
    list(APPEND bofdq_sources ${bofdq_gen}/bofdq_00${i}.cpp)
  else()
    list(APPEND bofdq_sources ${bofdq_gen}/bofdq_0${i}.cpp)
  endif()
endforeach()
# --overrides-take-jumps: a jump to an override's address (a function ending in a jump to another, Get_name_str into
# Get_name_str2) goes through the override too, not straight to the game's code. The overlays reach the program's
# functions through the dispatcher already.
add_custom_command(OUTPUT ${bofdq_sources}
  COMMAND bozo-recomp ${bofdq_prep}/bofdq.elf ${bofdq_gen} --prefix bofdq --files ${bofdq_chunks}
          --no-comments --overrides-take-jumps --externals ${bofdq_externals} --report ${bofdq_prep}/bofdq_report.txt
  DEPENDS bozo-recomp ${bofdq_prep}/bofdq.elf ${bofdq_externals}
  COMMENT "Recompiling SLUS_204.99")

# Each overlay module: its own prefix (its functions' names and tables), in as many files as its size asks.
foreach(entry ${bofdq_modules})
  string(REPLACE ":" ";" parts "${entry}")
  list(GET parts 0 image)
  list(GET parts 1 chunks)
  set(files ${bofdq_gen}/${image}_functions.h ${bofdq_gen}/${image}_table.cpp)
  math(EXPR last "${chunks} - 1")
  foreach(i RANGE ${last})
    if(i LESS 10)
      list(APPEND files ${bofdq_gen}/${image}_00${i}.cpp)
    else()
      list(APPEND files ${bofdq_gen}/${image}_0${i}.cpp)
    endif()
  endforeach()
  add_custom_command(OUTPUT ${files}
    COMMAND bozo-recomp ${bofdq_prep}/${image}.elf ${bofdq_gen} --prefix ${image} --symbol-prefix ${image}_
            --files ${chunks} --no-comments --externals ${bofdq_overlay_externals}
            --report ${bofdq_prep}/${image}_report.txt
    DEPENDS bozo-recomp ${bofdq_prep}/${image}.elf ${bofdq_overlay_externals}
    COMMENT "Recompiling ${image}")
  list(APPEND bofdq_sources ${files})
endforeach()

# The overlay registration: every module's tables, its identity and its address range (tools/bofdq_modules_gen.py).
set(bofdq_modules_cpp ${bofdq_prep}/modules.cpp)
add_custom_command(OUTPUT ${bofdq_modules_cpp}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/bofdq_modules_gen.py ${bofdq_prep}/bofdq_modules.txt ${bofdq_prep} ${bofdq_modules_cpp}
  DEPENDS ${bofdq_prep}/bofdq_modules.txt ${CMAKE_SOURCE_DIR}/tools/bofdq_modules_gen.py
  COMMENT "Listing the overlay modules")
list(APPEND bofdq_sources ${bofdq_modules_cpp})

# The VU1 microprograms of .vutext as C++ (tools/bofdq_vu1_gen.py; runtime/bofdq_vu1.cpp runs them).
set(bofdq_vu1_cpp ${bofdq_prep}/bofdq_vu1_programs.cpp)
add_custom_command(OUTPUT ${bofdq_vu1_cpp}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/bofdq_vu1_gen.py ${bofdq_elf} ${bofdq_vu1_cpp}
  DEPENDS ${bofdq_elf} ${CMAKE_SOURCE_DIR}/tools/bofdq_vu1_gen.py ${CMAKE_SOURCE_DIR}/tools/bofdq_vu0_pairs.py
  COMMENT "Translating the VU1 microprograms")
list(APPEND bofdq_sources ${bofdq_vu1_cpp})

# The warp cheat's destinations: every area's exits (tools/bofdq_warps_gen.py, from the areas' warp_tbl).
set(bofdq_warps_cpp ${bofdq_prep}/bofdq_warps.cpp)
add_custom_command(OUTPUT ${bofdq_warps_cpp}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/bofdq_warps_gen.py ${BOFDQ_GAME_DIR} ${bofdq_warps_cpp}
  DEPENDS ${bofdq_elf} ${CMAKE_SOURCE_DIR}/tools/bofdq_warps_gen.py ${CMAKE_SOURCE_DIR}/tools/bofdq_prepare.py
  COMMENT "Listing the areas' exits")
list(APPEND bofdq_sources ${bofdq_warps_cpp})
# (hot: about 1,400 program runs a frame; the generated game code's -O1 is not enough for it)
set_source_files_properties(${bofdq_vu1_cpp} PROPERTIES COMPILE_OPTIONS "-O2")
add_custom_target(bofdq_generate DEPENDS ${bofdq_sources})

add_library(bofdq_game STATIC ${bofdq_sources})
target_link_libraries(bofdq_game PUBLIC bozo_runtime_headers bozo_profiler)
target_include_directories(bofdq_game PUBLIC ${bofdq_gen} PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
target_compile_options(bofdq_game PRIVATE -O1 -w -ffp-contract=off)

# The IOP sound modules, statically compiled from the player's disc (tools/bofdq_bozo_audio.py, docs/native-irx.md in
# BozoEngine).
set(bofdq_audio_gen ${CMAKE_BINARY_DIR}/bofdq_audio_gen)
set(bofdq_audio_names LIBSD SDRDRV MODMIDI MODHSYN MODMSIN SNDDRV)
set(bofdq_audio_outputs ${bofdq_audio_gen}/bofdq_audio_modules.h)
set(bofdq_audio_inputs)
set(bofdq_audio_code)
foreach(module ${bofdq_audio_names})
  string(TOLOWER "${module}" lower)
  list(APPEND bofdq_audio_outputs ${bofdq_audio_gen}/${lower}_iop.cpp)
  list(APPEND bofdq_audio_code ${bofdq_audio_gen}/${lower}_iop.cpp)
  list(APPEND bofdq_audio_inputs ${BOFDQ_GAME_DIR}/IMAGE/MODULES/${module}.IRX)
endforeach()
add_custom_command(OUTPUT ${bofdq_audio_outputs}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/bofdq_bozo_audio.py ${BOFDQ_GAME_DIR} ${bofdq_audio_gen} ${BOZO_ENGINE_DIR}
  DEPENDS ${bofdq_audio_inputs} ${CMAKE_SOURCE_DIR}/tools/bofdq_bozo_audio.py
          ${BOZO_ENGINE_DIR}/tools/native_irx/relocate.py ${BOZO_ENGINE_DIR}/tools/native_irx/recompile.py
  COMMENT "Statically recompiling the IOP sound modules")
add_custom_target(bofdq_native_audio DEPENDS ${bofdq_audio_outputs})
add_library(bofdq_audio_code OBJECT ${bofdq_audio_code})
target_link_libraries(bofdq_audio_code PRIVATE bozo_runtime_headers)
target_compile_options(bofdq_audio_code PRIVATE -O1 -w)

set(bofdq_runtime_sources ${bofdq_port_sources} $<TARGET_OBJECTS:bofdq_audio_code>)
list(FILTER bofdq_runtime_sources EXCLUDE REGEX "bofdq_main\.cpp$")

add_executable(bofdq-headless runtime/bofdq_main.cpp ${bofdq_runtime_sources})
target_link_libraries(bofdq-headless PRIVATE bofdq_game bozo_host)
target_include_directories(bofdq-headless PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${bofdq_audio_gen})
add_dependencies(bofdq-headless bofdq_native_audio)
target_compile_definitions(bofdq-headless PRIVATE BOFDQ_DEFAULT_ELF="${bofdq_prep}/bofdq.elf" BOFDQ_DEFAULT_ISO="${BOFDQ_ISO}")
if(MINGW)
  target_link_options(bofdq-headless PRIVATE -static)
endif()

if(BOFDQ_WINDOW)
  add_executable(bofdq runtime/bofdq_main.cpp runtime/app/bofdq_cheats_ui.cpp ${bofdq_runtime_sources})
  target_link_libraries(bofdq PRIVATE bofdq_game bozo_host bozo_app)
  target_include_directories(bofdq PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${bofdq_audio_gen})
  add_dependencies(bofdq bofdq_native_audio)
  if(WIN32)
    # The window's icon (docs/branding/make_logo.py bofdq), the UTF-8 manifest and the version information.
    enable_language(RC)
    set_source_files_properties(runtime/app/bofdq.rc PROPERTIES OBJECT_DEPENDS
      "${CMAKE_SOURCE_DIR}/runtime/app/bofdq.ico;${CMAKE_SOURCE_DIR}/runtime/app/bofdq.manifest")
    target_sources(bofdq PRIVATE runtime/app/bofdq.rc)
    if(BOFDQ_GUI_SUBSYSTEM)
      # The release's build (tools/bofdq_build.py): no console, and static, so the game folder needs no compiler DLL.
      set_target_properties(bofdq PROPERTIES WIN32_EXECUTABLE TRUE)
      if(MINGW)
        target_link_options(bofdq PRIVATE -static)
      endif()
    endif()
  endif()
  target_compile_definitions(bofdq PRIVATE BOFDQ_WITH_WINDOW BOFDQ_DEFAULT_ELF="${bofdq_prep}/bofdq.elf" BOFDQ_DEFAULT_ISO="${BOFDQ_ISO}")
  # The translations beside the game (bofdq_main.cpp reads <the exe's folder>/translations; the player's build stages
  # them the same way, tools/bofdq_build.py).
  add_custom_target(bofdq_translations
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/translations $<TARGET_FILE_DIR:bofdq>/translations
    COMMENT "Translations beside the game")
  add_dependencies(bofdq bofdq_translations)
  if(MINGW)
    get_filename_component(bofdq_toolchain_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    add_custom_command(TARGET bofdq POST_BUILD
      COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:bofdq> -DSEARCH=${bofdq_toolchain_bin}
              -P ${CMAKE_SOURCE_DIR}/cmake/copy_runtime_dlls.cmake)
  endif()
endif()
