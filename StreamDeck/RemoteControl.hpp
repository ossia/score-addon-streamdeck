#pragma once
#include "AudioWidgets.hpp"
#include "DeviceTreeWidgets.hpp"
#include "ParameterBank.hpp"
#include "PlaybackWidgets.hpp"
#include "PresetWidgets.hpp"
#include "StudioWidgets.hpp"

namespace StreamDeck
{
class Engine;

class RemoteControl final : public QObject
{
public:
  RemoteControl(const score::DocumentContext& doc, Engine& engine);
  void pageChanged();
  void release(int key);
  void stopJog() { m_playback.stopJog(); }
  void press(RemoteWidget widget, int row, int delta = 0);
  Style style(const RemoteWidget& widget, int row, bool pressed, bool live);
  ParameterBank bank;

private:
  void monitor(const RemoteWidget& widget, Style& style);
  bool pending(const RemoteWidget& w) const;
  const score::DocumentContext& m_doc;
  Engine& m_engine;
  PlaybackWidgets m_playback;
  StudioWidgets m_studio;
  PresetWidgets m_presets;
  AudioWidgets m_audio;
  DeviceTreeWidgets m_tree;
  QElapsedTimer m_confirmation;
  int m_pendingKey{-1};
  QElapsedTimer m_cpuTimer;
  double m_seconds{};
  QString m_load;
};
}
