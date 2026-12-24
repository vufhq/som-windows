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
  src/account.cpp
  src/app_model.cpp
  src/async.cpp
  src/audio_host.cpp
  src/audio_player.cpp
  src/audio_track.cpp
  src/autoplay.cpp
  src/catalog.cpp
  src/dates.cpp
  src/files.cpp
  src/format.cpp
  src/genre.cpp
  src/http_cache.cpp
  src/json.cpp
  src/library.cpp
  src/listening_log.cpp
  src/lyrics.cpp
  src/model.cpp
  src/music_server.cpp
  src/net.cpp
  src/network_watch.cpp
  src/now_playing.cpp
  src/picture.cpp
  src/player.cpp
  src/playlist.cpp
  src/playlist_store.cpp
  src/recommender.cpp
  src/secrets.cpp
  src/server_index.cpp
  src/server_music.cpp
  src/settings.cpp
  src/shell.cpp
  src/song_stream.cpp
  src/speakers.cpp
  src/system_controls.cpp
  src/text.cpp
  src/update.cpp
)
target_include_directories(som_core PUBLIC src)

# som signs in to a Supabase project, named in config/supabase.conf, which is not committed: copy
# config/supabase.example.conf and fill it in. Without it som builds, and says it isn't connected.
set(SOM_SUPABASE_PROJECT "")
set(SOM_SUPABASE_KEY "")
set(SOM_SUPABASE_CONF ${CMAKE_SOURCE_DIR}/config/supabase.conf CACHE FILEPATH "The project and publishable key som signs in to")
if(EXISTS ${SOM_SUPABASE_CONF})
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SOM_SUPABASE_CONF})
  foreach(name SOM_SUPABASE_PROJECT SOM_SUPABASE_KEY)
    file(STRINGS ${SOM_SUPABASE_CONF} line REGEX "^[ \t]*${name}[ \t]*=" LIMIT_COUNT 1)
    if(line MATCHES "=[ \t]*([^ \t]+)")
      set(${name} ${CMAKE_MATCH_1})
    endif()
  endforeach()
  # A secret or service-role key bypasses row-level security, so it must never end up in som.exe.
  if(NOT SOM_SUPABASE_KEY MATCHES "^sb_publishable_[A-Za-z0-9_-]+$" OR NOT SOM_SUPABASE_PROJECT MATCHES "^[a-z0-9]+$")
    message(WARNING "config/supabase.conf needs a project ref and a publishable key (sb_publishable_...). som is built without accounts.")
    set(SOM_SUPABASE_PROJECT "")
    set(SOM_SUPABASE_KEY "")
  endif()
endif()
set_source_files_properties(src/account.cpp PROPERTIES COMPILE_DEFINITIONS
  "SOM_SUPABASE_PROJECT=\"${SOM_SUPABASE_PROJECT}\";SOM_SUPABASE_KEY=\"${SOM_SUPABASE_KEY}\"")
if(SOM_BUILD_TESTS)
  target_compile_definitions(som_core PRIVATE SOM_DEVELOPMENT)
endif()
target_link_libraries(som_core PUBLIC winhttp ws2_32 iphlpapi crypt32 bcrypt icu shell32 ole32 oleaut32 propsys advapi32 windowscodecs
  mfplat mfreadwrite mfuuid delayimp mmdevapi avrt runtimeobject shcore shlwapi)
# Windows' "N" editions have no Media Foundation until it is added; som still has to start and say so.
target_link_options(som_core INTERFACE /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll /IGNORE:4199)

add_library(imgui STATIC
  ${IMGUI_DIR}/imgui.cpp
  ${IMGUI_DIR}/imgui_draw.cpp
  ${IMGUI_DIR}/imgui_tables.cpp
  ${IMGUI_DIR}/imgui_widgets.cpp
)
target_include_directories(imgui PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends)

# How som looks, without its screens: words and symbols, the smoke, the genre cards and glass. The shaders are
# compiled here, so the app never waits for them.
find_program(SOM_FXC fxc REQUIRED PATHS "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64"
  "$ENV{WindowsSdkVerBinPath}/x64" DOC "The HLSL compiler that comes with the Windows SDK")
set(SOM_SHADERS)
function(som_shader file profile)
  foreach(entry ${ARGN})
    set(out ${CMAKE_BINARY_DIR}/shaders/shaders/${entry}.h)
    add_custom_command(OUTPUT ${out}
      COMMAND ${SOM_FXC} /nologo /T ${profile} /E ${entry} /O3 /WX /Fh ${out} /Vn k_${entry} ${CMAKE_SOURCE_DIR}/src/shaders/${file}
      DEPENDS src/shaders/${file} src/shaders/screen.hlsli VERBATIM)
    list(APPEND SOM_SHADERS ${out})
  endforeach()
  set(SOM_SHADERS ${SOM_SHADERS} PARENT_SCOPE)
endfunction()
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/shaders/shaders)
som_shader(screen.hlsl vs_4_0 screen_vertex)
som_shader(glass.hlsl ps_4_0 glass_shrink glass_blur)
som_shader(tone.hlsl ps_4_0 tone)
som_shader(seersucker.hlsl ps_4_0 seersucker_field seersucker_post)
som_shader(smoke.hlsl ps_4_0 smoke_colour)
som_shader(smoke.hlsl cs_5_0 smoke_advect smoke_divergence smoke_pressure smoke_project smoke_resample)

add_library(som_look STATIC
  src/backdrop.cpp
  src/gpu.cpp
  src/icons.cpp
  src/seersucker.cpp
  src/smoke.cpp
  src/type.cpp
  ${SOM_SHADERS}
)
target_include_directories(som_look PRIVATE ${CMAKE_BINARY_DIR}/shaders)
target_link_libraries(som_look PUBLIC som_core imgui d3d11 d2d1 dwrite windowscodecs)

# The interface: every screen, and what they are made of. The window itself is in main.cpp, so the tests can run
# all of this without one.
add_library(som_ui STATIC
  src/artwork.cpp
  src/ui/account_views.cpp
  src/ui/album_pages.cpp
  src/ui/commands.cpp
  src/ui/dialog.cpp
  src/ui/explore.cpp
  src/ui/full_player.cpp
  src/ui/home.cpp
  src/ui/kit.cpp
  src/ui/library_pages.cpp
  src/ui/menu.cpp
  src/ui/panel.cpp
  src/ui/parts.cpp
  src/ui/player_bar.cpp
  src/ui/playlist_page.cpp
  src/ui/search.cpp
  src/ui/settings_panel.cpp
  src/ui/window.cpp
)
target_link_libraries(som_ui PUBLIC som_core som_look imgui)

add_executable(som WIN32
  src/main.cpp
  resources/som.rc
  ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
  ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
)
target_link_libraries(som PRIVATE som_ui dxgi d3dcompiler dwmapi)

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
