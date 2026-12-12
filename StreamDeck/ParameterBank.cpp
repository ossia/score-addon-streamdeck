#include "ParameterBank.hpp"
#include "KeyRepeat.hpp"

#include <Process/Dataflow/WidgetInlets.hpp>
#include <Process/Process.hpp>

#include <score/document/DocumentContext.hpp>
#include <score/graphics/widgets/QGraphicsGridChooser.hpp>
#include <score/selection/SelectionStack.hpp>

#include <ossia/network/domain/domain.hpp>
#include <ossia/network/domain/domain_functions.hpp>
#include <ossia/network/value/value_conversion.hpp>

#include <QApplication>

#include <algorithm>
#include <array>
#include <cmath>

namespace StreamDeck
{
namespace
{
using W = RemoteWidget;
using Port = Process::ControlInlet;
using Type = ossia::val_type;

QString number(float f) { return QString::number(f, 'f', 2); }

using Grid = score::QGraphicsGridChooser;
namespace notes = score::note_values;

bool supportsAxis(const Port& p, int axis)
{
  if(axis < 0)
    return true;
  const auto t = p.value().get_type();
  return (t == Type::VEC3F || t == Type::VEC4F || (axis < 2 && t == Type::VEC2F))
         && !qobject_cast<const Process::GridChooser*>(&p)
         && !qobject_cast<const Process::TimeChooser*>(&p);
}

QString formatValue(const Port& p, W::Type type)
{
  const auto& v = p.value();
  if(auto combo = qobject_cast<const Process::ComboBox*>(&p))
  {
    if(const int i = combo->indexOfValue(v); i >= 0)
      return combo->alternatives[i].first;
  }
  if(auto grid = qobject_cast<const Process::GridChooser*>(&p))
    return Grid::label(ossia::convert<ossia::vec2f>(v), grid->periodName);
  if(qobject_cast<const Process::TimeChooser*>(&p))
  {
    auto t = ossia::convert<ossia::vec2f>(v);
    if(t[1] != Process::TimeChooser::Free)
      return QString::fromLatin1(notes::table[notes::nearest(t[0])].label);
    return t[0] == 0.f ? QStringLiteral("0 ms") : Grid::label(t);
  }
  if(auto f = v.target<float>())
    return number(*f);
  if(auto i = v.target<int>())
    return QString::number(*i);
  if(auto b = v.target<bool>())
    return *b ? QStringLiteral("on") : QStringLiteral("off");
  if(auto str = v.target<std::string>())
    return QString::fromStdString(*str);
  if(v.get_type() == Type::IMPULSE)
    return QStringLiteral("●");
  auto axis = [&](const auto& vec) {
    const int i = W{type}.axis();
    return i >= 0 && i < std::ssize(vec) ? number(vec[i]) : valueToString(v);
  };
  if(auto vec = v.target<ossia::vec2f>()) return axis(*vec);
  if(auto vec = v.target<ossia::vec3f>()) return axis(*vec);
  if(auto vec = v.target<ossia::vec4f>()) return axis(*vec);
  return {};
}

struct Adjustment
{
  const W& w;
  int direction;
  bool limit;

  double change(double current, double lo, double hi, bool integer = false) const
  {
    if(!std::isfinite(lo) || !std::isfinite(hi) || lo >= hi)
      return current;
    if(limit)
      return direction > 0 ? hi : lo;
    if(w.type == W::Absolute)
      return std::lerp(lo, hi, w.option / 100.);
    const double step = w.type == W::Fine || w.dial() ? .01 : w.type == W::Coarse ? .25 : .1;
    return std::clamp(current + direction * (integer ? 1. : (hi - lo) * step), lo, hi);
  }

  int index(int i, int n, bool wrap = false) const
  {
    if(!limit && w.type != W::Absolute)
    {
      if(i < 0)
        return direction > 0 ? 0 : n - 1;
      if(wrap || w.type == W::Cycle)
        return ((int64_t(i) + direction) % n + n) % n;
    }
    return std::lround(change(i, 0, n - 1, true));
  }

