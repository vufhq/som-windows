cmake_minimum_required(VERSION 3.24)
project(som VERSION 0.5.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: the installed app needs no Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/third_party/imgui)
set(WEBVIEW2_DIR ${CMAKE_SOURCE_DIR}/third_party/webview2)

add_executable(som WIN32
  src/main.cpp
  src/ui.cpp
  src/draw.cpp
  src/player.cpp
  src/catalog.cpp
  src/library.cpp
  src/artwork.cpp
  src/net.cpp
  src/http_cache.cpp
  src/async.cpp
  src/files.cpp
  src/secrets.cpp
  src/webview.cpp
  src/json.cpp
  src/settings.cpp
  src/update.cpp
  resources/som.rc
  ${IMGUI_DIR}/imgui.cpp
  ${IMGUI_DIR}/imgui_draw.cpp
  ${IMGUI_DIR}/imgui_tables.cpp
  ${IMGUI_DIR}/imgui_widgets.cpp
  ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
  ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
)

target_include_directories(som PRIVATE src ${IMGUI_DIR} ${IMGUI_DIR}/backends ${WEBVIEW2_DIR}/include)
target_compile_definitions(som PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
  SOM_VERSION="${PROJECT_VERSION}" IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_compile_options(som PRIVATE /utf-8 /permissive- /W3 /MP)
target_link_libraries(som PRIVATE
  d3d11 dxgi d3dcompiler dwmapi shlwapi shell32 ole32 advapi32 version winhttp windowscodecs bcrypt iphlpapi crypt32
  ${WEBVIEW2_DIR}/lib/WebView2LoaderStatic.lib)

# The app loads its player page and fonts from beside the executable.
# Run on every build, including when only the player JavaScript or fonts changed.
add_custom_target(som_assets ALL
  DEPENDS som
  COMMAND ${CMAKE_COMMAND} -E remove_directory $<TARGET_FILE_DIR:som>/web
  COMMAND ${CMAKE_COMMAND} -E remove_directory $<TARGET_FILE_DIR:som>/fonts
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/web $<TARGET_FILE_DIR:som>/web
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/third_party/inter $<TARGET_FILE_DIR:som>/fonts)

option(SOM_BUILD_TESTS "Build the regression tests and the fake music server" OFF)
option(SOM_TEST_ASAN "Enable MSVC AddressSanitizer for the regression tests" OFF)
if(SOM_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
