# Standalone and CoreLib-backed C++ unit tests run by CTest (and GitHub Actions).
set(FS_TEST_ROOT "${CMAKE_SOURCE_DIR}")

function(fs_add_standalone_test name source)
	add_executable(${name} ${source})
	target_compile_definitions(${name} PRIVATE UNICODE _UNICODE NOMINMAX)
	target_include_directories(${name} PRIVATE "${FS_TEST_ROOT}/src" "${FS_TEST_ROOT}/src/libtools" "${FS_TEST_ROOT}/extern" "${CMAKE_BINARY_DIR}/generated")
	target_link_libraries(${name} PRIVATE ${ARGN})
	set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
endfunction()

function(fs_add_core_test name source)
	add_executable(${name} ${source})
	target_link_libraries(${name} PRIVATE CoreLib)
	set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
endfunction()

# Pure standalone header tests
fs_add_standalone_test(test_rules test_rules.cpp user32 ws2_32 shell32 ole32 oleaut32 uuid advapi32)
add_test(NAME test_rules COMMAND test_rules WORKING_DIRECTORY "${FS_TEST_ROOT}")

fs_add_standalone_test(test_twocaps test_twocaps.cpp user32)
add_test(NAME test_twocaps COMMAND test_twocaps WORKING_DIRECTORY "${FS_TEST_ROOT}")

fs_add_standalone_test(test_sign test_sign.cpp user32 ole32)
add_test(NAME test_sign COMMAND test_sign WORKING_DIRECTORY "${FS_TEST_ROOT}")

fs_add_standalone_test(test_uk test_uk.cpp user32 ole32)
add_test(NAME test_uk COMMAND test_uk WORKING_DIRECTORY "${FS_TEST_ROOT}")

fs_add_standalone_test(test_update test_update.cpp shell32 ole32 oleaut32 uuid advapi32)
add_test(NAME test_update COMMAND test_update --offline WORKING_DIRECTORY "${FS_TEST_ROOT}")

fs_add_standalone_test(test_console test_console.cpp user32)
add_test(NAME test_console COMMAND test_console WORKING_DIRECTORY "${FS_TEST_ROOT}")

fs_add_standalone_test(test_field_text test_field_text.cpp user32 ole32 oleaut32)
add_test(NAME test_field_text COMMAND test_field_text WORKING_DIRECTORY "${FS_TEST_ROOT}")

fs_add_standalone_test(test_mousecursor test_mousecursor.cpp user32 gdi32 ole32 windowscodecs)
add_test(NAME test_mousecursor COMMAND test_mousecursor WORKING_DIRECTORY "${FS_TEST_ROOT}")

fs_add_standalone_test(test_menu test_menu.cpp user32 advapi32)
add_test(NAME test_menu COMMAND test_menu WORKING_DIRECTORY "${FS_TEST_ROOT}")

add_executable(test_recorder test_recorder.cpp "${FS_TEST_ROOT}/settings/src/recorder.cpp")
target_include_directories(test_recorder PRIVATE "${FS_TEST_ROOT}/settings/src")
set_target_properties(test_recorder PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
add_test(NAME test_recorder COMMAND test_recorder WORKING_DIRECTORY "${FS_TEST_ROOT}")

add_executable(test_autoswitch test_autoswitch.cpp "${FS_TEST_ROOT}/src/AutoSwitchEngine.cpp")
target_compile_definitions(test_autoswitch PRIVATE UNICODE _UNICODE NOMINMAX)
target_include_directories(test_autoswitch PRIVATE "${FS_TEST_ROOT}/src" "${FS_TEST_ROOT}/src/libtools" "${FS_TEST_ROOT}/extern" "${CMAKE_BINARY_DIR}/generated")
target_link_libraries(test_autoswitch PRIVATE user32 ole32 windowsapp shell32 oleaut32 uuid advapi32)
set_target_properties(test_autoswitch PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
add_test(NAME test_autoswitch_unit COMMAND test_autoswitch --unit --no-spellcheck WORKING_DIRECTORY "${FS_TEST_ROOT}")

add_executable(test_backtrack_learner test_backtrack_learner.cpp "${FS_TEST_ROOT}/src/BacktrackLearner.cpp" "${FS_TEST_ROOT}/src/AutoSwitchEngine.cpp")
target_compile_definitions(test_backtrack_learner PRIVATE UNICODE _UNICODE NOMINMAX)
target_include_directories(test_backtrack_learner PRIVATE "${FS_TEST_ROOT}/src" "${FS_TEST_ROOT}/src/libtools" "${FS_TEST_ROOT}/extern" "${CMAKE_BINARY_DIR}/generated")
target_link_libraries(test_backtrack_learner PRIVATE user32 ole32 windowsapp shell32 oleaut32 uuid advapi32)
set_target_properties(test_backtrack_learner PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
add_test(NAME test_backtrack_learner COMMAND test_backtrack_learner WORKING_DIRECTORY "${FS_TEST_ROOT}")

# CoreLib-backed tests
fs_add_core_test(test_words test_words.cpp)
add_test(NAME test_words COMMAND test_words WORKING_DIRECTORY "${FS_TEST_ROOT}")

fs_add_core_test(test_hold test_hold.cpp)
add_test(NAME test_hold COMMAND test_hold WORKING_DIRECTORY "${FS_TEST_ROOT}")

fs_add_core_test(test_log test_log.cpp)
add_test(NAME test_log COMMAND test_log WORKING_DIRECTORY "${FS_TEST_ROOT}")

fs_add_core_test(test_caret test_caret.cpp)
add_custom_command(TARGET test_caret POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_directory "${FS_TEST_ROOT}/bin_files/flags" "${CMAKE_BINARY_DIR}/tests/flags")
add_test(NAME test_caret COMMAND test_caret WORKING_DIRECTORY "${FS_TEST_ROOT}")
