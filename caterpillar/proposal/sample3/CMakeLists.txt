include_directories(catch2) # v2.6.0

file(GLOB_RECURSE FILENAMES *.cpp)

add_executable(run_sample3 ${FILENAMES})
target_link_libraries(run_sample3 caterpillar)
target_compile_definitions(run_sample3 PUBLIC BENCHMARKS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/benchmarks")