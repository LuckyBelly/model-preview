cmake_minimum_required(VERSION 3.20)
# The one place the version is set: the installer reads it back from ModelPreview.dll.
project(ModelPreview VERSION 1.2.0 LANGUAGES CXX RC)
set(MP_VERSION_DEFS MP_VER_MAJOR=${PROJECT_VERSION_MAJOR} MP_VER_MINOR=${PROJECT_VERSION_MINOR}
    MP_VER_PATCH=${PROJECT_VERSION_PATCH} MP_VERSION_STR=${PROJECT_VERSION})

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: the DLL loads into Explorer's host processes and should not depend on a runtime install.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
add_compile_options(/W3 /EHsc /utf-8 /permissive-)

add_library(core STATIC
    src/core/zip.cpp
    src/core/loaders.cpp
    src/core/threemf.cpp
    src/core/render.cpp)

add_library(ModelPreview SHARED
    src/shell/dll.cpp
    src/shell/preview.cpp
    src/shell/thumbnail.cpp
    src/shell/model_source.cpp
    src/shell/exports.def
    src/shell/version.rc)
target_compile_definitions(ModelPreview PRIVATE ${MP_VERSION_DEFS})
target_link_libraries(ModelPreview PRIVATE core shlwapi windowscodecs ole32 uuid shell32 gdi32 user32)

# The viewer: hosts the preview handler in its own window, so it can be the app files open with.
add_executable(ModelPreviewApp WIN32 src/app/viewer.cpp src/app/viewer.rc)
set_target_properties(ModelPreviewApp PROPERTIES OUTPUT_NAME ModelPreview)
target_compile_definitions(ModelPreviewApp PRIVATE ${MP_VERSION_DEFS} MP_VIEWER)
target_link_libraries(ModelPreviewApp PRIVATE shlwapi ole32 uuid shell32 gdi32 user32 dwmapi version)

add_executable(modelrender src/tools/render_cli.cpp src/shell/model_source.cpp)
target_link_libraries(modelrender PRIVATE core shlwapi windowscodecs ole32 uuid shell32)

add_executable(previewhost src/tools/preview_host.cpp)
target_link_libraries(previewhost PRIVATE shlwapi windowscodecs ole32 uuid shell32 gdi32 user32)

# STEP support: a separate mesher process linked against OpenCascade (see README).
set(OCCT_ROOT "" CACHE PATH "OpenCascade install root containing include/ and lib/ (optional)")
if(OCCT_ROOT)
    file(GLOB_RECURSE _occt_hdr "${OCCT_ROOT}/*/STEPControl_Reader.hxx")
    list(GET _occt_hdr 0 _occt_hdr)
    get_filename_component(OCCT_INCLUDE "${_occt_hdr}" DIRECTORY)
    file(GLOB_RECURSE _occt_kernel "${OCCT_ROOT}/*/TKernel.lib")
    list(GET _occt_kernel 0 _occt_kernel)
    get_filename_component(OCCT_LIBDIR "${_occt_kernel}" DIRECTORY)
    message(STATUS "OpenCascade headers: ${OCCT_INCLUDE}")
    message(STATUS "OpenCascade libs:    ${OCCT_LIBDIR}")

    add_executable(StepMesher src/stepmesher/main.cpp src/core/loaders.cpp src/core/threemf.cpp src/core/zip.cpp
        src/shell/version.rc)
    target_compile_definitions(StepMesher PRIVATE ${MP_VERSION_DEFS} MP_STEPMESHER)
    target_include_directories(StepMesher PRIVATE "${OCCT_INCLUDE}")
    target_link_directories(StepMesher PRIVATE "${OCCT_LIBDIR}")
    # OpenCascade's DLLs use the dynamic CRT.
    set_property(TARGET StepMesher PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
    target_link_libraries(StepMesher PRIVATE
        TKDESTEP TKRWMesh TKXCAF TKLCAF TKCAF TKCDF TKVCAF TKV3d TKService TKXSBase TKShHealing TKMesh
        TKTopAlgo TKGeomAlgo TKBRep TKGeomBase TKG3d TKG2d TKMath TKernel TKDE)
endif()
