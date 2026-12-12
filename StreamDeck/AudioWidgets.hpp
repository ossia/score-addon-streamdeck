#pragma once
#include "Layout.hpp"

#include <QElapsedTimer>
#include <QPointer>

#include <memory>

namespace score
{
struct DocumentContext;
}
namespace Process
{
class AudioOutlet;
class ProcessModel;
}
namespace Execution
{
class PortTap;
}
namespace ossia
{
struct outlet;
}
namespace Recording
{
class RecordSession;
}
namespace StreamDeck
{
class AudioWidgets
{
public:
  explicit AudioWidgets(const score::DocumentContext& doc);
  ~AudioWidgets();

  void press(RemoteWidget w, Process::ProcessModel* target, int delta = 1);
  void decorate(RemoteWidget w, Process::ProcessModel* target, Style& s);
  void hide();

private:
  void meter(Process::AudioOutlet* outlet, Style& s);

  const score::DocumentContext& m_doc;
  QPointer<Process::AudioOutlet> m_outlet;
  const ossia::outlet* m_binding{};
  std::unique_ptr<Execution::PortTap> m_tap;
  QElapsedTimer m_refresh;
  uint64_t m_frame{};
  float m_peak{};
  QPointer<Recording::RecordSession> m_automation;
};
}
