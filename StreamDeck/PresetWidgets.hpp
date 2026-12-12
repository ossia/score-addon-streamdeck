#pragma once
#include "Layout.hpp"

#include <array>
#include <memory>

namespace score
{
struct DocumentContext;
}
namespace Process
{
class ProcessModel;
}

namespace StreamDeck
{
class PresetWidgets
{
public:
  explicit PresetWidgets(const score::DocumentContext& doc);
  ~PresetWidgets();

  void press(RemoteWidget w, Process::ProcessModel* target, int delta = 1);
  void decorate(RemoteWidget w, Process::ProcessModel* target, Style& s);

private:
  struct Slot;
  bool canMorph(const RemoteWidget& w, const Process::ProcessModel& target) const;
  const score::DocumentContext& m_doc;
  std::array<std::unique_ptr<Slot>, RemoteWidget::presetSlots> m_slots;
};
}
