cmake_minimum_required(VERSION 3.28)
project(bitmap LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(bitmap_modules STATIC)
add_library(bitmap_app OBJECT main.cpp)
target_link_libraries(bitmap_app PRIVATE bitmap_modules)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT MSVC)
    # Build named modules explicitly on Clang, including Apple tools without clang-scan-deps.
    set_target_properties(bitmap_app PROPERTIES CXX_SCAN_FOR_MODULES OFF)
    set_target_properties(bitmap_modules PROPERTIES LINKER_LANGUAGE CXX)
    string(TOUPPER "${CMAKE_BUILD_TYPE}" build_type)
    separate_arguments(driver_flags NATIVE_COMMAND "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${build_type}}")
    if(CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang")
        list(APPEND driver_flags -fcxx-modules)
        target_compile_options(bitmap_modules INTERFACE -fcxx-modules)
    endif()

    function(add_clang_module name source)
        set(pcm "${CMAKE_CURRENT_BINARY_DIR}/${name}.pcm")
        set(object "${CMAKE_CURRENT_BINARY_DIR}/${name}.o")
        set(depfile "${CMAKE_CURRENT_BINARY_DIR}/${name}.d")
        set(input "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
        foreach(dependency IN LISTS ARGN)
            set(module_file "${CMAKE_CURRENT_BINARY_DIR}/${dependency}.pcm")
            list(APPEND imports "-fmodule-file=${dependency}=${module_file}")
            list(APPEND module_dependencies "${module_file}")
        endforeach()

        add_custom_command(
            OUTPUT "${object}" "${pcm}"
            COMMAND "${CMAKE_CXX_COMPILER}" ${driver_flags} "-std=c++${CMAKE_CXX_STANDARD}"
                    ${imports} -MD -MF "${depfile}" -MT "${object}"
                    "-fmodule-output=${pcm}" -c "${input}" -o "${object}"
            DEPENDS "${input}" ${module_dependencies}
            DEPFILE "${depfile}"
            VERBATIM
        )
        set_source_files_properties("${object}" PROPERTIES EXTERNAL_OBJECT TRUE)
        target_sources(bitmap_modules PRIVATE "${object}")
        target_compile_options(bitmap_modules INTERFACE "-fmodule-file=${name}=${pcm}")
        set_property(SOURCE main.cpp APPEND PROPERTY OBJECT_DEPENDS "${pcm}")
    endfunction()

    add_clang_module(bitmap.histogram histogram.cppm)
    add_clang_module(bitmap.image bitmap.cppm bitmap.histogram)
else()
    target_sources(bitmap_modules PUBLIC
        FILE_SET CXX_MODULES FILES histogram.cppm bitmap.cppm
    )
endif()

foreach(program IN ITEMS bitmap bmp_reader)
    add_executable(${program} $<TARGET_OBJECTS:bitmap_app>)
    target_link_libraries(${program} PRIVATE bitmap_modules)
endforeach()
