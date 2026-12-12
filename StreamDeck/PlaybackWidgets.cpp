#include "PlaybackWidgets.hpp"
#include "KeyRepeat.hpp"

#include <Engine/ApplicationPlugin.hpp>
#include <Execution/ExecutionController.hpp>
#include <Scenario/Application/Menus/MusicalPosition.hpp>
#include <Scenario/Application/ScenarioActions.hpp>
#include <Scenario/Document/Interval/IntervalModel.hpp>

#if defined(STREAMDECK_RECORDING)
#include <Recording/Engine/Metronome.hpp>
#include <Recording/Settings/RecordingSettings.hpp>
#endif

#include <score/actions/ActionManager.hpp>
#include <score/application/GUIApplicationContext.hpp>
#include <score/document/DocumentContext.hpp>

#include <ossia/detail/flicks.hpp>

#include <algorithm>

namespace StreamDeck
{
namespace
{
using W = RemoteWidget;
constexpr int64_t second = ossia::flicks_per_second<int64_t>;
const QColor playingColor{0x2f, 0x7d, 0x32};
const QColor pausedColor{0x99, 0x61, 0x12};

QString positionText(int64_t date)
{
  const auto tenths = date / (second / 10);
  return QStringLiteral("%1:%2.%3")
      .arg(tenths / 600)
      .arg(tenths / 10 % 60, 2, 10, QLatin1Char('0'))
      .arg(tenths % 10);
}

QString timecodeText(int64_t date, int fps)
{
  const auto seconds = date / second;
  const auto frame = (date % second) * fps / second;
  return QStringLiteral("%1:%2:%3:%4")
      .arg(seconds / 3600, 2, 10, QLatin1Char('0'))
      .arg(seconds / 60 % 60, 2, 10, QLatin1Char('0'))
      .arg(seconds % 60, 2, 10, QLatin1Char('0'))
      .arg(frame, 2, 10, QLatin1Char('0'));
}

QAction* playAction(score::ActionManager& manager)
{
  const auto& actions = manager.get();
  // Play Root disables local Play until Stop, and vice versa.
  for(const auto& key : {score::MetaAction<Actions::Play>::key(),
                         score::MetaAction<Actions::PlayGlobal>::key()})
  {
    auto it = actions.find(key);
    if(it != actions.end())
      if(auto* action = it->second.action(); action && action->isEnabled())
        return action;
  }
  return nullptr;
}
}

PlaybackWidgets::PlaybackWidgets(const score::DocumentContext& doc, KeyRepeat& holds)
    : m_doc{doc}
    , m_holds{holds}
{
  if(auto* engine = doc.app.findGuiApplicationPlugin<::Engine::ApplicationPlugin>())
  {
    m_execution = &engine->execution();
    m_scrubIdle.setSingleShot(true);
    m_scrubIdle.setInterval(180);
    QObject::connect(&m_scrubIdle, &QTimer::timeout, &m_scrubIdle, [this] { endScrub(); });
    QObject::connect(
        m_execution.data(), &Execution::ExecutionController::playStopped,
        &m_scrubIdle, [this] {
          m_scrubIdle.stop();
          m_holds.stop(KeyRepeat::Seek);
          m_holds.stop(KeyRepeat::Tempo);
        });
  }
}

PlaybackWidgets::~PlaybackWidgets()
{
  if(m_scrubIdle.isActive())
    endScrub();
}

const Scenario::IntervalModel* PlaybackWidgets::interval() const
{
  // The clock can still belong to the previous document during a switch.
  if(!m_execution || m_doc.app.currentDocument() != &m_doc)
    return nullptr;
  const auto* itv = m_execution->execution_interval();
  return itv && &itv->context() == &m_doc ? itv : nullptr;
}

void PlaybackWidgets::endScrub()
{
  m_scrubIdle.stop();
  if(interval())
    m_execution->request_end_scrub(TimeVal{m_scrubDate});
}

void PlaybackWidgets::press(const W& w, int delta, bool repeating)
{
  const auto* itv = interval();
  if(!itv)
  {
    if(repeating)
      m_holds.release(w.anchor);
    return;
  }
  auto& exec = *m_execution;
  if(!repeating && w.group() == W::Transport)
    m_holds.stop(KeyRepeat::Seek);
  switch(w.type)
  {
    case W::Play: return exec.request_play_from_localtree(true);
    case W::Pause: return exec.request_play_from_localtree(false);
    case W::Stop: return exec.request_stop();
    case W::PlayPause: {
      const bool playing = exec.has_execution() && m_doc.execTimer.isActive();
      if(auto* action = playAction(m_doc.app.actions))
      {
        // External transport updates the icon, but not QAction's check state.
        action->setChecked(playing);
        return action->trigger();
      }
      return exec.request_play_from_localtree(!playing);
    }
    case W::Restart:
      if(m_scrubIdle.isActive())
        endScrub();
      if(!exec.has_execution())
        return exec.request_play_global(true);
      exec.request_play_from_localtree(true);
      return exec.request_transport_from_localtree(TimeVal::zero());
    case W::Rewind:
    case W::FastForward:
    case W::JogBack:
    case W::JogForward: {
      const bool jog = w.type == W::JogBack || w.type == W::JogForward;
      const bool back = w.type == W::JogBack || w.type == W::Rewind;
      if(!repeating)
      {
        m_seekDate = m_scrubIdle.isActive() ? m_scrubDate : exec.execution_time().impl;
        if(m_scrubIdle.isActive())
          endScrub();
        m_holds.start(w.anchor, KeyRepeat::Seek, jog ? KeyRepeat::Continuous : KeyRepeat::Discrete);
      }
      // Accumulate from key-down: the running clock would counteract reverse steps.
      if(back && m_seekDate == 0)
        return m_holds.stop(KeyRepeat::Seek);
      const auto step = jog ? second / 10 : 5 * second;
      m_seekDate = std::max<int64_t>(0, m_seekDate + (back ? -step : step));
      return exec.request_play_from_here(TimeVal{m_seekDate});
    }
    case W::Scrub: {
      if(!delta)
        return;
      // Accumulate turns even when several arrive between two clock updates.
      const bool turning = m_scrubIdle.isActive();
      const auto date = turning ? m_scrubDate : exec.execution_time().impl;
      m_scrubDate = std::max<int64_t>(0, date + delta * (second / 10));
      if(!turning && m_scrubDate == date)
        return;
      m_scrubIdle.start();
      if(turning)
        return exec.request_scrub(TimeVal{m_scrubDate});
      return exec.request_begin_scrub(TimeVal{m_scrubDate});
    }
#if defined(STREAMDECK_RECORDING)
    case W::TapTempo:
    case W::TempoDown:
    case W::TempoUp: {
      const double bpm = Recording::Metronome::playedTempo(*itv, exec.execution_time());
      double wanted = bpm + (w.type == W::TempoUp ? 1. : -1.);
      if(w.type == W::TapTempo)
      {
        m_holds.stop(KeyRepeat::Tempo);
        const auto ms = m_lastTap.isValid() ? m_lastTap.restart() : 0;
        if(ms < 120 || ms > 3000)
        {
          m_lastTap.start();
          m_beats = 0;
          return;
        }
        // Average the first beats, then keep adapting to the player's tempo.
        m_beats = std::min(m_beats + 1, 4);
        m_beatMs += (ms - m_beatMs) / m_beats;
        wanted = 60000. / m_beatMs;
      }
      // Like score's SpeedWidget, change only the interval's speed. The
      // effective BPM already includes its tempo curve and ancestor speeds.
      if(!(bpm > 0. && wanted > 0.))
        return m_holds.stop(KeyRepeat::Tempo);
      if(!repeating && w.type != W::TapTempo)
        m_holds.start(w.anchor, KeyRepeat::Tempo, KeyRepeat::Continuous);
      const_cast<Scenario::IntervalDurations&>(itv->duration)
          .setSpeed(itv->duration.speed() * wanted / bpm);
      return;
    }
    case W::Metronome:
      if(auto* settings = m_doc.app.findSettings<Recording::Settings::Model>())
        settings->setMetronome(!settings->getMetronome());
      return;
#endif
    default: return;
  }
}

void PlaybackWidgets::decorate(RemoteWidget w, Process::ProcessModel*, Style& s)
{
  const auto* itv = interval();
  if(!itv)
  {
    s.background = QColor{0x22, 0x22, 0x22};
    return;
  }
  const auto& exec = *m_execution;
  const bool running = exec.has_execution();
  const bool playing = running && m_doc.execTimer.isActive();
  switch(w.type)
  {
    case W::PlayPause:
      s.text = playing ? QStringLiteral("❚❚") : QStringLiteral("▶");
      if(running)
        s.background = playing ? playingColor : pausedColor;
      return;
    case W::Play:
      s.text = QStringLiteral("▶");
      if(playing)
        s.background = playingColor;
      return;
    case W::Pause:
      s.text = QStringLiteral("❚❚");
      if(running && !playing)
        s.background = pausedColor;
      return;
    case W::Stop:
      s.text = QStringLiteral("■");
      if(!running)
        s.background = QColor{0x83, 0x2e, 0x39};
      return;
    case W::Scrub:
      s.text += QLatin1Char('\n') + positionText(
          m_scrubIdle.isActive() ? m_scrubDate : exec.execution_time().impl);
      if(m_scrubIdle.isActive())
        s.background = playingColor;
      return;
#if defined(STREAMDECK_RECORDING)
    case W::Metronome:
      if(auto* settings = m_doc.app.findSettings<Recording::Settings::Model>())
        if(settings->getMetronome())
          s.background = playingColor;
      return;
    case W::TapTempo:
      if(m_lastTap.isValid() && m_lastTap.elapsed() < 3000)
        s.background = playingColor;
      return;
#endif
    case W::Position: s.text = positionText(exec.execution_time().impl); break;
    case W::Remaining: {
      const auto duration = itv->duration.defaultDuration();
      if(duration.infinite())
        s.text = QStringLiteral("∞");
      else
        s.text = QStringLiteral("−") + positionText(
            std::max<int64_t>(0, duration.impl - exec.execution_time().impl));
      break;
    }
    case W::Progress: {
      const auto duration = itv->duration.defaultDuration();
      if(duration.infinite() || duration.impl <= 0)
      {
        s.text = QStringLiteral("—");
        break;
      }
      const double fraction
          = std::clamp(double(exec.execution_time().impl) / duration.impl, 0., 1.);
      s.progress = int(fraction * 100);
      s.text = QStringLiteral("%1%").arg(s.progress);
      break;
    }
    case W::Timecode:
      s.text = timecodeText(exec.execution_time().impl, w.option > 0 ? w.option : 25);
      break;
    case W::BarsBeats: {
      const auto pos = Scenario::musicalPosition(itv->timeSignatureMap(), exec.execution_time());
      s.text = QStringLiteral("%1.%2.%3")
                   .arg(pos.bar + 1).arg(pos.pulse + 1).arg(pos.subdivision + 1);
      break;
    }
    case W::CurrentInterval: s.text = itv->metadata().getName(); break;
#if defined(STREAMDECK_RECORDING)
    case W::Bpm:
      s.text = QStringLiteral("%1\nBPM").arg(
          Recording::Metronome::playedTempo(*itv, exec.execution_time()), 0, 'f', 1);
      break;
#endif
    default: return;
  }
  s.background = Qt::black;
}
}
