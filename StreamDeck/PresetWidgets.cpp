#include "PresetWidgets.hpp"

#include <Process/ApplicationPlugin.hpp>
#include <Process/Commands/SetControlValue.hpp>
#include <Process/Dataflow/WidgetInlets.hpp>
#include <Process/PresetTree.hpp>
#include <Process/Process.hpp>

#include <score/application/GUIApplicationContext.hpp>
#include <score/command/Dispatchers/MacroCommandDispatcher.hpp>
#include <score/document/DocumentContext.hpp>

#include <QHash>
#include <QRandomGenerator>

#include <algorithm>
#include <cmath>
#include <random>
#include <type_traits>

namespace StreamDeck
{
namespace
{
using W = RemoteWidget;
using Control = Process::ControlInlet;
using Type = ossia::val_type;

void cyclePreset(
    const score::DocumentContext& doc, Process::ProcessModel& proc, int64_t steps)
{
  const auto& library = doc.app.applicationPlugin<Process::ApplicationPlugin>().presets;
  auto builtins = proc.builtinPresets();
  std::erase_if(builtins, [&](const auto& p) { return !proc.presetMatches(p); });
  const auto presets = Process::PresetTree{proc, library, builtins}.ordered();
  if(presets.empty())
    return;

  const auto current = std::find_if(presets.begin(), presets.end(), [&](auto* p) {
    return Process::isCurrentPreset(proc, *p);
  });
  // Without a cursor, Next starts at the first and Previous at the last.
  const int64_t n = presets.size();
  const int64_t start = current == presets.end() ? (steps > 0 ? -1 : 0)
                                                 : current - presets.begin();
  Process::loadPreset(proc, *presets[((start + steps) % n + n) % n], doc);
}

ossia::value randomValue(const Control& c)
{
  auto& rng = *QRandomGenerator::global();
  const auto entry = [&](const auto& list) {
    const int n = list.getValues().size();
    return n ? list.valueAtIndex(rng.bounded(n)) : ossia::value{};
  };
  if(auto combo = qobject_cast<const Process::ComboBox*>(&c))
    return entry(*combo);
  if(auto choices = qobject_cast<const Process::Enum*>(&c))
    return entry(*choices);

  const auto& domain = c.domain().get();
  const auto& dom = domain.v;
  const auto pick = [&](const auto& values) -> ossia::value {
    return values[rng.bounded(int(values.size()))];
  };
  if(auto d = dom.target<ossia::domain_base<ossia::value>>(); d && !d->values.empty())
  {
    const auto& v = d->values[rng.bounded(int(d->values.size()))];
    return v.get_type() == c.value().get_type() ? v : ossia::value{};
  }

  const auto number = [&]<typename T>() -> ossia::value {
    if(auto d = dom.target<ossia::domain_base<T>>(); d && !d->values.empty())
      return pick(d->values);
    const auto lo = domain.maybe_min<T>();
    const auto hi = domain.maybe_max<T>();
    if(!lo || !hi || *lo > *hi)
      return {};
    if constexpr(std::is_same_v<T, int>)
      return std::uniform_int_distribution<int>{*lo, *hi}(rng);
    else if(std::isfinite(*lo) && std::isfinite(*hi))
      return std::lerp(double(*lo), double(*hi), rng.generateDouble());
    return {};
  };
  switch(c.value().get_type())
  {
    case Type::BOOL: return bool(rng.bounded(2));
    case Type::FLOAT: return number.operator()<float>();
    case Type::INT: return number.operator()<int>();
    case Type::STRING:
      if(auto d = dom.target<ossia::domain_base<std::string>>(); d && !d->values.empty())
        return pick(d->values);
      break;
    default: break;
  }
  return {};
}

bool continuous(const Control& c)
{
  const auto type = c.value().get_type();
  if(c.changesPorts || (type != Type::FLOAT && type != Type::VEC2F
                        && type != Type::VEC3F && type != Type::VEC4F))
    return false;
  // A vec2 can encode a time and a discrete mode, not two continuous axes.
  if(qobject_cast<const Process::ComboBox*>(&c) || qobject_cast<const Process::Enum*>(&c)
     || qobject_cast<const Process::TimeChooser*>(&c)
     || qobject_cast<const Process::GridChooser*>(&c))
    return false;

  const auto& dom = c.domain().get().v;
  if(!dom)
    return true;
  if(auto d = dom.target<ossia::domain_base<float>>())
    return d->values.empty();
  if(auto d = dom.target<ossia::domain_base<ossia::value>>())
    return d->values.empty();
  const auto freeAxes = [](const auto* d) {
    return d && std::ranges::all_of(d->values, [](const auto& axis) { return axis.empty(); });
  };
  switch(type)
  {
    case Type::VEC2F: return freeAxes(dom.target<ossia::vecf_domain<2>>());
    case Type::VEC3F: return freeAxes(dom.target<ossia::vecf_domain<3>>());
    case Type::VEC4F: return freeAxes(dom.target<ossia::vecf_domain<4>>());
    default: return false;
  }
}

using Snapshot = QHash<int, ossia::value>;

ossia::value morph(const Control& c, const Snapshot& a, const Snapshot& b, float t)
{
  const auto id = c.id().val();
  const auto x = a.constFind(id);
  const auto y = b.constFind(id);
  const auto type = c.value().get_type();
  if(x == a.cend() || y == b.cend() || x->get_type() != type || y->get_type() != type
     || !continuous(c))
    return {};

  auto blend = [&](auto p) -> ossia::value {
    const auto& q = y->get<decltype(p)>();
    if constexpr(std::is_same_v<decltype(p), float>)
    {
      if(!std::isfinite(p) || !std::isfinite(q))
        return {};
      p = std::lerp(p, q, t);
    }
    else
    {
      for(std::size_t i = 0; i < p.size(); ++i)
      {
        if(!std::isfinite(p[i]) || !std::isfinite(q[i]))
          return {};
        p[i] = std::lerp(p[i], q[i], t);
      }
    }
    return ossia::apply_domain(c.domain().get(), ossia::bounding_mode::CLIP, p);
  };
  switch(type)
  {
    case Type::FLOAT: return blend(x->get<float>());
    case Type::VEC2F: return blend(x->get<ossia::vec2f>());
    case Type::VEC3F: return blend(x->get<ossia::vec3f>());
    case Type::VEC4F: return blend(x->get<ossia::vec4f>());
    default: return {};
  }
}
}

struct PresetWidgets::Slot
{
  Process::Preset preset;
  Snapshot controls;
};

PresetWidgets::PresetWidgets(const score::DocumentContext& doc)
    : m_doc{doc}
{
}

PresetWidgets::~PresetWidgets() = default;

bool PresetWidgets::canMorph(const W& w, const Process::ProcessModel& target) const
{
  auto matches = [&](int i) {
    return i >= 0 && i < std::ssize(m_slots) && m_slots[i] && !m_slots[i]->controls.isEmpty()
           && target.presetMatches(m_slots[i]->preset);
  };
  return matches(w.morphSource) && matches(w.morphDestination);
}

void PresetWidgets::press(RemoteWidget w, Process::ProcessModel* target, int delta)
{
  if(!target || !delta)
    return;
  switch(w.type)
  {
    case W::SavePreset:
    case W::RecallPreset: {
      if(w.option < 0 || w.option >= int(m_slots.size()))
        return;
      auto& slot = m_slots[w.option];
      if(w.type == W::RecallPreset)
      {
        if(slot && target->presetMatches(slot->preset))
          Process::loadPreset(*target, slot->preset, m_doc);
        return;
      }
      slot = std::make_unique<Slot>();
      slot->preset = target->savePreset();
      for(auto* port : target->inlets())
        if(auto* c = qobject_cast<Control*>(port); c && continuous(*c))
          slot->controls.insert(c->id().val(), c->value());
      return;
    }
    case W::PreviousPreset: return cyclePreset(m_doc, *target, -int64_t(delta));
    case W::NextPreset: return cyclePreset(m_doc, *target, delta);
    case W::Morph:
      if(!canMorph(w, *target))
        return;
      break;
    case W::Randomize:
    case W::ResetAll: break;
    default: return;
  }

  // Build one undo step without mutating the inlets being traversed. Structural
  // controls require a different gesture that can remove ports and their cables.
  MacroCommandDispatcher<Process::SetControlValues> edit{m_doc.commandStack};
  const float t = std::clamp(w.option, 0, 100) / 100.f;
  for(auto* port : target->inlets())
  {
    auto* c = qobject_cast<Control*>(port);
    if(!c || c->changesPorts || c->value().get_type() == Type::IMPULSE)
      continue;
    if(w.type == W::ResetAll)
    {
      const auto& init = c->init();
      if(init.valid() && init.get_type() != Type::IMPULSE && init != c->value())
        edit.submit(new Process::SetControlValue{*c, init});
      continue;
    }
    auto v = w.type == W::Randomize
                 ? randomValue(*c)
                 : morph(*c, m_slots[w.morphSource]->controls,
                         m_slots[w.morphDestination]->controls, t);
    if(v.valid() && v.get_type() != Type::IMPULSE && v != c->value())
      edit.submit(new Process::SetControlValue{*c, std::move(v)});
  }
  edit.commit();
}

void PresetWidgets::decorate(RemoteWidget w, Process::ProcessModel* target, Style& s)
{
  bool enabled = target;
  switch(w.type)
  {
    case W::SavePreset:
    case W::RecallPreset: {
      if(w.option < 0 || w.option >= int(m_slots.size()))
        return;
      const auto& slot = m_slots[w.option];
      s.text += QStringLiteral(" %1").arg(w.option + 1);
      const bool matches = target && slot && target->presetMatches(slot->preset);
      if(!slot)
        s.text += QObject::tr("\nEmpty");
      else if(target && !matches)
        s.text += QObject::tr("\nOther");
      else
        s.text += QObject::tr("\nSaved");
      if(w.type == W::RecallPreset)
        enabled = matches;
      break;
    }
    case W::Morph:
      s.text += QStringLiteral(" %1%\n%2 → %3")
                    .arg(w.option).arg(w.morphSource + 1).arg(w.morphDestination + 1);
      enabled = target && canMorph(w, *target);
      break;
    case W::PreviousPreset:
    case W::NextPreset:
      if(target)
        if(auto name = Process::presetCursor(*target).value(1); !name.isEmpty())
          s.text += QChar('\n') + name.left(16);
      break;
    default: break;
  }
  if(!enabled)
    s.background = QColor{0x32, 0x32, 0x32};
}
}
