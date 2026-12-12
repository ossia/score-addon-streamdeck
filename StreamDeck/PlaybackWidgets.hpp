#pragma once
#include "Layout.hpp"

#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>

namespace score
{
struct DocumentContext;
}
namespace Process
{
class ProcessModel;
}
namespace Execution
{
class ExecutionController;
}
namespace Scenario
{
class IntervalModel;
}

namespace StreamDeck
{
class PlaybackWidgets
{
public:
  explicit PlaybackWidgets(const score::DocumentContext& doc);
  ~PlaybackWidgets();
  void press(RemoteWidget w, Process::ProcessModel* target, int delta = 1);
  void release(int key);
  void stopJog();
  void decorate(RemoteWidget w, Process::ProcessModel* target, Style& s);

private:
  const Scenario::IntervalModel* interval() const;
  void endScrub();
  void jog();

  const score::DocumentContext& m_doc;
  QPointer<Execution::ExecutionController> m_execution;
  QTimer m_jog;
  int m_jogKey{-1};
  int64_t m_jogDate{};
  int64_t m_jogStep{};
  QTimer m_scrubIdle;
  int64_t m_scrubDate{};
#if defined(STREAMDECK_RECORDING)
  QElapsedTimer m_lastTap;
  double m_beatMs{};
  int m_beats{};
#endif
};
}
