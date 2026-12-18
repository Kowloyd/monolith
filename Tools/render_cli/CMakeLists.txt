# render_cli — renders MATTER to a WAV file without JUCE or a host.
add_executable (render_cli main.cpp)
target_link_libraries (render_cli PRIVATE monolith::matter monolith::events monolith::analog monolith::sample monolith::supersaw)
target_compile_options (render_cli PRIVATE ${MONOLITH_WARNINGS})
