#pragma once
#include <QBasicTimer>
#include <QTimerEvent>

#include <vector>

namespace StreamDeck
{
// Opposite directions replace each other. Independent controls can repeat together.
class KeyRepeat
{
public:
  enum Target { Control, Mapping, Tree, Seek, Tempo, Gain, Pan, Brightness, Zoom, Horizontal, Vertical };
  enum Rate { Continuous, Discrete };

  explicit KeyRepeat(QObject& receiver) : m_receiver{receiver} { }

  void start(int key, Target target, Rate rate, int slot = 0)
  {
    stop(target, slot);
    auto& hold = m_held.emplace_back();
    hold.key = key;
    hold.target = target;
    hold.slot = slot;
    hold.period = rate == Continuous ? 75 : 200;
    hold.timer.start(rate == Continuous ? 300 : 400, Qt::PreciseTimer, &m_receiver);
  }

  void release(int key)
  {
    std::erase_if(m_held, [=](const Hold& h) { return h.key == key; });
  }

  void stop(Target target, int slot = -1)
  {
    std::erase_if(m_held, [=](const Hold& h) {
      return h.target == target && (slot < 0 || h.slot == slot);
    });
  }

  void clear() { m_held.clear(); }

  int next(const QTimerEvent& event)
  {
    for(auto& h : m_held)
      if(h.timer.timerId() == event.timerId())
      {
        if(h.period)
        {
          h.timer.start(h.period, Qt::PreciseTimer, &m_receiver);
          h.period = 0;
        }
        return h.key;
      }
    return -1;
  }

private:
  struct Hold
  {
    QBasicTimer timer;
    int key;
    Target target;
    int slot;
    int period;
  };
  QObject& m_receiver;
  std::vector<Hold> m_held;
};
}
