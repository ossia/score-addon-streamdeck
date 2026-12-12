#pragma once
#include "Layout.hpp"

#include <QBasicTimer>
#include <QElapsedTimer>
#include <QPointer>

#include <functional>

namespace Process
{
class ProcessModel;
class ControlInlet;
}
namespace score
{
struct DocumentContext;
}

namespace StreamDeck
{
// The host's controller handles expose only scalar values, not their ports or
// domains. Keep the mapping on this deck so it can be pinned independently.
class ParameterBank final : public QObject
{
public:
  explicit ParameterBank(const score::DocumentContext& doc);
  void resize(int width);
  void resetGestures();
  void release(int key, int columns);
  void press(const RemoteWidget& w, int row, int delta, int doubleClickIntervalMs);
  void decorate(const RemoteWidget& w, int row, bool pressed, Style& s) const;
  Process::ProcessModel* process() const noexcept;
  std::function<void()> onChanged;

private:
  void timerEvent(QTimerEvent* event) override;
  void followSelection();
  void reload();
  Process::ControlInlet* control(int slot) const;
  const score::DocumentContext& m_doc;
  QPointer<Process::ProcessModel> m_process;
  std::vector<QPointer<Process::ControlInlet>> m_controls;
  int m_width{1};
  int m_offset{};
  bool m_locked{};
  struct Gesture
  {
    QElapsedTimer time;
    QBasicTimer repeat;
    RemoteWidget::Type type{};
    int key{};
    int row{};
    int clicks{};
  };
  std::vector<Gesture> m_gestures;
};
}
