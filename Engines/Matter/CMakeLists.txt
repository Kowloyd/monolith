# monolith_matter — MATTER engine. Depends only on monolith_core.
add_library (monolith_matter STATIC
    src/Materials.cpp
    src/Shapes.cpp
    src/MatterEngine.cpp)
add_library (monolith::matter ALIAS monolith_matter)

target_include_directories (monolith_matter PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries (monolith_matter PUBLIC monolith::core)
target_compile_options (monolith_matter PRIVATE ${MONOLITH_WARNINGS})
