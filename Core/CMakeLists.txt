# monolith_core — header-only DSP building blocks. No JUCE, no OS headers.
add_library (monolith_core INTERFACE)
add_library (monolith::core ALIAS monolith_core)
target_include_directories (monolith_core INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features (monolith_core INTERFACE cxx_std_20)
