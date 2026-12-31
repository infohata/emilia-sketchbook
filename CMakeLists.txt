cmake_minimum_required(VERSION 3.25)
project(sketchbook CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_compile_options(-Wall -Wextra -Wpedantic)

if(EMSCRIPTEN)
  add_library(SDL3::SDL3 INTERFACE IMPORTED)
  target_compile_options(SDL3::SDL3 INTERFACE --use-port=sdl3)
  target_link_options(SDL3::SDL3 INTERFACE --use-port=sdl3)
  add_compile_options(-fwasm-exceptions)
  add_link_options(-fwasm-exceptions)
  set(SDL3_FOUND TRUE)
else()
  find_package(SDL3 QUIET CONFIG)
  find_package(OpenGL QUIET)
endif()

if(NOT SDL3_FOUND)
  message(FATAL_ERROR "SDL3 is required. On Debian/Ubuntu install libsdl3-dev, or build SDL3 from source.")
endif()

add_library(imgui STATIC
  third_party/imgui/imgui.cpp
  third_party/imgui/imgui_draw.cpp
  third_party/imgui/imgui_tables.cpp
  third_party/imgui/imgui_widgets.cpp
  third_party/imgui/backends/imgui_impl_sdl3.cpp
  third_party/imgui/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui SYSTEM PUBLIC third_party/imgui)
target_compile_options(imgui PRIVATE -w)
target_link_libraries(imgui PUBLIC SDL3::SDL3)
if(EMSCRIPTEN)
  target_compile_definitions(imgui PUBLIC IMGUI_IMPL_OPENGL_ES3)
endif()

add_executable(sketchbook src/main.cpp src/app.cpp src/pen.cpp src/probe.cpp src/canvas.cpp src/gl_api.cpp src/png_write.cpp)
target_include_directories(sketchbook PRIVATE src)
target_link_libraries(sketchbook PRIVATE imgui)
if(EMSCRIPTEN)
  target_compile_definitions(sketchbook PRIVATE IMGUI_IMPL_OPENGL_ES3)
else()
  target_link_libraries(sketchbook PRIVATE OpenGL::GL)
endif()

configure_file(third_party/roboto/Roboto-Medium.ttf Roboto-Medium.ttf COPYONLY)

if(EMSCRIPTEN)
  set_target_properties(sketchbook PROPERTIES OUTPUT_NAME index SUFFIX .html
    LINK_DEPENDS ${CMAKE_SOURCE_DIR}/web/index.html)
  target_link_options(sketchbook PRIVATE
    --shell-file ${CMAKE_SOURCE_DIR}/web/index.html
    -sALLOW_MEMORY_GROWTH=1
    -sENVIRONMENT=web
    -sMIN_WEBGL_VERSION=2
    -sMAX_WEBGL_VERSION=2
    -sFULL_ES3=1
    -sEXPORTED_FUNCTIONS=_main,_pen_on_event,_probe_on_text,_sketch_debug,_sketch_set_brush,_sketch_clear,_sketch_import_rgba,_sketch_write_layer,_sketch_set_layer_visible,_sketch_set_layer_opacity,_sketch_select_layer,_sketch_restore_done,_sketch_flush_save,_sketch_show_layers,_sketch_show_picker,_sketch_show_more,_sketch_show_gallery,_sketch_reset_document,_sketch_add_layer,_sketch_debug_layout,_sketch_set_eyedropper,_sketch_set_bright,_sketch_set_rgb,_sketch_debug_pixel,_malloc,_free
    -sEXPORTED_RUNTIME_METHODS=UTF8ToString,ccall,stringToNewUTF8,HEAPU8
    "SHELL:--preload-file \"${CMAKE_BINARY_DIR}/Roboto-Medium.ttf@/Roboto-Medium.ttf\"")
endif()
