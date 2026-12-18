# monolith_sample — Engine Three, the Sample Synth. Depends only on monolith_core.
add_library (monolith_sample STATIC
    src/SampleEngine.cpp
    src/Transform.cpp)
add_library (monolith::sample ALIAS monolith_sample)

target_include_directories (monolith_sample PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries (monolith_sample PUBLIC monolith::core)
# Signalsmith Stretch + Linear (MIT, vendored, header-only); used only inside this library.
target_include_directories (monolith_sample SYSTEM PRIVATE
    ${PROJECT_SOURCE_DIR}/ThirdParty/signalsmith-stretch
    ${PROJECT_SOURCE_DIR}/ThirdParty/include)
target_compile_options (monolith_sample PRIVATE ${MONOLITH_WARNINGS})
