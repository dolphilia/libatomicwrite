cmake_minimum_required(VERSION 3.21)
project(atomicwrite VERSION 0.1.0 LANGUAGES C)

if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    set(atomicwrite_backend src/atomicwrite_windows.c)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin" OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(atomicwrite_backend src/atomicwrite_posix.c)
else()
    message(FATAL_ERROR "libatomicwrite requires Windows, macOS, or Linux")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND CMAKE_OSX_DEPLOYMENT_TARGET AND
        CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS 10.12)
    message(FATAL_ERROR "libatomicwrite requires a macOS deployment target of 10.12 or later")
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

add_library(atomicwrite ${atomicwrite_backend})
add_library(atomicwrite::atomicwrite ALIAS atomicwrite)
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    if(NOT TARGET libcocoa::darwin_files)
        find_package(libcocoa CONFIG REQUIRED)
    endif()
    target_link_libraries(atomicwrite PRIVATE libcocoa::darwin_files)
    if(NOT BUILD_SHARED_LIBS)
        set(atomicwrite_package_needs_libcocoa TRUE)
    endif()
endif()
set_target_properties(atomicwrite PROPERTIES
    C_STANDARD 17
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR}
)
if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    set_target_properties(atomicwrite PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS YES)
    target_link_libraries(atomicwrite PRIVATE bcrypt)
endif()
target_include_directories(atomicwrite PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
)

set(atomicwrite_package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/atomicwrite")
configure_package_config_file(cmake/atomicwriteConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/atomicwriteConfig.cmake"
    INSTALL_DESTINATION "${atomicwrite_package_dir}"
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/atomicwriteConfigVersion.cmake"
    COMPATIBILITY SameMinorVersion
)
install(TARGETS atomicwrite EXPORT atomicwriteTargets)
install(FILES include/atomicwrite/atomicwrite.h
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/atomicwrite")
install(EXPORT atomicwriteTargets NAMESPACE atomicwrite::
    DESTINATION "${atomicwrite_package_dir}")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/atomicwriteConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/atomicwriteConfigVersion.cmake"
    DESTINATION "${atomicwrite_package_dir}"
)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include(CTest)
    set(atomicwrite_default_examples ON)
else()
    set(atomicwrite_default_examples OFF)
endif()
option(ATOMICWRITE_BUILD_EXAMPLES "Build the libatomicwrite example" ${atomicwrite_default_examples})

if(ATOMICWRITE_BUILD_EXAMPLES)
    add_executable(atomicwrite_example examples/save.c)
    set_target_properties(atomicwrite_example PROPERTIES
        C_STANDARD 99 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
    target_link_libraries(atomicwrite_example PRIVATE atomicwrite::atomicwrite)
    if(MINGW)
        target_link_options(atomicwrite_example PRIVATE -municode)
    endif()
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND BUILD_TESTING)
    add_subdirectory(tests)
endif()
