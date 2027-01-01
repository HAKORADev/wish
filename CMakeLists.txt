cmake_minimum_required(VERSION 3.15)
project(wish C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(MSVC)
  add_compile_options(/W4 /utf-8)
else()
  add_compile_options(-Wall -Wextra)
endif()

# the icon ships as assets/wish.ico — scripts/render_assets.py regenerates it from the
# SVG when it is missing; the .rc files find it through the assets include path below

# ---------------------------------------------------------------- the shell ---
add_executable(wish
  src/wish/wish_main.c
  src/wish/wish_lex.c
  src/wish/wish_parse.c
  src/wish/wish_expand.c
  src/wish/wish_ctrl.c
  src/wish/wish_exec.c
  src/wish/wish_glob.c
  src/wish/wish_util.c
  src/wish/wish_utf.c)
if(WIN32)
  target_sources(wish PRIVATE src/wish/app.rc)
  target_include_directories(wish PRIVATE ${CMAKE_SOURCE_DIR}/assets)
  target_link_libraries(wish PRIVATE user32 shell32 ole32)
endif()

# --------------------------------------------------------- the tools binary ---
add_executable(wtools
  src/tools/wu_main.c
  src/tools/wu_text.c
  src/tools/wu_fs.c
  src/tools/wu_wave2.c
  src/tools/wu_wave3.c
  src/tools/wu_wave4.c
  src/tools/wu_wave5.c
  src/wish/wish_utf.c)
target_include_directories(wtools PRIVATE src/wish)
if(WIN32)
  target_sources(wtools PRIVATE src/tools/app.rc)
  target_include_directories(wtools PRIVATE ${CMAKE_SOURCE_DIR}/assets)
  target_link_libraries(wtools PRIVATE user32 shell32 ole32)
endif()

# --------------------------------------------------------------- the tests ----
add_executable(wtools_tests
  src/tools/wu_tests.c
  src/tools/wu_text.c
  src/tools/wu_fs.c
  src/tools/wu_wave2.c
  src/tools/wu_wave3.c
  src/tools/wu_wave4.c
  src/tools/wu_wave5.c
  src/wish/wish_utf.c)
target_include_directories(wtools_tests PRIVATE src/wish)

enable_testing()
add_test(NAME wtools_unit COMMAND wtools_tests)

if(UNIX)
  # the shell's own harness speaks fork/waitpid, so it runs on POSIX only
  add_executable(wish_tests
    src/wish/wish_tests.c
    src/wish/wish_lex.c
    src/wish/wish_parse.c
    src/wish/wish_expand.c
    src/wish/wish_ctrl.c
    src/wish/wish_exec.c
    src/wish/wish_glob.c
    src/wish/wish_util.c
    src/wish/wish_utf.c)
  add_test(NAME wish_unit COMMAND wish_tests)
endif()

# ------------------------------------------------------ the installer bundle --
if(WIN32)
  add_executable(setup src/installer/installer.c src/installer/installer.rc)
  target_include_directories(setup PRIVATE ${CMAKE_SOURCE_DIR}/assets ${CMAKE_SOURCE_DIR}/src/installer)
  target_link_libraries(setup PRIVATE shell32 user32 advapi32 ole32 uuid)
  # installer.rc already embeds the requireAdministrator manifest; skip the one
  # MSVC would add on top (CVT1100 duplicate resource)
  target_link_options(setup PRIVATE "/MANIFEST:NO")
  add_executable(uninstal src/installer/uninstaller.c src/installer/uninstaller.rc)
  target_include_directories(uninstal PRIVATE ${CMAKE_SOURCE_DIR}/assets ${CMAKE_SOURCE_DIR}/src/installer)
  target_link_libraries(uninstal PRIVATE shell32 user32 advapi32)
  # same manifest story: uninstaller.rc embeds its own, skip the generated one
  target_link_options(uninstal PRIVATE "/MANIFEST:NO")
endif()
