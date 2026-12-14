cmake_minimum_required(VERSION 3.28)
project(idx_list LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(indexed_list STATIC indexed_list.cpp)
target_include_directories(indexed_list PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

foreach(program IN ITEMS list_builder index_builder index_search deduplicate_list)
    add_executable(${program} ${program}.cpp)
    target_link_libraries(${program} PRIVATE indexed_list)
endforeach()
