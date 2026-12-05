cmake_minimum_required(VERSION 3.16)
project(MHC LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(MHC WIN32
    src/main.cpp
    src/common.cpp
    src/json.cpp
    src/zip.cpp
    src/http.cpp
    src/gdfinder.cpp
    src/patch.cpp
    src/license.cpp
    src/worker.cpp
    src/gfx.cpp
    src/widgets.cpp
    app.rc
)

target_include_directories(MHC PRIVATE src)
target_compile_definitions(MHC PRIVATE UNICODE _UNICODE)
target_link_libraries(MHC PRIVATE
    winhttp bcrypt comctl32 shell32 ole32 uxtheme user32 gdi32 gdiplus dwmapi uuid)

if (MSVC)
    target_compile_options(MHC PRIVATE /W3 /utf-8 /EHsc)
    set_property(TARGET MHC PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(MHC PRIVATE /MANIFEST:NO)
else ()
    target_compile_options(MHC PRIVATE -O2)
    target_link_options(MHC PRIVATE
        -municode -mwindows -static -static-libgcc -static-libstdc++)
endif ()
