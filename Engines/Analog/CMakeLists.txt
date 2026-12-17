# monolith_analog — Engine One's analog section (two CEM-style oscillators). Depends only on monolith_core.
add_library (monolith_analog STATIC
    src/AnalogEngine.cpp)
add_library (monolith::analog ALIAS monolith_analog)

target_include_directories (monolith_analog PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries (monolith_analog PUBLIC monolith::core)
target_compile_options (monolith_analog PRIVATE ${MONOLITH_WARNINGS})
