cmake_minimum_required(VERSION 3.25)
project(handainan VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# One folder per stage of the compiler (src/<stage>/, subfolders allowed): every .cpp under src/ is part of hn.
file(GLOB_RECURSE hn_sources CONFIGURE_DEPENDS src/*.cpp)

# lib/ goes inside hn: the compiler is one file that works wherever it is copied.
file(GLOB_RECURSE hn_lib CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/lib/*)
set(hn_lib_cpp ${CMAKE_BINARY_DIR}/gen/lib_files.cpp)
add_custom_command(OUTPUT ${hn_lib_cpp}
  COMMAND ${CMAKE_COMMAND} -DLIB=${CMAKE_SOURCE_DIR}/lib "-DFILES=${hn_lib}" -DOUT=${hn_lib_cpp}
          -P ${CMAKE_SOURCE_DIR}/cmake/embed_lib.cmake
  DEPENDS ${hn_lib} ${CMAKE_SOURCE_DIR}/cmake/embed_lib.cmake
  VERBATIM)

add_executable(hn ${hn_sources} ${hn_lib_cpp})
target_include_directories(hn PRIVATE src)
# libclang's C API headers only: the library is loaded at run time beside clang (src/module/libclang), never linked.
target_include_directories(hn SYSTEM PRIVATE third_party)
target_link_libraries(hn PRIVATE ${CMAKE_DL_LIBS})
target_compile_definitions(hn PRIVATE HN_VERSION="${PROJECT_VERSION}")  # shown by `hn help`
target_compile_options(hn PRIVATE -Wall -Wextra -Werror=unreachable-code)
# Test builds only (cmake -B build-san -DHN_SANITIZE=ON): memory errors and UB in hn stop with file:line. 2-3x slower.
option(HN_SANITIZE "Build hn with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
if(HN_SANITIZE)
  target_compile_options(hn PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  target_link_options(hn PRIVATE -fsanitize=address,undefined)
endif()
if(MINGW)
  target_link_options(hn PRIVATE -static)  # no libc++.dll to carry along with hn.exe
endif()
# The compiler walks the syntax tree recursively, and generated C has very deep trees (long sums, else-if chains):
# Windows' 1 MiB default overflows near 1000 levels. Address space only, and only for hn itself.
if(WIN32)
  if(MSVC)
    target_link_options(hn PRIVATE /STACK:268435456)
  else()
    target_link_options(hn PRIVATE -Wl,--stack,268435456)
  endif()
endif()
