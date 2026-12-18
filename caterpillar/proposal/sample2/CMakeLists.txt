include_directories(catch2) # v2.6.0

file(GLOB_RECURSE FILENAMES *.cpp)

add_executable(run_sample2 ${FILENAMES})
target_link_libraries(run_sample2 caterpillar)
target_compile_definitions(run_sample2 PUBLIC BENCHMARKS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/benchmarks")