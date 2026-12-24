cmake_minimum_required(VERSION 3.24)
project(som VERSION 0.5.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: the installed app needs no Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/third_party/imgui)

option(SOM_BUILD_TESTS "Build the regression tests and the fake music server" OFF)
option(SOM_TEST_ASAN "Build everything with MSVC AddressSanitizer" OFF)

add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN SOM_VERSION="${PROJECT_VERSION}" IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
add_compile_options(/utf-8 /permissive- /W3 /MP)
if(SOM_TEST_ASAN)
  add_compile_options(/fsanitize=address /Zi)
  add_link_options(/DEBUG /INCREMENTAL:NO)
endif()

# Everything that has no window: models, services and files. The tests use the same library.
add_library(som_core STATIC
  src/app_model.cpp
  src/async.cpp
  src/audio_host.cpp
  src/audio_player.cpp
  src/audio_track.cpp
  src/catalog.cpp
  src/dates.cpp
  src/files.cpp
  src/format.cpp
  src/genre.cpp
  src/http_cache.cpp
  src/json.cpp
  src/library.cpp
  src/lyrics.cpp
  src/model.cpp
  src/music_server.cpp
  src/net.cpp
  src/picture.cpp
  src/player.cpp
  src/playlist.cpp
  src/secrets.cpp
  src/server_index.cpp
  src/server_music.cpp
  src/settings.cpp
  src/song_stream.cpp
  src/speakers.cpp
  src/text.cpp
  src/update.cpp
)
target_include_directories(som_core PUBLIC src)
target_link_libraries(som_core PUBLIC winhttp ws2_32 iphlpapi crypt32 bcrypt icu shell32 ole32 oleaut32 propsys advapi32 windowscodecs
  mfplat mfreadwrite mfuuid delayimp mmdevapi avrt)
# Windows' "N" editions have no Media Foundation until it is added; som still has to start and say so.
target_link_options(som_core INTERFACE /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll /IGNORE:4199)

add_library(imgui STATIC
  ${IMGUI_DIR}/imgui.cpp
  ${IMGUI_DIR}/imgui_draw.cpp
  ${IMGUI_DIR}/imgui_tables.cpp
  ${IMGUI_DIR}/imgui_widgets.cpp
)
target_include_directories(imgui PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends)

add_executable(som WIN32
  src/main.cpp
  src/ui.cpp
  src/draw.cpp
  src/artwork.cpp
  resources/som.rc
  ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
  ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
)
target_link_libraries(som PRIVATE som_core imgui
  d3d11 dxgi d3dcompiler dwmapi shlwapi version)

# The app loads its fonts from beside the executable. Run on every build, including when only they changed.
add_custom_target(som_assets ALL
  DEPENDS som
  COMMAND ${CMAKE_COMMAND} -E remove_directory $<TARGET_FILE_DIR:som>/web
  COMMAND ${CMAKE_COMMAND} -E remove_directory $<TARGET_FILE_DIR:som>/fonts
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/third_party/inter $<TARGET_FILE_DIR:som>/fonts)

if(SOM_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
