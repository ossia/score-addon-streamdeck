#include "AudioWidgets.hpp"

#include <Audio/AudioApplicationPlugin.hpp>
#include <Execution/DocumentPlugin.hpp>
#include <Process/Dataflow/Port.hpp>
#include <Process/Execution/PortTap.hpp>
#include <Process/Process.hpp>

#include <score/document/DocumentContext.hpp>

#include <ossia/audio/audio_engine.hpp>

#if defined(STREAMDECK_RECORDING)
#include <LocalTree/LocalTreeDocumentPlugin.hpp>
#include <Process/LiveTake.hpp>
#include <Recording/ApplicationPlugin.hpp>
#include <Recording/Session/RecordSession.hpp>

#include <score/selection/SelectionStack.hpp>

#include <ossia/network/base/node_functions.hpp>
#include <ossia/network/base/parameter.hpp>
#endif

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

namespace StreamDeck
{
namespace
{
using W = RemoteWidget;
const QColor unavailable{0x30, 0x30, 0x30};
const QColor red{0xa8, 0x26, 0x30};
const QColor amber{0x98, 0x5a, 0x0c};

Process::AudioOutlet* audioOutlet(Process::ProcessModel* target)
{
  if(target)
    for(auto* port : target->outlets())
      if(auto* out = qobject_cast<Process::AudioOutlet*>(port))
        return out;
  return nullptr;
}

// Invert the mixer's equal-power pan law. A fresh outlet has weights {1, 1}.
double panPosition(const Process::AudioOutlet& out)
{
  const auto pan = out.pan();
  if(pan.size() != 2 || pan[0] == pan[1])
    return 0.;
  return std::atan2(pan[1], pan[0]) * (4. / std::numbers::pi) - 1.;
}

#if defined(STREAMDECK_RECORDING)
bool playing(const score::DocumentContext& doc)
{
  auto* exec = doc.findPlugin<Execution::DocumentPlugin>();
  return exec && exec->isPlaying();
}

// captureSession() is application-wide. The recording plug-in publishes the
// owner in each document's score:/recording tree, separately from Record.
bool capturing(const score::DocumentContext& doc, Recording::ApplicationPlugin& rec)
{
  auto* session = rec.captureSession();
  if(!session || !session->running() || !playing(doc))
    return false;
  if(auto* tree = doc.findPlugin<LocalTree::DocumentPlugin>())
    if(auto* node = ossia::net::find_node(
           tree->device().get_root_node(), "/recording/capturing"))
      if(auto* p = node->get_parameter())
        return p->value() == ossia::value{true};
  return false;
}

// A selected audio/MIDI port can itself be armed. A lock on a different
// process still takes precedence over the selection.
const Process::Port* armPort(
    const score::DocumentContext& doc, const Process::ProcessModel* target)
{
  for(const auto& obj : doc.selectionStack.currentSelection())
    if(auto* port = qobject_cast<const Process::Port*>(obj.data()))
      if(Process::RecordArm::canArm(*port) && (!target || Process::parentProcess(port) == target))
        return port;
  return nullptr;
}

const Process::Port* automationPort(const QObject* obj)
{
  auto* port = qobject_cast<const Process::Port*>(obj);
  return port && port->type() == Process::PortType::Message ? port : nullptr;
}
#endif
}

AudioWidgets::AudioWidgets(const score::DocumentContext& doc)
    : m_doc{doc}
{
}

AudioWidgets::~AudioWidgets() = default;

void AudioWidgets::press(RemoteWidget w, Process::ProcessModel* target, int delta)
{
  switch(w.type)
  {
    case W::Mute:
      if(target)
        target->setMuted(!target->muted());
      return;
    case W::GainDown:
    case W::GainUp:
    case W::GainReset:
      if(auto* out = audioOutlet(target))
      {
        const double step = w.type == W::GainDown ? -0.05 : 0.05;
        out->setGain(
            w.type == W::GainReset ? 1. : std::clamp(out->gain() + delta * step, 0., 1.));
      }
      return;
    case W::PanLeft:
    case W::PanRight:
      if(auto* out = audioOutlet(target))
      {
        const double step = w.type == W::PanLeft ? -0.05 : 0.05;
        const double pan = std::clamp(panPosition(*out) + delta * step, -1., 1.);
        constexpr double quarterPi = std::numbers::pi / 4.;
        out->setPan({std::sin((1. - pan) * quarterPi), std::sin((1. + pan) * quarterPi)});
      }
      return;
    case W::Dropouts:
    case W::LevelMeter: return;
    default: break;
  }

#if defined(STREAMDECK_RECORDING)
  auto* rec = m_doc.app.findGuiApplicationPlugin<Recording::ApplicationPlugin>();
  if(!rec)
    return;
  if(w.type == W::Capture)
  {
    if(capturing(m_doc, *rec))
      rec->capture();
    return;
  }
  if(w.type == W::Arm)
  {
    // Changing the armed set restarts background capture.
    if(rec->captureSession() && !playing(m_doc))
      return;
    auto& arm = Process::RecordArm::instance();
    if(auto* port = armPort(m_doc, target))
      arm.setArmed(*port, !arm.armed(*port));
    else if(target)
      arm.setArmed(*target, !arm.armed(*target));
    return;
  }
  if(auto* session = rec->session())
  {
    if(rec->recording(m_doc)
       && (w.type == W::Record || w.type == W::PunchOut
           || (w.type == W::RecordAutomation && m_automation == session)))
      rec->stopSession();
    return;
  }

  if(w.type == W::RecordAutomation)
  {
    std::vector<const Process::Port*> ports;
    for(const auto& obj : m_doc.selectionStack.currentSelection())
      if(auto* port = automationPort(obj.data()))
        ports.push_back(port);
    if(!ports.empty())
      m_automation = rec->startSession(m_doc, ports, rec->defaultOptions());
    return;
  }

  // recordSelection also stops an existing session, even in another document.
  if(w.type == W::Record)
    rec->recordSelection(m_doc);
  else if(w.type == W::PunchIn && playing(m_doc))
  {
    auto options = rec->defaultOptions();
    options.start = Recording::RecordOptions::Start::Now;
    options.startRate = 0.;
    options.countIn = false;
    options.length = 0;
    options.lengthBars = 0.;
    options.passes = Recording::RecordOptions::Passes::One;
    options.placement = Recording::RecordOptions::Placement::WherePlayed;
    rec->recordSelection(m_doc, {}, options);
  }
#endif
}

void AudioWidgets::hide()
{
  m_tap.reset();
  m_outlet.clear();
  m_binding = nullptr;
  m_refresh.invalidate();
  m_frame = 0;
  m_peak = 0.f;
}

void AudioWidgets::meter(Process::AudioOutlet* outlet, Style& s)
{
  auto* exec = outlet ? m_doc.findPlugin<Execution::DocumentPlugin>() : nullptr;
  if(!exec || !exec->isPlaying())
  {
    hide();
    s.background = unavailable;
    return;
  }
  const auto& ctx = exec->context();
  const auto it = ctx.setup.outlets.find(outlet);
  if(it == ctx.setup.outlets.end() || !it->second.first || !it->second.second
     || !Execution::TapTicker::instance())
  {
    hide();
    s.background = unavailable;
    return;
  }

  // A graph rebuild can replace the execution port without replacing its model.
  if(!m_tap || m_outlet != outlet || m_binding != it->second.second || !m_tap->monitor())
  {
    hide();
    m_outlet = outlet;
    m_binding = it->second.second;
    m_tap = std::make_unique<Execution::PortTap>(*outlet, ctx);
  }
  auto* monitor = m_tap->monitor();
  if(!monitor)
  {
    s.background = unavailable;
    return;
  }

  // Mirrored keys share a tap and the same peak for this refresh. Read all
  // new channels and frames, in bounded chunks from the newest samples back.
  if(!m_refresh.isValid() || m_refresh.elapsed() >= 30)
  {
    m_refresh.start();
    auto& ring = monitor->samples;
    ring.provision();
    const auto end = ring.written();
    const auto frames = std::min(end - m_frame, ring.capacity() / 2);
    m_frame = end;
    m_peak = 0.f;
    float buffer[1024];
    for(int c = 0, channels = ring.channels(); c < channels; ++c)
    {
      for(uint64_t read = 0; read < frames;)
      {
        const auto n = std::min<uint64_t>(frames - read, std::size(buffer));
        read += n;
        std::span<float> samples{buffer, std::size_t(n)};
        if(!ring.read(c, end - read, samples))
          break;
        for(float sample : samples)
          m_peak = std::max(m_peak, std::abs(sample));
      }
    }
  }
  s.text = m_peak > 0.f ? QStringLiteral("%1 dB").arg(20. * std::log10(m_peak), 0, 'f', 1)
                        : QStringLiteral("−∞ dB");
  s.background = m_peak >= 1.f ? red : m_peak >= 0.707f ? amber
                 : m_peak > 0.f ? QColor{0x1f, 0x72, 0x48} : Qt::black;
}

void AudioWidgets::decorate(RemoteWidget w, Process::ProcessModel* target, Style& s)
{
  switch(w.type)
  {
    case W::GainDown:
    case W::GainUp:
    case W::GainReset:
      if(auto* out = audioOutlet(target))
        s.text += QStringLiteral("\n%1%").arg(qRound(100. * out->gain()));
      else
        s.background = unavailable;
      return;
    case W::PanLeft:
    case W::PanRight:
      if(auto* out = audioOutlet(target))
      {
        const int pan = qRound(100. * panPosition(*out));
        s.text += pan == 0 ? QStringLiteral("\nC")
                           : QStringLiteral("\n%1%2")
                                 .arg(QChar(pan < 0 ? 'L' : 'R'))
                                 .arg(std::abs(pan));
      }
      else
        s.background = unavailable;
      return;
    case W::Mute:
      if(!target)
        s.background = unavailable;
      else if(target->muted())
        s.background = red;
      return;
    case W::LevelMeter:
      return meter(
          target && target->executing() && !target->muted() ? audioOutlet(target) : nullptr,
          s);
    case W::Dropouts:
    {
      auto* plug = m_doc.app.findGuiApplicationPlugin<Audio::ApplicationPlugin>();
      if(!plug || !plug->audio)
        s.background = unavailable;
      else
      {
        const auto xruns = plug->audio->xruns.load(std::memory_order_relaxed);
        s.text += QChar('\n') + QString::number(xruns);
        if(xruns)
          s.background = red;
      }
      return;
    }
    default: break;
  }

#if defined(STREAMDECK_RECORDING)
  if(auto* rec = m_doc.app.findGuiApplicationPlugin<Recording::ApplicationPlugin>())
  {
    if(w.type == W::Arm)
    {
      auto& arm = Process::RecordArm::instance();
      if(rec->captureSession() && !playing(m_doc))
        s.background = unavailable;
      else if(auto* port = armPort(m_doc, target))
      {
        if(arm.armed(*port))
          s.background = red;
      }
      else if(target && arm.armed(*target))
        s.background = red;
      else if(!target || !arm.canArm(*target))
        s.background = unavailable;
      return;
    }
    if(w.type == W::Capture)
    {
      if(!capturing(m_doc, *rec))
        s.background = unavailable;
      return;
    }
    if(auto* session = rec->session())
    {
      if(!rec->recording(m_doc) || w.type == W::PunchIn
         || (w.type == W::RecordAutomation && m_automation != session))
        s.background = unavailable;
      else
      {
        const bool waiting = session->waiting();
        s.background = waiting ? amber : red;
        if(w.type != W::PunchOut)
          s.text = waiting ? QStringLiteral("Waiting\nStop") : QStringLiteral("Stop\nRec");
      }
      return;
    }
    if(w.type == W::PunchOut || (w.type == W::PunchIn && !playing(m_doc)))
      s.background = unavailable;
    if(w.type == W::RecordAutomation)
    {
      for(const auto& obj : m_doc.selectionStack.currentSelection())
        if(automationPort(obj.data()))
          return;
      s.background = unavailable;
    }
    return;
  }
#endif
  s.background = unavailable;
}
}
