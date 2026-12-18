# monolith_supersaw — Engine Three: unison saws, ladder filter, poly / mono / legato. Depends only on monolith_core.
add_library (monolith_supersaw STATIC
    src/SuperSawEngine.cpp)
add_library (monolith::supersaw ALIAS monolith_supersaw)

target_include_directories (monolith_supersaw PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries (monolith_supersaw PUBLIC monolith::core)
target_compile_options (monolith_supersaw PRIVATE ${MONOLITH_WARNINGS})
