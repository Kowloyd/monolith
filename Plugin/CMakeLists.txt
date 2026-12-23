# MONOLITH plugin (JUCE). The only layer with plugin-format or OS-specific code.

if (APPLE)
    set (MONOLITH_FORMATS AU VST3 Standalone)
else ()
    set (MONOLITH_FORMATS VST3 Standalone)
endif ()

juce_add_binary_data (monolith_assets
    HEADER_NAME MonolithAssets.h
    NAMESPACE   MonolithAssets
    SOURCES     Resources/logo.png)

juce_add_plugin (MONOLITH
    PRODUCT_NAME               "MONOLITH"
    COMPANY_NAME               "fiftyONE3"
    BUNDLE_ID                  "com.fiftyone3.monolith"
    PLUGIN_MANUFACTURER_CODE   Fone
    PLUGIN_CODE                Mnl1
    FORMATS                    ${MONOLITH_FORMATS}
    IS_SYNTH                   TRUE
    NEEDS_MIDI_INPUT           TRUE
    NEEDS_MIDI_OUTPUT          FALSE
    IS_MIDI_EFFECT             FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD    FALSE
    VST3_CATEGORIES            Instrument Synth
    AU_MAIN_TYPE               kAudioUnitType_MusicDevice)

target_sources (MONOLITH PRIVATE
    PluginProcessor.cpp
    PluginEditor.cpp
    PresetManager.cpp
    SampleLibrary.cpp
    SampleSynthPage.cpp
    SuperSawPage.cpp
    PresetBrowser.cpp
    Widgets.cpp
    MonolithLookAndFeel.cpp)

target_compile_definitions (MONOLITH PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries (MONOLITH
    PRIVATE
        monolith::matter
        monolith::analog
        monolith::sample
        monolith::supersaw
        monolith::events
        monolith_assets
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Optional developer tool: renders the editor to a PNG without a host or a window.
option (MONOLITH_BUILD_GUI_SNAPSHOT "Build gui_snapshot (renders the GUI to PNG)" OFF)
if (MONOLITH_BUILD_GUI_SNAPSHOT)
    juce_add_console_app (gui_snapshot PRODUCT_NAME "gui_snapshot")
    target_sources (gui_snapshot PRIVATE
        ../Tools/gui_snapshot/main.cpp
        PluginProcessor.cpp
        PluginEditor.cpp
    PresetManager.cpp
    SampleLibrary.cpp
    SampleSynthPage.cpp
    SuperSawPage.cpp
    PresetBrowser.cpp
        Widgets.cpp
        MonolithLookAndFeel.cpp)
    target_include_directories (gui_snapshot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions (gui_snapshot PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries (gui_snapshot PRIVATE
        monolith::matter monolith::events monolith::analog monolith::sample monolith::supersaw monolith_assets
        juce::juce_audio_processors juce::juce_audio_formats juce::juce_gui_basics
        juce::juce_recommended_config_flags)
endif ()

# Plugin-layer tests: processor, routing, state and editor, without a host.
option (MONOLITH_BUILD_PLUGIN_TESTS "Build plugin_tests" ON)
if (MONOLITH_BUILD_PLUGIN_TESTS)
    juce_add_console_app (plugin_tests PRODUCT_NAME "plugin_tests")
    target_sources (plugin_tests PRIVATE
        ../Tests/PluginTests.cpp
        PluginProcessor.cpp
        PluginEditor.cpp
    PresetManager.cpp
    SampleLibrary.cpp
    SampleSynthPage.cpp
    SuperSawPage.cpp
    PresetBrowser.cpp
        Widgets.cpp
        MonolithLookAndFeel.cpp)
    target_include_directories (plugin_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions (plugin_tests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 _USE_MATH_DEFINES)   # M_PI on MSVC
    target_link_libraries (plugin_tests PRIVATE
        monolith::matter monolith::events monolith::analog monolith::sample monolith::supersaw monolith_assets
        juce::juce_audio_processors juce::juce_audio_formats juce::juce_gui_basics
        juce::juce_recommended_config_flags)
    add_test (NAME plugin_tests COMMAND plugin_tests)
endif ()

# Demo renderer through the full plugin.
if (MONOLITH_BUILD_PLUGIN_TESTS)
    juce_add_console_app (plugin_render PRODUCT_NAME "plugin_render")
    target_sources (plugin_render PRIVATE
        ../Tools/plugin_render/main.cpp
        PluginProcessor.cpp
        PluginEditor.cpp
    PresetManager.cpp
    SampleLibrary.cpp
    SampleSynthPage.cpp
    SuperSawPage.cpp
    PresetBrowser.cpp
        Widgets.cpp
        MonolithLookAndFeel.cpp)
    target_include_directories (plugin_render PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions (plugin_render PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries (plugin_render PRIVATE
        monolith::matter monolith::events monolith::analog monolith::sample monolith::supersaw monolith_assets
        juce::juce_audio_processors juce::juce_audio_formats juce::juce_gui_basics
        juce::juce_recommended_config_flags)
endif ()

# Showreel: short sections of every engine through the full plugin, on one timeline.
if (MONOLITH_BUILD_PLUGIN_TESTS)
    juce_add_console_app (showreel PRODUCT_NAME "showreel")
    target_sources (showreel PRIVATE
        ../Tools/showreel/main.cpp
        PluginProcessor.cpp
        PluginEditor.cpp
        Widgets.cpp
        MonolithLookAndFeel.cpp
        PresetManager.cpp
        SampleLibrary.cpp
        SampleSynthPage.cpp
        SuperSawPage.cpp
        PresetBrowser.cpp)
    target_include_directories (showreel PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions (showreel PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries (showreel PRIVATE
        monolith::matter monolith::events monolith::analog monolith::sample monolith::supersaw monolith_assets
        juce::juce_audio_processors juce::juce_audio_formats juce::juce_gui_basics
        juce::juce_recommended_config_flags)
endif ()

# Soak: the Phase 8 endurance test (hours of audio through the full plugin, offline), plus the
# spectral-freeze and granular-CPU checks. Off by default: cmake -DMONOLITH_BUILD_SOAK=ON
option (MONOLITH_BUILD_SOAK "Build soak (accelerated endurance test)" OFF)
if (MONOLITH_BUILD_SOAK)
    juce_add_console_app (soak PRODUCT_NAME "soak")
    target_sources (soak PRIVATE
        ../Tools/soak/main.cpp
        PluginProcessor.cpp
        PluginEditor.cpp
        Widgets.cpp
        MonolithLookAndFeel.cpp
        PresetManager.cpp
        SampleLibrary.cpp
        SampleSynthPage.cpp
        SuperSawPage.cpp
        PresetBrowser.cpp)
    target_include_directories (soak PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions (soak PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries (soak PRIVATE
        monolith::matter monolith::events monolith::analog monolith::sample monolith::supersaw monolith_assets
        juce::juce_audio_processors juce::juce_audio_formats juce::juce_gui_basics
        juce::juce_recommended_config_flags)
endif ()

# The tests and tools create a whole MonolithProcessor as a local variable (a DAW always creates it
# on the heap). It is several MB, more than Windows' default 1 MB stack (Linux and macOS give 8 MB),
# so on MSVC these programs get a 32 MB stack. The plugin itself is not affected.
if (MSVC)
    foreach (tool plugin_tests showreel plugin_render soak gui_snapshot)
        if (TARGET ${tool})
            target_link_options (${tool} PRIVATE /STACK:33554432)
        endif ()
    endforeach ()
endif ()
