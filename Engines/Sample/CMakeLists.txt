# monolith_sample — Engine Three, the Sample Synth. Depends only on monolith_core.
add_library (monolith_sample STATIC
    src/SampleEngine.cpp)
add_library (monolith::sample ALIAS monolith_sample)

target_include_directories (monolith_sample PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries (monolith_sample PUBLIC monolith::core)
target_compile_options (monolith_sample PRIVATE ${MONOLITH_WARNINGS})
