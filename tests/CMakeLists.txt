if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    add_executable(atomicwrite_windows_tests windows.c)
    set_target_properties(atomicwrite_windows_tests PROPERTIES
        C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
    target_link_libraries(atomicwrite_windows_tests PRIVATE atomicwrite::atomicwrite)
    if(BUILD_SHARED_LIBS)
        add_custom_command(TARGET atomicwrite_windows_tests POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:atomicwrite>" "$<TARGET_FILE_DIR:atomicwrite_windows_tests>")
    endif()
    foreach(case basic unicode locked_destination exclusive_race)
        add_test(NAME atomicwrite.${case} COMMAND atomicwrite_windows_tests ${case})
        set_tests_properties(atomicwrite.${case} PROPERTIES TIMEOUT 30)
    endforeach()
else()
    add_executable(atomicwrite_tests basic.c test_support.c)
    target_link_libraries(atomicwrite_tests PRIVATE atomicwrite::atomicwrite)

    add_executable(atomicwrite_process_tests processes.c test_support.c)
    target_link_libraries(atomicwrite_process_tests PRIVATE atomicwrite::atomicwrite)

    # Compile the backend with syscall substitutes solely for fault-injection tests.
    add_executable(atomicwrite_fault_tests faults.c test_support.c ../${atomicwrite_backend})
    target_include_directories(atomicwrite_fault_tests PRIVATE . ../include)
    target_compile_definitions(atomicwrite_fault_tests PRIVATE ATOMICWRITE_TEST_SYSCALLS)
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        target_link_libraries(atomicwrite_fault_tests PRIVATE libcocoa::darwin_files)
    endif()

    set_target_properties(atomicwrite_tests atomicwrite_process_tests atomicwrite_fault_tests
        PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)

    foreach(case create replace conflict empty append rewrite cancel paths)
        add_test(NAME atomicwrite.${case} COMMAND atomicwrite_tests ${case})
    endforeach()
    foreach(case exclusive_race reader_during_replace)
        add_test(NAME atomicwrite.${case} COMMAND atomicwrite_process_tests ${case})
        set_tests_properties(atomicwrite.${case} PROPERTIES TIMEOUT 30)
    endforeach()
    set(platform_fault exclusive_capability_missing)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(platform_fault directory_sync_failure)
        target_compile_definitions(atomicwrite_fault_tests PRIVATE _FILE_OFFSET_BITS=64)
    endif()
    foreach(case short_io write_failure rewrite_failure sync_failure close_failure publish_failure
                 exclusive_unsupported cleanup_failure published_cleanup_failure ${platform_fault})
        add_test(NAME atomicwrite.${case} COMMAND atomicwrite_fault_tests ${case})
    endforeach()
endif()

if(NOT CMAKE_CROSSCOMPILING)
    add_test(NAME atomicwrite.installed_package
        COMMAND "${CMAKE_COMMAND}"
            "-Dbuild_dir=${PROJECT_BINARY_DIR}"
            "-Dsource_dir=${CMAKE_CURRENT_SOURCE_DIR}/consumer"
            "-Dconfig=$<CONFIG>"
            "-Dctest=${CMAKE_CTEST_COMMAND}"
            "-Dbin_dir=${CMAKE_INSTALL_BINDIR}"
            "-Dlibcocoa_dir=${libcocoa_DIR}"
            "-Dgenerator=${CMAKE_GENERATOR}"
            "-Dgenerator_platform=${CMAKE_GENERATOR_PLATFORM}"
            "-Dgenerator_toolset=${CMAKE_GENERATOR_TOOLSET}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/check_install.cmake")
    set_tests_properties(atomicwrite.installed_package PROPERTIES TIMEOUT 120)
endif()
