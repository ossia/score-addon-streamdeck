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
class KeyRepeat;
class PlaybackWidgets
{
public:
  PlaybackWidgets(const score::DocumentContext& doc, KeyRepeat& holds);
  ~PlaybackWidgets();
  void press(const RemoteWidget& w, int delta, bool repeating);
  void decorate(RemoteWidget w, Process::ProcessModel* target, Style& s);

private:
  const Scenario::IntervalModel* interval() const;
  void endScrub();

  const score::DocumentContext& m_doc;
  QPointer<Execution::ExecutionController> m_execution;
  KeyRepeat& m_holds;
  int64_t m_seekDate{};
  QTimer m_scrubIdle;
  int64_t m_scrubDate{};
#if defined(STREAMDECK_RECORDING)
  QElapsedTimer m_lastTap;
  double m_beatMs{};
  int m_beats{};
#endif
};
}
