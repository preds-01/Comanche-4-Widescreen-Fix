cmake_minimum_required(VERSION 3.15)
project(C4Widescreen CXX)

# Comanche 4 is a 32-bit game, so this MUST be built as 32-bit.
# Visual Studio: cmake -A Win32 -B build   then   cmake --build build --config Release
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Build as 32-bit (x86 / Win32). Use: cmake -A Win32 -B build")
endif()

set(CMAKE_CXX_STANDARD 17)
add_library(C4Widescreen SHARED src/main.cpp)
set_target_properties(C4Widescreen PROPERTIES SUFFIX ".asi" PREFIX "")
target_link_libraries(C4Widescreen PRIVATE gdi32 user32 ole32 uuid)
if(MSVC)
    set_property(TARGET C4Widescreen PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()
if(MINGW)
    target_link_options(C4Widescreen PRIVATE -static -s)
endif()
