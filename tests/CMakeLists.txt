# The regression tests. `ctest -j` runs every group at once; none of them needs the internet, a music
# server or an account. som_tests <group> [name] runs one group, or one test, by hand.
set(SRC ${CMAKE_SOURCE_DIR}/src)

add_executable(som_tests
  test_main.cpp fake_http.cpp
  json_tests.cpp async_tests.cpp secrets_tests.cpp net_tests.cpp
  ${SRC}/json.cpp ${SRC}/async.cpp ${SRC}/files.cpp ${SRC}/secrets.cpp ${SRC}/net.cpp ${SRC}/http_cache.cpp)
target_link_libraries(som_tests PRIVATE winhttp ws2_32 iphlpapi crypt32)

set(SOM_TEST_TARGETS som_tests)
foreach(target ${SOM_TEST_TARGETS})
  target_include_directories(${target} PRIVATE ${SRC} ${CMAKE_CURRENT_SOURCE_DIR} ${IMGUI_DIR})
  target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
    SOM_VERSION="${PROJECT_VERSION}" IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
  target_compile_options(${target} PRIVATE /utf-8 /permissive- /W3 /MP)
  if(SOM_TEST_ASAN)
    target_compile_options(${target} PRIVATE /fsanitize=address /Zi)
    target_link_options(${target} PRIVATE /DEBUG /INCREMENTAL:NO)
  endif()
endforeach()

# One CTest entry per group, so they run side by side.
set(SOM_TEST_GROUPS json async secrets files net net_time net_total)
foreach(group ${SOM_TEST_GROUPS})
  add_test(NAME ${group} COMMAND som_tests ${group})
  set_tests_properties(${group} PROPERTIES TIMEOUT 120)
  if(SOM_TEST_ASAN)
    get_filename_component(som_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    set_tests_properties(${group} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${som_compiler_dir}")
  endif()
endforeach()

# The 0.5 app's own tests, until each part they cover is replaced.
add_executable(som_model_tests
  model_tests.cpp ${SRC}/catalog.cpp ${SRC}/json.cpp ${SRC}/draw.cpp ${SRC}/async.cpp
  ${IMGUI_DIR}/imgui.cpp ${IMGUI_DIR}/imgui_draw.cpp ${IMGUI_DIR}/imgui_tables.cpp ${IMGUI_DIR}/imgui_widgets.cpp)
target_include_directories(som_model_tests PRIVATE ${SRC} ${IMGUI_DIR} ${WEBVIEW2_DIR}/include)
target_compile_definitions(som_model_tests PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
  SOM_VERSION="${PROJECT_VERSION}" IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_compile_options(som_model_tests PRIVATE /utf-8 /permissive- /W3 /MP)
target_link_libraries(som_model_tests PRIVATE shell32 ole32 advapi32 bcrypt)
if(SOM_TEST_ASAN)
  target_compile_options(som_model_tests PRIVATE /fsanitize=address /Zi)
  target_link_options(som_model_tests PRIVATE /DEBUG /INCREMENTAL:NO)
endif()
add_test(NAME model COMMAND som_model_tests)
if(SOM_TEST_ASAN)
  set_tests_properties(model PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${som_compiler_dir}")
endif()
