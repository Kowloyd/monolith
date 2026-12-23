# DSP tests: plain C++ executable, no test framework to download.
add_executable (monolith_tests TestMain.cpp)
target_link_libraries (monolith_tests PRIVATE monolith::matter monolith::events monolith::analog monolith::sample monolith::supersaw)
target_compile_options (monolith_tests PRIVATE ${MONOLITH_WARNINGS})
target_compile_definitions (monolith_tests PRIVATE _USE_MATH_DEFINES)   # M_PI on MSVC
add_test (NAME monolith_tests COMMAND monolith_tests)
