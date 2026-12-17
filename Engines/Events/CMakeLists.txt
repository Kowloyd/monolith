# monolith_events — Sound Event Generator. Depends on monolith_core and monolith_matter.
add_library (monolith_events STATIC
    src/Generators.cpp
    src/EventEngine.cpp)
add_library (monolith::events ALIAS monolith_events)

target_include_directories (monolith_events PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries (monolith_events PUBLIC monolith::core monolith::matter)
target_compile_options (monolith_events PRIVATE ${MONOLITH_WARNINGS})
