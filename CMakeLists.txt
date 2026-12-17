cmake_minimum_required(VERSION 3.15)
# With MSVC, link the C runtime statically so neonano.exe needs no redistributable.
# The policy default makes the bundled libuv follow the same setting.
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
cmake_policy(SET CMP0091 NEW)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(neonano VERSION 0.3.0 LANGUAGES C)

# By default neonano is built with the bundled Lua 5.4 and libuv (in deps/),
# producing a single self-contained executable on Linux, macOS and Windows.
option(NN_SYSTEM_DEPS "Link against system Lua 5.4 and libuv instead of the bundled copies" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# ---- embedded Lua runtime ----
file(GLOB NN_RUNTIME ${CMAKE_CURRENT_SOURCE_DIR}/runtime/*.lua)
list(SORT NN_RUNTIME)
set(NN_RUNTIME_C ${CMAKE_CURRENT_BINARY_DIR}/runtime_gen.c)
string(REPLACE ";" "|" NN_RUNTIME_ARG "${NN_RUNTIME}")
add_custom_command(
  OUTPUT ${NN_RUNTIME_C}
  COMMAND ${CMAKE_COMMAND} -DOUT=${NN_RUNTIME_C} -DFILES=${NN_RUNTIME_ARG} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake
  VERBATIM
  DEPENDS ${NN_RUNTIME} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake
  COMMENT "Embedding Lua runtime")

set(NN_SOURCES src/editor.c src/term.c src/buffer.c src/syntax.c
  src/lua_api.c src/jobs.c src/platform.c ${NN_RUNTIME_C})
if(WIN32)
  # icon + version info shown in Explorer, the Start menu and Add/Remove Programs
  enable_language(RC)
  set(NN_ICON_PATH ${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/neonano.ico)
  configure_file(packaging/windows/neonano.rc.in ${CMAKE_CURRENT_BINARY_DIR}/neonano.rc @ONLY)
  list(APPEND NN_SOURCES ${CMAKE_CURRENT_BINARY_DIR}/neonano.rc)
endif()
add_executable(neonano ${NN_SOURCES})
target_include_directories(neonano PRIVATE src)

if(NN_SYSTEM_DEPS)
  find_package(PkgConfig REQUIRED)
  pkg_search_module(LUA REQUIRED lua5.4 lua-5.4 lua54 lua>=5.4)
  pkg_search_module(LIBUV REQUIRED libuv)
  target_include_directories(neonano PRIVATE ${LUA_INCLUDE_DIRS} ${LIBUV_INCLUDE_DIRS})
  target_link_directories(neonano PRIVATE ${LUA_LIBRARY_DIRS} ${LIBUV_LIBRARY_DIRS})
  target_link_libraries(neonano PRIVATE ${LUA_LIBRARIES} ${LIBUV_LIBRARIES})
else()
  # Lua 5.4 (static)
  file(GLOB LUA_SRC ${CMAKE_CURRENT_SOURCE_DIR}/deps/lua/l*.c)
  add_library(nn_lua STATIC ${LUA_SRC})
  target_include_directories(nn_lua PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/deps/lua)
  if(APPLE)
    target_compile_definitions(nn_lua PRIVATE LUA_USE_MACOSX)
  elseif(UNIX)
    target_compile_definitions(nn_lua PRIVATE LUA_USE_POSIX)
  endif()
  if(UNIX)
    target_link_libraries(nn_lua PUBLIC m)
  endif()
  set_target_properties(nn_lua PROPERTIES C_STANDARD 99)

  # libuv (static)
  set(LIBUV_BUILD_SHARED OFF CACHE BOOL "" FORCE)
  set(LIBUV_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(LIBUV_BUILD_BENCH OFF CACHE BOOL "" FORCE)
  add_subdirectory(deps/libuv EXCLUDE_FROM_ALL)
  if(CMAKE_C_COMPILER_ID STREQUAL "GNU" OR CMAKE_C_COMPILER_ID MATCHES "Clang")
    # GCC 14+ turns this libuv warning (win/util.c) into an error; it's harmless there
    target_compile_options(uv_a PRIVATE -Wno-error=incompatible-pointer-types -Wno-incompatible-pointer-types)
  endif()
  target_link_libraries(neonano PRIVATE nn_lua uv_a)
endif()

if(MSVC)
  target_compile_definitions(neonano PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
  target_compile_options(neonano PRIVATE /utf-8)
else()
  target_compile_options(neonano PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
if(MINGW)
  # one .exe with no extra DLLs to ship
  target_link_options(neonano PRIVATE -static -municode)
endif()
if(WIN32)
  target_compile_definitions(neonano PRIVATE UNICODE _UNICODE)
endif()

install(TARGETS neonano RUNTIME DESTINATION bin)
# short alias: `nn`
if(WIN32)
  install(FILES $<TARGET_FILE:neonano> DESTINATION bin RENAME nn.exe)
else()
  install(CODE "execute_process(COMMAND \${CMAKE_COMMAND} -E create_symlink neonano \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/bin/nn\")")
endif()
