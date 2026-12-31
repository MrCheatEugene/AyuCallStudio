cmake_minimum_required(VERSION 3.24)
project(AyuCallStudio LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
include(HostIncludes.cmake)
add_library(AyuCallStudio SHARED src/Plugin.cpp src/Settings.cpp src/Audio.cpp)
target_include_directories(AyuCallStudio PRIVATE ${HOST_INCLUDES})
target_compile_definitions(AyuCallStudio PRIVATE
    AYUPLUGIN WEBRTC_WIN TDESKTOP_API_ID=0 TDESKTOP_API_HASH=\"\"
    UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
    QT_NO_DEBUG QT_NO_KEYWORDS QT_NO_VERSION_TAGGING CRL_USE_WINAPI
    _ITERATOR_DEBUG_LEVEL=0)
target_compile_options(AyuCallStudio PRIVATE /utf-8 /permissive- /Zc:__cplusplus /Zc:inline /EHsc)
target_link_libraries(AyuCallStudio PRIVATE
    ${HOST_LIBS} comdlg32 user32 authz dwrite userenv ntdll winmm
    dxgi d3d11 d3d12 dxguid version netapi32 icu synchronization ws2_32)
option(AYU_STUDIO_SMOKE "Build the isolated verification entry point" OFF)
if(AYU_STUDIO_SMOKE)
    target_compile_definitions(AyuCallStudio PRIVATE AYU_STUDIO_SMOKE)
    target_link_options(AyuCallStudio PRIVATE /DELAYLOAD:AyuGram.exe)
    target_link_libraries(AyuCallStudio PRIVATE delayimp)
endif()
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT AyuCallStudio)
