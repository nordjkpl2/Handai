cmake_minimum_required(VERSION 3.20)
project(hn_terminal CXX RC)

# Double-click launcher to copy into project folders; it knows where hn, the C compiler and cmake are.
set(HN_BIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../handai/build" CACHE PATH "Folder with hn.exe")
get_filename_component(HN_BIN_DIR "${HN_BIN_DIR}" ABSOLUTE)
get_filename_component(hn_cc_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
get_filename_component(hn_cmake_dir "${CMAKE_COMMAND}" DIRECTORY)
option(HN_PORTABLE "For the release zip: no folder of this machine inside, hn.exe is beside it" OFF)
if(HN_PORTABLE)
  set(HN_BIN_DIR ".")
  set(hn_cc_dir "C:/msys64/clang64/bin")
  set(hn_cmake_dir "C:/Program Files/CMake/bin")
endif()

add_executable(hn-terminal hn-terminal.cpp hn.rc)
target_compile_definitions(hn-terminal PRIVATE
  "HN_BIN_DIR=\"${HN_BIN_DIR}\"" "HN_CC_DIR=\"${hn_cc_dir}\"" "HN_CMAKE_DIR=\"${hn_cmake_dir}\"")
target_compile_options(hn-terminal PRIVATE -Wall -Wextra -ffunction-sections -fdata-sections)
target_link_options(hn-terminal PRIVATE -static -s -Wl,--gc-sections)
