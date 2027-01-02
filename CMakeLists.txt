cmake_minimum_required(VERSION 3.15)
project(wish C)

# C23: the newest standard gcc/clang/MSVC ship; -O2 in Release (CMake's default) keeps the
# REPL and the applets fast without a single non-portable intrinsic
set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(MSVC)
  add_compile_options(/W4 /utf-8 /O2)
else()
  add_compile_options(-Wall -Wextra)
endif()

# the icon ships as assets/wish.ico; the .rc files find it through the assets include path

# ---------------------------------------------------------------- the shell ---
# ONE exe: the shell, the line editor, the highlighter AND the 40 applets. The tools are not
# a second binary any more — they dispatch in-process, and a piped applet stage re-enters the
# same exe with --wu (spawn_builtin's trick).
add_executable(wish
  src/wish/wish_main.c
  src/wish/wish_lex.c
  src/wish/wish_parse.c
  src/wish/wish_expand.c
  src/wish/wish_ctrl.c
  src/wish/wish_exec.c
  src/wish/wish_glob.c
  src/wish/wish_util.c
  src/wish/wish_utf.c
  src/wish/wish_line.c
  src/tools/wu_main.c
  src/tools/core/wu_util.c
  src/tools/basename.c
  src/tools/cat.c
  src/tools/cp.c
  src/tools/cut.c
  src/tools/date.c
  src/tools/df.c
  src/tools/dirname.c
  src/tools/du.c
  src/tools/echo.c
  src/tools/env.c
  src/tools/false.c
  src/tools/find.c
  src/tools/grep.c
  src/tools/head.c
  src/tools/ln.c
  src/tools/ls.c
  src/tools/mkdir.c
  src/tools/mv.c
  src/tools/nl.c
  src/tools/printf.c
  src/tools/pwd.c
  src/tools/readlink.c
  src/tools/realpath.c
  src/tools/rm.c
  src/tools/rmdir.c
  src/tools/sed.c
  src/tools/seq.c
  src/tools/sleep.c
  src/tools/sort.c
  src/tools/stat.c
  src/tools/tac.c
  src/tools/tail.c
  src/tools/tee.c
  src/tools/touch.c
  src/tools/tr.c
  src/tools/true.c
  src/tools/uniq.c
  src/tools/wc.c
  src/tools/which.c
  src/tools/xargs.c
  src/tools/yes.c)
target_include_directories(wish PRIVATE src/tools src/tools/core)
if(WIN32)
  target_sources(wish PRIVATE src/wish/app.rc)
  target_include_directories(wish PRIVATE ${CMAKE_SOURCE_DIR}/assets)
  target_link_libraries(wish PRIVATE user32 shell32 ole32)
endif()

# ------------------------------------------------------------------ tests ----
# The test suites are NOT part of the shipped exe: they build on demand (ctest / the CI's
# test step) and link the same sources, so a check cannot bloat the binary.
enable_testing()

# the shell's harness speaks fork/waitpid, so it builds on POSIX only; Windows runs the
# tools suite plus the differential battery (which exercises the shell end-to-end anyway)
if(UNIX)
add_executable(wish_unit_tests EXCLUDE_FROM_ALL
  src/wish/wish_tests.c
  src/wish/wish_lex.c
  src/wish/wish_parse.c
  src/wish/wish_expand.c
  src/wish/wish_ctrl.c
  src/wish/wish_exec.c
  src/wish/wish_glob.c
  src/wish/wish_util.c
  src/wish/wish_utf.c
  src/wish/wish_line.c
  src/tools/wu_main.c
  src/tools/core/wu_util.c
  src/tools/basename.c
  src/tools/cat.c
  src/tools/cp.c
  src/tools/cut.c
  src/tools/date.c
  src/tools/df.c
  src/tools/dirname.c
  src/tools/du.c
  src/tools/echo.c
  src/tools/env.c
  src/tools/false.c
  src/tools/find.c
  src/tools/grep.c
  src/tools/head.c
  src/tools/ln.c
  src/tools/ls.c
  src/tools/mkdir.c
  src/tools/mv.c
  src/tools/nl.c
  src/tools/printf.c
  src/tools/pwd.c
  src/tools/readlink.c
  src/tools/realpath.c
  src/tools/rm.c
  src/tools/rmdir.c
  src/tools/sed.c
  src/tools/seq.c
  src/tools/sleep.c
  src/tools/sort.c
  src/tools/stat.c
  src/tools/tac.c
  src/tools/tail.c
  src/tools/tee.c
  src/tools/touch.c
  src/tools/tr.c
  src/tools/true.c
  src/tools/uniq.c
  src/tools/wc.c
  src/tools/which.c
  src/tools/xargs.c
  src/tools/yes.c)  # wish_exec falls back to the in-process applets

target_include_directories(wish_unit_tests PRIVATE src/tools src/tools/core)
add_test(NAME wish_unit COMMAND wish_unit_tests)
endif()

add_executable(tools_unit_tests EXCLUDE_FROM_ALL
  src/tools/wu_tests.c
  src/wish/wish_utf.c # the tools speak the same utf codec on Windows
  src/tools/core/wu_util.c
  src/tools/wu_main.c
  src/tools/basename.c
  src/tools/cat.c
  src/tools/cp.c
  src/tools/cut.c
  src/tools/date.c
  src/tools/df.c
  src/tools/dirname.c
  src/tools/du.c
  src/tools/echo.c
  src/tools/env.c
  src/tools/false.c
  src/tools/find.c
  src/tools/grep.c
  src/tools/head.c
  src/tools/ln.c
  src/tools/ls.c
  src/tools/mkdir.c
  src/tools/mv.c
  src/tools/nl.c
  src/tools/printf.c
  src/tools/pwd.c
  src/tools/readlink.c
  src/tools/realpath.c
  src/tools/rm.c
  src/tools/rmdir.c
  src/tools/sed.c
  src/tools/seq.c
  src/tools/sleep.c
  src/tools/sort.c
  src/tools/stat.c
  src/tools/tac.c
  src/tools/tail.c
  src/tools/tee.c
  src/tools/touch.c
  src/tools/tr.c
  src/tools/true.c
  src/tools/uniq.c
  src/tools/wc.c
  src/tools/which.c
  src/tools/xargs.c
  src/tools/yes.c)
target_include_directories(tools_unit_tests PRIVATE src/tools src/tools/core src/wish)
add_test(NAME tools_unit COMMAND tools_unit_tests)

# ------------------------------------------------------ the installer bundle --
if(WIN32)
  # ONE binary, two jobs: wish-install.exe installs; a copy named uninstall.exe dispatches
  # to uninstall_main (the exe name decides) and removes exactly what uninstall.data lists
  add_executable(setup src/installer/installer.c src/installer/uninstaller.c src/installer/installer.rc)
  target_include_directories(setup PRIVATE ${CMAKE_SOURCE_DIR}/assets ${CMAKE_SOURCE_DIR}/src/installer)
  target_link_libraries(setup PRIVATE shell32 user32 advapi32 ole32 uuid)
  # installer.rc already embeds the requireAdministrator manifest; skip the one
  # MSVC would add on top (CVT1100 duplicate resource)
  target_link_options(setup PRIVATE "/MANIFEST:NO")
endif()
