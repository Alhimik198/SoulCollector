cmake_minimum_required(VERSION 3.23)

cmake_policy(SET CMP0091 NEW)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "" FORCE)

project(SoulCollector VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT DEFINED COMMONLIB_SSE_FOLDER)
    if(DEFINED ENV{COMMONLIB_SSE_FOLDER})
        set(COMMONLIB_SSE_FOLDER "$ENV{COMMONLIB_SSE_FOLDER}")
    else()
        set(COMMONLIB_SSE_FOLDER "${CMAKE_CURRENT_SOURCE_DIR}/../donors/CommonLibSSE-NG-alandtse")
    endif()
endif()

set(SKSE_SUPPORT_XBYAK OFF CACHE BOOL "Disable Xbyak" FORCE)
set(ENABLE_SKYRIM_SE ON CACHE BOOL "Enable Skyrim SE (1.5.97)" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "Enable Skyrim AE" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "Enable Skyrim VR" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "Disable tests" FORCE)

# Source paths end up in the DLL (std::source_location, __FILE__) and would show folders of the building machine.
if(MSVC)
    cmake_path(GET CMAKE_CURRENT_SOURCE_DIR PARENT_PATH SC_TRIM_OWN)
    cmake_path(ABSOLUTE_PATH COMMONLIB_SSE_FOLDER NORMALIZE OUTPUT_VARIABLE SC_TRIM_LIB)
    cmake_path(GET SC_TRIM_LIB PARENT_PATH SC_TRIM_LIB)
    foreach(dir IN ITEMS "${SC_TRIM_LIB}" "${SC_TRIM_OWN}")
        cmake_path(NATIVE_PATH dir dir)
        add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/d1trimfile:${dir}\\>")
    endforeach()
    add_link_options("/PDBALTPATH:%_PDB%")
endif()

find_package(spdlog CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_subdirectory("${COMMONLIB_SSE_FOLDER}" ${CMAKE_CURRENT_BINARY_DIR}/_deps/clib-build)
get_target_property(COMMONLIB_SRC_DIR CommonLibSSE SOURCE_DIR)
include(${COMMONLIB_SRC_DIR}/cmake/CommonLibSSE.cmake)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS "src/*.cpp")

# Vendored Dear ImGui (MIT) for the own bestiary window. Built as namespace SCImGui so it cannot clash with the
# ImGui wrappers that SKSEMenuFramework.h defines inline; these files skip the precompiled header.
set(SC_IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/extern/imgui)
set(SC_IMGUI_SOURCES
    ${SC_IMGUI_DIR}/imgui.cpp ${SC_IMGUI_DIR}/imgui_draw.cpp ${SC_IMGUI_DIR}/imgui_tables.cpp
    ${SC_IMGUI_DIR}/imgui_widgets.cpp ${SC_IMGUI_DIR}/imgui_impl_dx11.cpp ${SC_IMGUI_DIR}/imgui_impl_win32.cpp)
set(SC_IMGUI_USERS ${SC_IMGUI_SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/src/UI/OverlayHost.cpp)
set_source_files_properties(${SC_IMGUI_USERS} PROPERTIES
    COMPILE_DEFINITIONS "ImGui=SCImGui"
    SKIP_PRECOMPILE_HEADERS ON)
list(APPEND SOURCES ${SC_IMGUI_SOURCES})
file(GLOB_RECURSE HEADERS CONFIGURE_DEPENDS "include/*.h")

configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/version.rc.in ${CMAKE_CURRENT_BINARY_DIR}/version.rc @ONLY)

add_commonlibsse_plugin(
    ${PROJECT_NAME}
    NAME "SoulCollector"
    AUTHOR "SoulCollector"
    VERSION ${PROJECT_VERSION}
    MINIMUM_SKSE_VERSION 0.0.0.0
    SOURCES ${SOURCES} ${HEADERS} ${CMAKE_CURRENT_BINARY_DIR}/version.rc
)

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_precompile_headers(${PROJECT_NAME} PRIVATE include/PCH.h)
target_compile_definitions(${PROJECT_NAME} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    SC_VERSION_STRING="${PROJECT_VERSION}")
if(MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE /utf-8)
endif()
target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${SC_IMGUI_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/extern/SKSEMenuFramework)
target_link_libraries(${PROJECT_NAME} PRIVATE spdlog::spdlog nlohmann_json::nlohmann_json d3d11.lib)

# Deploy: one DLL runs on SE 1.5.97 and AE 1.6.x. The ini is copied only if missing.
set(SC_DEPLOY_DIR "$ENV{SC_DEPLOY_DIR}" CACHE PATH "SE SKSE/Plugins folder (empty = none)")
set(SC_DEPLOY_DIR_AE "$ENV{SC_DEPLOY_DIR_AE}" CACHE PATH "AE SKSE/Plugins folder (empty = none)")
function(sc_add_deploy a_dir a_label)
    add_custom_command(
        TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${a_dir}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${PROJECT_NAME}>" "${a_dir}/$<TARGET_FILE_NAME:${PROJECT_NAME}>"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/data/SoulCollector" "${a_dir}/SoulCollector"
        COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/config/SoulCollector.ini -DDST=${a_dir}/SoulCollector.ini -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyIfMissing.cmake"
        COMMENT "Deploying SoulCollector ${PROJECT_VERSION} (${a_label}) to ${a_dir}"
        VERBATIM)
endfunction()
if(SC_DEPLOY_DIR)
    sc_add_deploy("${SC_DEPLOY_DIR}" "SE")
endif()
if(SC_DEPLOY_DIR_AE AND NOT SC_DEPLOY_DIR_AE STREQUAL SC_DEPLOY_DIR)
    sc_add_deploy("${SC_DEPLOY_DIR_AE}" "AE")
endif()
