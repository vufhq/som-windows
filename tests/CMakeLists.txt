# The regression tests. `ctest -j` runs every group at once; none of them needs the internet, a music
# server or an account. som_tests <group> [name] runs one group, or one test, by hand.
add_executable(som_tests
  test_main.cpp fake_account.cpp fake_http.cpp fake_music.cpp
  account_tests.cpp app_model_tests.cpp async_tests.cpp audio_host_tests.cpp audio_tests.cpp catalog_tests.cpp json_tests.cpp library_tests.cpp lyrics_tests.cpp music_server_tests.cpp net_tests.cpp network_watch_tests.cpp now_playing_tests.cpp picture_tests.cpp player_tests.cpp
  playlist_store_tests.cpp playlist_tests.cpp recommender_tests.cpp secrets_tests.cpp server_index_tests.cpp shell_tests.cpp text_tests.cpp update_tests.cpp)
target_include_directories(som_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(som_tests PRIVATE SOM_TEST_AUDIO="${CMAKE_CURRENT_SOURCE_DIR}/audio")
target_link_libraries(som_tests PRIVATE som_core ws2_32)

function(som_test name)
  add_test(NAME ${name} COMMAND ${ARGN})
  set_tests_properties(${name} PROPERTIES TIMEOUT 120)
  if(SOM_TEST_ASAN)
    get_filename_component(compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    set_tests_properties(${name} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${compiler_dir}")
  endif()
endfunction()

# One CTest entry per group, so they run side by side.
foreach(group json async audio audio_host secrets files net net_time net_total network_watch now_playing text library settings lyrics format playlist_order catalog update music_server server_index picture player account playlists app recommender listening autoplay for_you shell)
  som_test(${group} som_tests ${group})
endforeach()

# What the app draws, checked and looked at without a window.
add_library(som_offscreen STATIC offscreen.cpp ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp)
target_include_directories(som_offscreen PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(som_offscreen PUBLIC SOM_TEST_FONTS=L"${CMAKE_SOURCE_DIR}/third_party/inter")
target_link_libraries(som_offscreen PUBLIC som_look d3dcompiler)
add_executable(som_look_sheet look_sheet.cpp)
target_link_libraries(som_look_sheet PRIVATE som_offscreen)
target_link_options(som_look_sheet PRIVATE /ENTRY:wmainCRTStartup)
add_executable(som_look_tests test_main.cpp look_tests.cpp)
target_link_libraries(som_look_tests PRIVATE som_offscreen)
foreach(group smoke seersucker type effects)
  som_test(${group} som_look_tests ${group})
endforeach()

# Every screen, on made-up music. SOM_PICTURES=<folder> keeps a picture of each as it is checked.
add_executable(som_ui_tests test_main.cpp stage.cpp ui_tests.cpp fake_account.cpp fake_http.cpp fake_music.cpp)
target_compile_definitions(som_ui_tests PRIVATE SOM_TEST_AUDIO="${CMAKE_CURRENT_SOURCE_DIR}/audio")
target_link_libraries(som_ui_tests PRIVATE som_offscreen som_ui ws2_32)
foreach(group ui_account ui_home ui_pages ui_search ui_library ui_player ui_settings ui_keys ui_window ui_screens)
  som_test(${group} som_ui_tests ${group})
endforeach()

# For trying the app by hand: a music server and an account service that never leave this PC.
add_executable(som_fake_server fake_server_main.cpp fake_account.cpp fake_http.cpp fake_music.cpp)
target_compile_definitions(som_fake_server PRIVATE SOM_TEST_AUDIO="${CMAKE_CURRENT_SOURCE_DIR}/audio")
target_link_libraries(som_fake_server PRIVATE som_core ws2_32)
