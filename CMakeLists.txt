cmake_minimum_required(VERSION 3.21)
project(RyzenZ1Tweaks VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(ENABLE_SKYRIM_SE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)

# CommonLibSSE-NG checkout with 1.7.x support. Override with -DCOMMONLIB_DIR=... on another machine.
set(COMMONLIB_DIR "C:/Modding/Build/EldenCombat/extern/CommonLibSSE-NG" CACHE PATH "CommonLibSSE-NG source folder")
add_subdirectory(${COMMONLIB_DIR} CommonLibSSE EXCLUDE_FROM_ALL)
include(${COMMONLIB_DIR}/cmake/CommonLibSSE.cmake)

find_path(SIMPLEINI_INCLUDE_DIRS "SimpleIni.h" REQUIRED)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
add_commonlibsse_plugin(${PROJECT_NAME}
    NAME "RyzenZ1Tweaks"
    AUTHOR "somestupidgirl"
    USE_ADDRESS_LIBRARY
    SOURCES ${SOURCES})
target_include_directories(${PROJECT_NAME} PRIVATE src ${SIMPLEINI_INCLUDE_DIRS})
target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)
target_compile_options(${PROJECT_NAME} PRIVATE /permissive- /utf-8 /Zi /W4)
target_compile_definitions(${PROJECT_NAME} PRIVATE NOMINMAX PLUGIN_VERSION="${PROJECT_VERSION}")
target_link_libraries(${PROJECT_NAME} PRIVATE winmm)
target_link_options(${PROJECT_NAME} PRIVATE /DEBUG /OPT:REF /OPT:ICF "/PDBALTPATH:%_PDB%")
