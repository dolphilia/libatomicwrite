cmake_minimum_required(VERSION 3.21)

set(stage "${build_dir}/package-test/${config}")
set(config_arg)
set(ctest_config_arg)
set(generator_args -G "${generator}")
if(generator_platform)
    list(APPEND generator_args -A "${generator_platform}")
endif()
if(generator_toolset)
    list(APPEND generator_args -T "${generator_toolset}")
endif()
if(config)
    set(config_arg --config "${config}")
    set(ctest_config_arg -C "${config}")
endif()

execute_process(COMMAND "${CMAKE_COMMAND}" --install "${build_dir}"
    --prefix "${stage}/prefix" ${config_arg} COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${source_dir}" -B "${stage}/consumer"
    ${generator_args} "-DCMAKE_PREFIX_PATH=${stage}/prefix" "-Dlibcocoa_DIR=${libcocoa_dir}"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${stage}/consumer" ${config_arg}
    COMMAND_ERROR_IS_FATAL ANY)
if(CMAKE_HOST_WIN32)
    set(ENV{PATH} "${stage}/prefix/${bin_dir};$ENV{PATH}")
endif()
execute_process(COMMAND "${ctest}" --test-dir "${stage}/consumer" ${ctest_config_arg}
    --output-on-failure COMMAND_ERROR_IS_FATAL ANY)
