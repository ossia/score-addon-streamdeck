#include "RemoteControl.hpp"
#include "Engine.hpp"

#include <Explorer/DocumentPlugin/DeviceDocumentPlugin.hpp>

#include <score/application/GUIApplicationContext.hpp>
#include <score/document/DocumentContext.hpp>
#include <score/selection/SelectionStack.hpp>

#include <ossia/network/base/device.hpp>
#include <ossia/network/base/node_functions.hpp>
#include <ossia/network/base/parameter.hpp>

#include <algorithm>

#if defined(Q_OS_WIN)
#include <qt_windows.h>
#else
#include <ctime>
#endif

namespace StreamDeck
{
namespace
{
using W = RemoteWidget;
const QColor activeBackground{0x2f, 0x7d, 0x32};
const QColor inactiveBackground{0x33, 0x33, 0x33};

double cpuSeconds()
{
#if defined(Q_OS_WIN)
  // Microsoft's clock() is elapsed wall time, unlike POSIX clock().
  FILETIME created, exited, kernel, user;
  if(!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
    return -1.;
  auto seconds = [](FILETIME t) {
    return ((uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime) * 1e-7;
  };
  return seconds(kernel) + seconds(user);
#else
  return double(std::clock()) / CLOCKS_PER_SEC;
#endif
}
}

RemoteControl::RemoteControl(const score::DocumentContext& doc, Engine& engine)
    : bank{doc, m_holds}
    , m_doc{doc}
    , m_engine{engine}
    , m_playback{doc, m_holds}
    , m_studio{doc}
    , m_presets{doc}
    , m_audio{doc}
    , m_tree{doc, m_holds}
{
  connect(&doc.selectionStack, &score::SelectionStack::currentSelectionChanged,
          this, [this] { m_confirmation.invalidate(); });
}

void RemoteControl::pageChanged()
{
  m_audio.hide();
  stopRepeats();
  m_confirmation.invalidate();
  int controls = 0, entries = 0;
  for(const auto& w : m_engine.layout().pages[m_engine.page()].widgets)
  {
    if(w.mapped())
      controls = std::max(controls, w.slot + 1);
    if(w.type == W::TreeEntry)
      entries = std::max(entries, w.slot + 1);
  }
  if(controls)
    bank.resize(controls);
  if(entries)
    m_tree.resize(entries);
}

void RemoteControl::stopRepeats()
{
  m_holds.clear();
  bank.resetGestures();
}

void RemoteControl::release(int key)
{
  m_holds.release(key);
}

void RemoteControl::timerEvent(QTimerEvent* event)
{
  const int key = m_holds.next(*event);
  if(key < 0)
    return;
  auto* w = m_engine.widget(m_engine.page(), key);
  if(!w || (w->group() != W::Deck && m_doc.app.currentDocument() != &m_doc))
    return release(key);

  // A step can synchronously change the layout or drop the engine's session.
  auto session = m_engine.m_remote;
  session->dispatch(*w, (key - w->anchor) / m_engine.model().columns, 0, true);
}

bool RemoteControl::pending(const W& w) const
{
  return w.confirm && m_pendingKey == w.anchor && m_confirmation.isValid()
         && m_confirmation.elapsed() < 2000;
}

void RemoteControl::press(W w, int row, int delta)
{
  const bool accepted = !w.confirm || pending(w);
  m_confirmation.invalidate();
  if(!w.available() || w.readOnly() || (w.type == W::Scrub && !delta))
    return;
  if(w.group() != W::Deck && m_doc.app.currentDocument() != &m_doc)
    return;
  if(!accepted)
  {
    m_pendingKey = w.anchor;
    m_confirmation.start();
    return;
  }

  dispatch(std::move(w), row, delta, false);
}

void RemoteControl::dispatch(W w, int row, int delta, bool repeating)
{
  auto target = bank.process();
  if(!repeating)
  {
    switch(w.type)
    {
      case W::GainUp:
      case W::GainDown:
        if(target)
          m_holds.start(w.anchor, KeyRepeat::Gain, KeyRepeat::Continuous);
        break;
      case W::GainReset: m_holds.stop(KeyRepeat::Gain); break;
      case W::PanLeft:
      case W::PanRight:
        if(target)
          m_holds.start(w.anchor, KeyRepeat::Pan, KeyRepeat::Continuous);
        break;
      case W::Brighter:
      case W::Dimmer: m_holds.start(w.anchor, KeyRepeat::Brightness, KeyRepeat::Continuous); break;
      case W::ZoomIn:
      case W::ZoomOut: m_holds.start(w.anchor, KeyRepeat::Zoom, KeyRepeat::Continuous); break;
      case W::ScrollLeft:
      case W::ScrollRight: m_holds.start(w.anchor, KeyRepeat::Horizontal, KeyRepeat::Continuous); break;
      case W::ScrollUp:
      case W::ScrollDown: m_holds.start(w.anchor, KeyRepeat::Vertical, KeyRepeat::Continuous); break;
      default: break;
    }
  }

  switch(w.group())
  {
    case W::Controls:
    case W::Mapping:
      return bank.press(w, row, delta, m_engine.layout().doubleClickIntervalMs,
                        m_engine.model().columns, repeating);
    case W::Transport:
    case W::Tempo: return m_playback.press(w, delta ? delta : 1, repeating);
    case W::Selection:
    case W::Scenario:
    case W::Editing:
    case W::View: return m_studio.press(w, target);
    case W::Presets: return m_presets.press(w, target);
    case W::DeviceTree: return m_tree.press(w, repeating);
    case W::Mixer:
    case W::Recording: return m_audio.press(w, target);
    case W::Deck:
      switch(w.type)
      {
        case W::GoToPage: return m_engine.setPage(w.option);
        case W::Home: return m_engine.setPage(0);
        case W::Back: return m_engine.back();
        case W::Shift: return m_engine.shift(w.anchor, w.option);
        case W::Brighter:
        case W::Dimmer: {
          const int next
              = std::clamp(m_engine.brightness() + (w.type == W::Brighter ? 10 : -10), 0, 100);
          if(next == 0 || next == 100)
            m_holds.stop(KeyRepeat::Brightness);
          if(next != m_engine.brightness())
            m_engine.setBrightness(next);
          return;
        }
        default: return;
      }
    case W::Timeline:
    case W::Monitoring: return;
  }
}

Style RemoteControl::style(const W& w, int row, bool pressed, bool live)
{
  Style s;
  s.background = pressed ? activeBackground : QColor{0x1d, 0x3a, 0x5f};
  if(!w.mapped())
    s.text = w.title();
  if(!w.available())
  {
    s.text += tr("\nUnavailable");
    s.background = inactiveBackground;
    return s;
  }
  if(live && pending(w))
  {
    s.text = tr("Confirm\n%1").arg(s.text);
    s.background = QColor{0x97, 0x33, 0x20};
    return s;
  }
  auto target = bank.process();
  switch(w.group())
  {
    case W::Controls:
    case W::Mapping: bank.decorate(w, row, pressed, s); break;
    case W::Transport:
    case W::Timeline:
    case W::Tempo: m_playback.decorate(w, target, s); break;
    case W::Selection:
    case W::Scenario:
    case W::View:
    case W::Editing: m_studio.decorate(w, target, s); break;
    case W::Presets: m_presets.decorate(w, target, s); break;
    case W::DeviceTree: m_tree.decorate(w, s); break;
    case W::Mixer:
    case W::Recording:
      if(live || w.type != W::LevelMeter)
        m_audio.decorate(w, target, s);
      break;
    case W::Deck:
      if(w.pageLink())
      {
        const auto& name = m_engine.layout().pages[w.option].name;
        s.text = w.type == W::Shift ? tr("Hold\n") : QString{};
        s.text += name.isEmpty() ? tr("Page %1").arg(w.option + 1) : name;
      }
      else if(w.type == W::Brighter || w.type == W::Dimmer)
        s.text += QStringLiteral("\n%1%").arg(m_engine.brightness());
      break;
    case W::Monitoring:
      if(w.type == W::Dropouts)
        m_audio.decorate(w, target, s);
      else
        monitor(w, s);
      break;
  }
  return s;
}

void RemoteControl::monitor(const W& w, Style& s)
{
  s.background = Qt::black;
  if(w.type == W::Cpu)
  {
    if(!m_cpuTimer.isValid() || m_cpuTimer.elapsed() >= 1000)
    {
      const double now = cpuSeconds();
      if(m_cpuTimer.isValid() && m_seconds >= 0. && now >= m_seconds)
        m_load = QString::number((now - m_seconds) * 100000. / m_cpuTimer.elapsed(), 'f', 0)
                 + QChar('%');
      m_cpuTimer.start();
      m_seconds = now;
    }
    s.text = QStringLiteral("CPU\n") + (m_load.isEmpty() ? QStringLiteral("—") : m_load);
    return;
  }
  auto plug = m_doc.findPlugin<Explorer::DeviceDocumentPlugin>();
  if(!plug)
    return;
  const auto& list = plug->list();
  if(w.type == W::DeviceStatus)
  {
    if(w.device.isEmpty())
    {
      const auto& devices = list.devices();
      const auto n = std::count_if(devices.begin(), devices.end(), [](auto* d) { return d->connected(); });
      s.text = tr("Online\n%1/%2").arg(n).arg(devices.size());
    }
    else
    {
      auto dev = list.findDevice(w.device);
      const bool online = dev && dev->connected();
      s.text = w.device + (online ? tr("\nOnline") : tr("\nOffline"));
      s.background = online ? activeBackground : inactiveBackground;
    }
    return;
  }
  s.text = QStringLiteral("FPS\n—");
  for(auto* dev : list.devices())
  {
    if(!w.device.isEmpty() && dev->settings().name != w.device)
      continue;
    auto device = dev->getDevice();
    if(!device)
      continue;
    auto node = ossia::net::find_node(device->get_root_node(), "/fps");
    if(!node || !node->get_parameter())
      continue;
    const auto value = node->get_parameter()->value();
    if(auto fps = value.target<float>())
    {
      s.text = tr("%1\n%2 fps").arg(dev->settings().name).arg(*fps, 0, 'f', 1);
      return;
    }
  }
}
}
