cmake_minimum_required(VERSION 3.13 FATAL_ERROR)

if(NOT TARGET score_lib_base)
  include(ScoreExternalAddon)
endif()

project(score_addon_streamdeck LANGUAGES CXX)

if(NOT TARGET score_plugin_gfx)
  return()
endif()

if(NOT TARGET score_plugin_js)
  return()
endif()

if(DEFINED OSSIA_PROTOCOL_HID AND NOT OSSIA_PROTOCOL_HID)
  return()
endif()

score_common_setup()

set(HDRS
  StreamDeck/AudioWidgets.hpp
  StreamDeck/DeviceTreeWidgets.hpp
  StreamDeck/KeyRepeat.hpp
  StreamDeck/ParameterBank.hpp
  StreamDeck/PlaybackWidgets.hpp
  StreamDeck/PresetWidgets.hpp
  StreamDeck/RemoteWidgets.inc
  StreamDeck/StudioWidgets.hpp
  StreamDeck/ApplicationPlugin.hpp
  StreamDeck/Commands.hpp
  StreamDeck/Deck.hpp
  StreamDeck/Device.hpp
  StreamDeck/Engine.hpp
  StreamDeck/FrameSink.hpp
  StreamDeck/Layout.hpp
  StreamDeck/Model.hpp
  StreamDeck/OutputNode.hpp
  StreamDeck/Protocol.hpp
  StreamDeck/ProtocolFactory.hpp
  StreamDeck/ProtocolSettingsWidget.hpp
  StreamDeck/RemoteControl.hpp
  StreamDeck/Render.hpp
  StreamDeck/Script.hpp
  StreamDeck/SpecificSettings.hpp
  StreamDeck/Editor/ActionList.hpp
  StreamDeck/Editor/ButtonEditor.hpp
  StreamDeck/Editor/ClickInterval.hpp
  StreamDeck/Editor/ColorButton.hpp
  StreamDeck/Editor/DeckView.hpp
  StreamDeck/Editor/Editor.hpp
  StreamDeck/Editor/WheelGuard.hpp
  score_addon_streamdeck.hpp
)

set(STREAMDECK_ENGINE_SOURCES
  StreamDeck/AudioWidgets.cpp
  StreamDeck/DeviceTreeWidgets.cpp
  StreamDeck/ParameterBank.cpp
  StreamDeck/PlaybackWidgets.cpp
  StreamDeck/PresetWidgets.cpp
  StreamDeck/StudioWidgets.cpp
  StreamDeck/Deck.cpp
  StreamDeck/Engine.cpp
  StreamDeck/Layout.cpp
  StreamDeck/Model.cpp
  StreamDeck/RemoteControl.cpp
  StreamDeck/Render.cpp
  StreamDeck/Script.cpp
)

set(SRCS
  ${STREAMDECK_ENGINE_SOURCES}
  StreamDeck/ApplicationPlugin.cpp
  StreamDeck/Commands.cpp
  StreamDeck/Device.cpp
  StreamDeck/FrameSink.cpp
  StreamDeck/OutputNode.cpp
  StreamDeck/Protocol.cpp
  StreamDeck/ProtocolFactory.cpp
  StreamDeck/ProtocolSettingsWidget.cpp
  StreamDeck/SpecificSettingsSerialization.cpp
  StreamDeck/Editor/ActionList.cpp
  StreamDeck/Editor/ButtonEditor.cpp
  StreamDeck/Editor/ColorButton.cpp
  StreamDeck/Editor/DeckView.cpp
  StreamDeck/Editor/Editor.cpp
  score_addon_streamdeck.cpp
)

add_library(score_addon_streamdeck ${SRCS} ${HDRS})
score_generate_command_list_file(score_addon_streamdeck "${HDRS}")

set(STREAMDECK_PLUGINS score_plugin_engine score_plugin_gfx score_plugin_js score_plugin_audio)
if(TARGET score_plugin_recording)
  list(APPEND STREAMDECK_PLUGINS score_plugin_recording)
  add_compile_definitions(STREAMDECK_RECORDING)
endif()
target_link_libraries(score_addon_streamdeck PUBLIC ${STREAMDECK_PLUGINS})

setup_score_plugin(score_addon_streamdeck)

if(SCORE_TESTING AND COMMAND score_add_test)
  score_add_test(score_addon_streamdeck_models GUI STANDALONE
    SOURCES
      tests/ModelTests.cpp
      StreamDeck/Model.cpp
      StreamDeck/Render.cpp
    LIBS
      ${QT_PREFIX}::Gui
  )
  target_include_directories(score_addon_streamdeck_models PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    $<TARGET_PROPERTY:ossia,INTERFACE_INCLUDE_DIRECTORIES>)

  score_add_test(score_addon_streamdeck_remote GUI
    SOURCES tests/RemoteControlTests.cpp StreamDeck/SpecificSettingsSerialization.cpp
            ${STREAMDECK_ENGINE_SOURCES}
    PLUGINS ${STREAMDECK_PLUGINS}
    LIBS score_test_fixtures)
  target_include_directories(score_addon_streamdeck_remote PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
