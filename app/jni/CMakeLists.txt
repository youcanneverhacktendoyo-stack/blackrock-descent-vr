cmake_minimum_required(VERSION 3.22)
project(mtb C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(NDK_ROOT "$ENV{NDK_ROOT}")
if(NOT NDK_ROOT)
    message(FATAL_ERROR "NDK_ROOT is not set")
endif()

add_library(mtb SHARED
    main.cpp
    xr_app.cpp
    assets.cpp
    gltf.cpp
    track.cpp
    game.cpp
    renderer.cpp
    audio.cpp
    third_party_impl.cpp
    ${NDK_ROOT}/sources/android/native_app_glue/android_native_app_glue.c
)

target_include_directories(mtb PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/openxr/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/tinygltf
    ${NDK_ROOT}/sources/android/native_app_glue
)

add_library(openxr_loader SHARED IMPORTED)
set_target_properties(openxr_loader PROPERTIES
    IMPORTED_LOCATION ${CMAKE_CURRENT_SOURCE_DIR}/../libs/${ANDROID_ABI}/libopenxr_loader.so
)

target_link_libraries(mtb
    openxr_loader
    android
    log
    EGL
    GLESv3
    aaudio
    m
)

set_target_properties(mtb PROPERTIES
    C_VISIBILITY_PRESET default
    CXX_VISIBILITY_PRESET default
    LINK_FLAGS "-u ANativeActivity_onCreate -Wl,--export-dynamic"
)
