cmake_minimum_required(VERSION 3.20)
project(DX11Framework LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8)
endif()
file(GLOB FRAMEWORK_SOURCES CONFIGURE_DEPENDS
  Source/Core/*.cpp Source/Rendering/*.cpp Source/Math/*.cpp Source/Utilities/*.cpp)
add_library(Framework STATIC ${FRAMEWORK_SOURCES})
target_include_directories(Framework PUBLIC Source)
target_compile_definitions(Framework PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(Framework PUBLIC d3d11 dxgi d3dcompiler d2d1 dwrite windowscodecs shcore)

add_executable(DX11Demo WIN32 Source/main.cpp Source/Demo/DemoScene.cpp)
target_link_libraries(DX11Demo PRIVATE Framework)

file(GLOB TEST_SOURCES CONFIGURE_DEPENDS Source/Tests/*.cpp)
add_executable(Tests ${TEST_SOURCES})
target_link_libraries(Tests PRIVATE Framework)

foreach(t DX11Demo Tests)
  add_custom_command(TARGET ${t} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/Source/Assets $<TARGET_FILE_DIR:${t}>/Assets
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/Source/Config/settings.json $<TARGET_FILE_DIR:${t}>/Config/settings.json)
endforeach()