  // Free time follows the chooser's cubic knob travel, not a linear step in seconds.
  float seconds(float current, double lo, double hi) const
  {
    if(!(hi > lo))
      return current;
    const double pos = std::cbrt(std::clamp((current - lo) / (hi - lo), 0., 1.));
    const double next = change(pos, 0., 1.);
    return std::lerp(lo, hi, next * next * next);
  }

  float note(float current) const
  {
    // A normal drag on score's knob stays straight, dotted or triplet.
    const int nearest = notes::nearest(current);
    const auto feel = notes::feelOf(nearest);
    static constexpr auto divisions = [] {
      struct Scale
      {
        float fractions[notes::count]{};
        int size{};
      };
      std::array<Scale, 3> scales{};
      for(int i = 0; i < notes::count; ++i)
      {
        auto& scale = scales[int(notes::feelOf(i))];
        scale.fractions[scale.size++] = notes::table[i].fraction;
      }
      return scales;
    }();
    const auto& scale = divisions[int(feel)];
    const int pos = std::lower_bound(
        scale.fractions, scale.fractions + scale.size, notes::table[nearest].fraction)
                    - scale.fractions;
    return scale.fractions[index(pos, scale.size)];
  }

  float gridValue(const Process::GridChooser& grid, ossia::vec2f t) const
  {
    switch(int(t[1]))
    {
      case Grid::Free: return seconds(t[0], 0., grid.maxSeconds);
      case Grid::Note: return note(t[0]);
      case Grid::Bars: return 1 + index(std::lround(t[0]) - 1, grid.maxBars);
      case Grid::Period: {
        const auto& values = Grid::periodDetents;
        const auto nearest = std::ranges::min_element(
            values, {}, [&](float v) { return std::abs(v - t[0]); });
        return values[index(nearest - values.begin(), values.size())];
      }
      default: return t[0]; // The parent's grid has no local value.
    }
  }
};

// A grid may also carry an offset. Neither the unit nor the offset is a control axis.
void setGridValue(Process::GridChooser& grid, float x)
{
  if(auto v = grid.value().target<ossia::vec3f>())
    grid.setValue(ossia::vec3f{x, (*v)[1], (*v)[2]});
  else
    grid.setValue(ossia::vec2f{x, grid.value().get<ossia::vec2f>()[1]});
}

void reset(Port& port)
{
  if(!port.init().valid())
    return;
  if(auto grid = qobject_cast<Process::GridChooser*>(&port))
  {
    const auto unit = ossia::convert<ossia::vec2f>(grid->value())[1];
    const auto init = ossia::convert<ossia::vec2f>(grid->init());
    if(unit == init[1])
      return setGridValue(*grid, init[0]);
    // Match the chooser's initial value for a unit with no declared default.
    switch(int(unit))
    {
      case Grid::Free: return setGridValue(*grid, 0.f);
      case Grid::Note: return setGridValue(*grid, .25f);
      case Grid::Bars:
      case Grid::Period: return setGridValue(*grid, 1.f);
      default: return;
    }
  }
  if(auto time = qobject_cast<Process::TimeChooser*>(&port))
  {
    auto t = ossia::convert<ossia::vec2f>(time->value());
    const auto init = ossia::convert<ossia::vec2f>(time->init());
    if(t[1] != 0.f)
      t[0] = init[1] != 0.f ? init[0] : notes::table[notes::eighth].fraction;
    else
      t[0] = std::clamp(init[0], time->getMin(), time->getMax());
    return time->setValue(t);
  }
  port.setValue(port.init());
}

void adjust(Port& port, const W& w, int direction, bool limit)
{
  const auto& value = port.value();
  const auto& domain = port.domain().get();
  const bool absolute = w.type == W::Absolute;
  const int axis = w.axis();
  const Adjustment a{w, direction, limit};
  auto select = [&](const auto& list) {
    const int n = list.getValues().size();
    if(n)
    {
      const int i = a.index(list.indexOfValue(value), n, value.get_type() == Type::STRING);
      port.setValue(list.valueAtIndex(i));
    }
  };
  if(auto combo = qobject_cast<Process::ComboBox*>(&port))
    return select(*combo);
  if(auto choices = qobject_cast<Process::Enum*>(&port))
    return select(*choices);

  if(auto grid = qobject_cast<Process::GridChooser*>(&port))
  {
    if(w.type != W::Cycle)
      setGridValue(*grid, a.gridValue(*grid, ossia::convert<ossia::vec2f>(value)));
    return;
  }
  if(auto time = qobject_cast<Process::TimeChooser*>(&port))
  {
    if(w.type == W::Cycle)
      return;
    auto t = ossia::convert<ossia::vec2f>(value);
    t[0] = t[1] == Process::TimeChooser::Free
               ? a.seconds(t[0], time->getMin(), time->getMax())
               : a.note(t[0]);
    return time->setValue(t);
  }
  if(axis < 0)
  {
    auto choices = ossia::get_values(domain);
    if(!choices.empty())
    {
      auto it = std::find(choices.begin(), choices.end(), value);
      const int i = it == choices.end() ? -1 : int(it - choices.begin());
      return port.setValue(choices[a.index(i, choices.size(), value.get_type() == Type::STRING)]);
    }
  }
  if(w.type == W::Cycle)
    return;

  const auto min = domain.get_min();
  const auto max = domain.get_max();
  auto vector = [&]<typename T>(T v) {
    const auto low = min.target<T>();
    const auto high = max.target<T>();
    const auto lo = min.target<int>();
    const auto hi = max.target<int>();
    for(int i = 0; i < int(v.size()); ++i)
      if(axis < 0 || i == axis)
      {
        if(lo && hi)
          v[i] = std::round(a.change(v[i], *lo, *hi, true));
        else
          v[i] = a.change(v[i], low ? (*low)[i] : 0., high ? (*high)[i] : 1.);
      }
    port.setValue(v);
  };
  if(auto v = value.target<ossia::vec2f>()) return vector(*v);
  if(auto v = value.target<ossia::vec3f>()) return vector(*v);
  if(auto v = value.target<ossia::vec4f>()) return vector(*v);
  if(axis >= 0)
    return;
  if(auto b = value.target<bool>())
    return port.setValue(absolute ? w.option >= 50 : !limit && w.type == W::Compact ? !*b : direction > 0);
  const double low = min.valid() ? ossia::convert<double>(min) : 0.;
  const double high = max.valid() ? ossia::convert<double>(max) : 1.;
  if(auto v = value.target<int>())
    port.setValue(int(std::round(a.change(*v, low, high, true))));
  else if(auto v = value.target<float>())
    port.setValue(float(a.change(*v, low, high)));
}
}

ParameterBank::ParameterBank(const score::DocumentContext& doc, KeyRepeat& holds)
    : m_doc{doc}
    , m_holds{holds}
{
  connect(&doc.selectionStack, &score::SelectionStack::currentSelectionChanged,
          this, &ParameterBank::followSelection);
  followSelection();
}

Process::ProcessModel* ParameterBank::process() const noexcept { return m_process; }

void ParameterBank::followSelection()
{
  if(!m_locked || !m_process)
  {
    m_locked = false;
    const auto selection = m_doc.selectionStack.currentSelection();
    QObject* obj = selection.size() == 1 ? selection.at(0).data() : nullptr;
    if(auto port = qobject_cast<Process::Port*>(obj))
      obj = port->parent();
    auto selected = qobject_cast<Process::ProcessModel*>(obj);
    if(selected != m_process)
    {
      if(m_process)
        disconnect(m_process, nullptr, this, nullptr);
      m_process = selected;
      m_offset = 0;
      if(selected)
      {
        using Model = Process::ProcessModel;
        connect(selected, &Model::inletsChanged, this, &ParameterBank::reload, Qt::QueuedConnection);
        connect(selected, &Model::controlAdded, this, &ParameterBank::reload, Qt::QueuedConnection);
        connect(selected, &Model::controlRemoved, this, &ParameterBank::reload, Qt::QueuedConnection);
        connect(selected, &QObject::destroyed, this, &ParameterBank::followSelection, Qt::QueuedConnection);
      }
    }
    reload();
  }
}

void ParameterBank::reload()
{
  resetGestures();
  m_holds.stop(KeyRepeat::Mapping);
  m_holds.stop(KeyRepeat::Gain);
  m_holds.stop(KeyRepeat::Pan);
  m_controls.clear();
  if(m_process)
  {
    // Append newly supported types so existing scalar layouts keep their slots.
    for(bool extended : {false, true})
      for(auto* inlet : m_process->inlets())
      {
        auto* p = qobject_cast<Port*>(inlet);
        if(!p || p->changesPorts)
          continue;
        const auto t = p->value().get_type();
        if(extended ? t == Type::VEC2F || t == Type::VEC3F || t == Type::VEC4F
                          || (t == Type::STRING && !ossia::get_values(p->domain().get()).empty())
                    : t == Type::BOOL || t == Type::INT || t == Type::FLOAT || t == Type::IMPULSE)
          m_controls.emplace_back(p);
      }
  }
  if(m_offset >= std::ssize(m_controls))
    m_offset = 0;
  if(onChanged)
    onChanged();
}

void ParameterBank::resize(int width)
{
  if(width != int(m_gestures.size()))
  {
    m_width = std::max(1, width);
    m_gestures.resize(width);
    m_offset = 0;
  }
}

void ParameterBank::resetGestures()
{
  m_holds.stop(KeyRepeat::Control);
  for(auto& gesture : m_gestures)
    gesture.time.invalidate();
}

Port* ParameterBank::control(int slot) const
{
  const int index = m_offset + slot;
  return m_process && index < std::ssize(m_controls) ? m_controls[index].data() : nullptr;
}

void ParameterBank::press(
    const W& w, int row, int delta, int doubleClickIntervalMs, int columns, bool repeating)
{
  if(w.type == W::SelectionLock)
  {
    m_locked = !m_locked && m_process;
    return followSelection();
  }
  if(w.group() == W::Mapping)
  {
    int offset = m_offset;
    switch(w.type)
    {
      case W::PreviousBank: offset = (m_offset - 1) / m_width * m_width; break;
      case W::NextBank: offset = (m_offset / m_width + 1) * m_width; break;
      case W::PreviousChannel: --offset; break;
      case W::NextChannel: ++offset; break;
      default: return;
    }
    if(offset < 0 || offset >= std::ssize(m_controls) || offset == m_offset)
      return m_holds.stop(KeyRepeat::Mapping);
    if(!repeating)
      m_holds.start(w.anchor, KeyRepeat::Mapping, KeyRepeat::Discrete);
    m_offset = offset;
    return resetGestures();
  }

  auto* p = control(w.slot);
  if(!p || !supportsAxis(*p, w.axis()))
    return m_holds.stop(KeyRepeat::Control, w.slot);
  auto& gesture = m_gestures[w.slot];
  const auto type = p->value().get_type();
  if(repeating)
  {
    gesture.time.invalidate();
    if(type == Type::BOOL || type == Type::IMPULSE)
      return m_holds.stop(KeyRepeat::Control, w.slot);
    return adjust(*p, w, row == 0 ? 1 : -1, false);
  }
  m_holds.stop(KeyRepeat::Control, w.slot);
  if(delta)
  {
    gesture.time.invalidate();
    return adjust(*p, w, delta, false);
  }
  if(type == Type::IMPULSE)
    return p->setValue(ossia::impulse{});
  auto startRepeat = [&] {
    if(type == Type::BOOL)
      return;
    const bool choice = w.type == W::Cycle || type == Type::STRING
                        || qobject_cast<Process::ComboBox*>(p) || qobject_cast<Process::Enum*>(p);
    m_holds.start(w.anchor + row * columns, KeyRepeat::Control,
                  choice ? KeyRepeat::Discrete : KeyRepeat::Continuous, w.slot);
  };
  if(w.type == W::Cycle)
    startRepeat();
  if(w.type == W::Absolute || w.type == W::Cycle)
    return adjust(*p, w, 1, false);

  const int key = w.dial() ? -1 - w.anchor : w.anchor;
  if(!gesture.time.isValid() || key != gesture.key || row != gesture.row
     || gesture.time.elapsed()
            > (doubleClickIntervalMs ? doubleClickIntervalMs : QApplication::doubleClickInterval()))
    gesture.clicks = 0;
  gesture.key = key;
  gesture.row = row;
  gesture.time.start();
  const int clicks = ++gesture.clicks;
  if(w.height() > 1)
  {
    const int direction = row == 0 ? 1 : row == w.height() - 1 ? -1 : 0;
    if(clicks == 2)
      gesture.time.invalidate();
    if(direction)
    {
      if(clicks == 1)
        startRepeat();
      return adjust(*p, w, direction, clicks == 2);
    }
    if(clicks == 2)
      reset(*p);
    return;
  }
  if(clicks == 3)
  {
    gesture.time.invalidate();
    return adjust(*p, w, -1, true);
  }
  if(clicks == 2)
    return reset(*p);
  if(w.type == W::Compact)
  {
    startRepeat();
    adjust(*p, w, 1, false);
  }
  else if(auto b = p->value().target<bool>())
    p->setValue(!*b);
}

void ParameterBank::decorate(const W& w, int row, bool pressed, Style& s) const
{
  if(w.group() == W::Mapping)
  {
    switch(w.type)
    {
      case W::PreviousBank: s.text = tr("◀ bank"); break;
      case W::NextBank: s.text = tr("bank ▶"); break;
      case W::PreviousChannel: s.text = tr("◀ channel"); break;
      case W::NextChannel: s.text = tr("channel ▶"); break;
      case W::ProcessName: s.text = m_process ? m_process->metadata().getName() : tr("No process"); break;
      case W::SelectionLock:
        if(m_locked && m_process)
        {
          s.text = tr("Unpin\n%1").arg(m_process->metadata().getName());
          s.background = QColor{0x2f, 0x7d, 0x32};
        }
        break;
      default: break;
    }
    return;
  }
  auto p = control(w.slot);
  if(!p || !supportsAxis(*p, w.axis()))
  {
    s = {};
    return;
  }
  const auto name = !p->name().isEmpty() ? p->name() : QStringLiteral("#%1").arg(w.slot + 1);
  const bool on = p->value().target<bool>() && *p->value().target<bool>();
  if(w.height() == 1 || (w.type == W::Strip && row == 1)
     || p->value().get_type() == Type::IMPULSE)
  {
    s.background = pressed || on ? QColor{0x2f, 0x7d, 0x32} : QColor{0x22, 0x22, 0x22};
    s.text = name;
    if(w.type == W::Absolute)
      s.text += QStringLiteral("\n→ %1%").arg(w.option);
    else
      s.text += QChar('\n') + formatValue(*p, w.type);
    return;
  }
  const bool up = row == 0;
  if(!pressed && !on)
    s.background = up ? QColor{0x16, 0x49, 0x46} : QColor{0x53, 0x2f, 0x43};
  s.text = up ? QStringLiteral("+") : QStringLiteral("−");
  if((w.type == W::Fine || w.type == W::Coarse) && p->value().get_type() == Type::FLOAT
     && !qobject_cast<Process::ComboBox*>(p))
    s.text += w.type == W::Fine ? QStringLiteral("1%") : QStringLiteral("25%");
  if(w.axis() >= 0)
    s.text.prepend(QChar("XYZ"[w.axis()]));
  if(w.height() == 2)
  {
    if(up)
      s.text += QChar('\n') + name;
    else
      s.text.prepend(formatValue(*p, w.type) + QChar('\n'));
  }
}
}
