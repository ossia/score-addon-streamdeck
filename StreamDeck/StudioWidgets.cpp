#include "StudioWidgets.hpp"

#include <Engine/ApplicationPlugin.hpp>
#include <Execution/ExecutionController.hpp>
#include <Process/Dataflow/NodeItem.hpp>
#include <Scenario/Application/ScenarioActions.hpp>
#include <Scenario/Document/Interval/FullView/NodalIntervalView.hpp>
#include <Scenario/Document/Interval/IntervalPresenter.hpp>
#include <Scenario/Document/Interval/LayerData.hpp>
#include <Scenario/Document/Interval/SlotPresenter.hpp>
#include <Scenario/Document/ScenarioDocument/ScenarioDocumentPresenter.hpp>
#include <Scenario/Document/ScenarioDocument/ScenarioDocumentView.hpp>
#include <Scenario/Process/Algorithms/Accessors.hpp>

#include <score/actions/ActionManager.hpp>
#include <score/application/GUIApplicationContext.hpp>
#include <score/document/DocumentInterface.hpp>
#include <score/graphics/ZoomItem.hpp>
#include <score/selection/SelectionDispatcher.hpp>
#include <score/selection/SelectionStack.hpp>

#include <core/document/Document.hpp>
#include <core/presenter/CoreActions.hpp>

#include <ossia/detail/small_vector.hpp>

#include <QAction>
#include <QApplication>
#include <QGraphicsScene>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <utility>

namespace StreamDeck
{
namespace
{
using W = RemoteWidget;
using Presenter = Scenario::ScenarioDocumentPresenter;

template <typename Action>
QAction* action()
{
  const auto& actions = score::GUIAppContext().actions.get();
  auto it = actions.find(score::MetaAction<Action>::key());
  return it != actions.end() ? it->second.action() : nullptr;
}

QAction* editAction(W::Type type)
{
  switch(type)
  {
    case W::Save: return action<Actions::Save>();
    case W::Copy: return action<Actions::CopyContent>();
    case W::Paste: return action<Actions::PasteElements>();
    case W::Duplicate: return action<Actions::Duplicate>();
    case W::Delete: return action<Actions::RemoveElements>();
    case W::Undo: return action<Actions::Undo>();
    case W::Redo: return action<Actions::Redo>();
    default: return nullptr;
  }
}

bool canTrigger(const score::DocumentContext& doc, W::Type type, const QAction& a)
{
  if(!a.isEnabled())
    return false;
  // The menu actions can stay enabled when their target has lost focus.
  if(type == W::Duplicate)
    return Scenario::focusedScenarioModel(doc) != nullptr;
  if(type == W::Copy || type == W::Paste)
  {
    auto p = score::IDocument::try_presenterDelegate<Presenter>(doc.document);
    return p && QApplication::focusWidget() == &p->view().view();
  }
  return true;
}

template <typename T>
T* nearest(QObject* obj)
{
  for(; obj; obj = obj->parent())
    if(auto result = dynamic_cast<T*>(obj))
      return result;
  return nullptr;
}

// Start just outside the list if nothing in it is selected.
std::int64_t cycle(std::int64_t index, std::int64_t count, std::int64_t steps)
{
  if(index == count)
    index = steps > 0 ? -1 : 0;
  return ((index + steps) % count + count) % count;
}

Scenario::StateModel* cue(
    const Scenario::ScenarioInterface& scenario, QObject* selected, std::int64_t steps)
{
  using State = Scenario::StateModel;
  ossia::small_vector<State*, 16> cues;
  for(auto& state : scenario.getStates())
    if(!state.empty())
      cues.push_back(&state);
  if(cues.empty())
    return nullptr;

  auto key = [&](State* state) {
    return std::pair{scenario.event(state->eventId()).date().impl, state->id().val()};
  };
  std::sort(cues.begin(), cues.end(), [&](State* a, State* b) { return key(a) < key(b); });
  auto index = std::ssize(cues);
  if(auto state = qobject_cast<State*>(selected))
  {
    // A selected empty state still establishes a position in the timeline.
    auto it = std::lower_bound(cues.begin(), cues.end(), key(state),
                               [&](State* s, const auto& k) { return key(s) < k; });
    index = it - cues.begin();
    if(steps > 0 && (it == cues.end() || *it != state))
      --index;
  }
  return cues[cycle(index, std::ssize(cues), steps)];
}

void selectProcess(
    score::SelectionDispatcher& selection, QObject* host,
    Process::ProcessModel* current, std::int64_t steps)
{
  auto select = [&](auto& processes) {
    if(processes.empty())
      return;
    auto it = processes.begin();
    std::int64_t index = 0;
    while(it != processes.end() && &*it != current)
    {
      ++it;
      ++index;
    }
    it = processes.begin();
    std::advance(it, cycle(index, std::ssize(processes), steps));
    selection.select(*it);
  };
  if(auto interval = qobject_cast<Scenario::IntervalModel*>(host))
    select(interval->processes);
  else if(auto state = qobject_cast<Scenario::StateModel*>(host))
    select(state->stateProcesses);
}

// The canvas's zoom methods are test-exported only. Use its own +/- and
// fit controls, which update both the transform and the saved viewport.
score::ZoomItem* nodalControls(Presenter& presenter)
{
  if(auto display = ossia::get_if<Scenario::CentralNodalDisplay>(&presenter.display()))
    for(auto item : display->presenter->childItems())
      if(auto controls = dynamic_cast<score::ZoomItem*>(item))
        return controls;
  return nullptr;
}

void centerProcess(Presenter& presenter, Process::ProcessModel& process)
{
  auto& view = presenter.view();
  if(auto display = ossia::get_if<Scenario::CentralNodalDisplay>(&presenter.display()))
  {
    auto& canvas = *display->presenter;
    for(auto item : canvas.nodeContainer().childItems())
    {
      auto node = dynamic_cast<Process::NodeItem*>(item);
      if(!node || &node->model() != &process)
        continue;

      // Make a tiny node readable after Fit, but let score shrink it if
      // necessary. Center the actual drawing, including the title and ports.
      if(canvas.zoom() < 1.)
        if(auto controls = nodalControls(presenter))
          controls->rescale();
      Scenario::revealInNodalView(*node);
      const auto offset
          = node->sceneBoundingRect().center() - view.visibleSceneRect().center();
      view.view().autoScrollBy(offset.toPoint());
      return;
    }
    return;
  }
  if(auto interval = presenter.displayedIntervalPresenter())
    for(const auto& slot : interval->getSlots())
      if(auto layers = slot.getLayerSlot())
        for(const auto& layer : layers->layers)
          if(&layer.model() == &process && !layer.layers().empty())
            return view.view().centerOn(layer.layers().front().container);

  // A timeline can also contain nodes inside effects slots. Scroll the
  // slot into view before asking its own canvas to reveal the node.
  for(auto item : view.scene().items())
  {
    auto node = dynamic_cast<Process::NodeItem*>(item);
    if(node && &node->model() == &process)
    {
      view.view().centerOn(node);
      Scenario::revealInNodalView(*node);
      return;
    }
  }
}
}

StudioWidgets::StudioWidgets(const score::DocumentContext& doc)
    : m_doc{doc}
{
}

void StudioWidgets::press(W w, Process::ProcessModel* target, int delta)
{
  if(!delta || score::GUIAppContext().currentDocument() != &m_doc)
    return;
  if(auto a = editAction(w.type))
  {
    if(canTrigger(m_doc, w.type, *a))
      a->trigger();
    return;
  }

  const auto objects = m_doc.selectionStack.currentSelection();
  QObject* selected = objects.empty() ? nullptr : objects.at(0).data();
  auto obj = selected ? selected : target;
  auto interval = [&] {
    if(auto itv = nearest<Scenario::IntervalModel>(obj))
      return itv;
    return nearest<Scenario::IntervalModel>(target);
  };
  score::SelectionDispatcher selection{m_doc.selectionStack};
  const std::int64_t steps = delta;
  switch(w.type)
  {
    case W::TriggerEvent:
      if(auto sync = qobject_cast<Scenario::TimeSyncModel*>(obj))
        sync->triggeredByGui();
      else if(auto ev = qobject_cast<Scenario::EventModel*>(obj))
        Scenario::parentTimeSync(*ev, Scenario::parentScenario(*ev)).triggeredByGui();
      else if(auto state = qobject_cast<Scenario::StateModel*>(obj))
        Scenario::parentTimeSync(*state, Scenario::parentScenario(*state)).triggeredByGui();
      else if(auto itv = interval())
        Scenario::endTimeSync(*itv, Scenario::parentScenario(*itv)).triggeredByGui();
      return;
    case W::LaunchInterval:
      if(auto itv = interval())
        m_edit.play(itv);
      return;
    case W::StopInterval:
      if(auto itv = interval())
      {
        // Launching from stopped makes this interval the execution root.
        // stop(interval) only addresses children of a running scenario.
        if(auto engine = m_doc.app.findGuiApplicationPlugin<::Engine::ApplicationPlugin>())
        {
          auto& exec = engine->execution();
          if(exec.has_execution() && exec.execution_interval() == itv)
            return exec.request_stop();
          exec.request_stop_interval(*itv);
        }
      }
      return;
    case W::ActivateState:
      if(auto state = nearest<Scenario::StateModel>(obj))
        m_edit.play(state);
      else if(auto ev = qobject_cast<Scenario::EventModel*>(obj))
      {
        if(!ev->states().empty())
          m_edit.play(&Scenario::parentScenario(*ev).state(ev->states().front()));
      }
      else if(auto itv = interval())
        m_edit.play(&Scenario::startState(*itv, Scenario::parentScenario(*itv)));
      return;
    case W::PreviousCue:
    case W::NextCue:
    {
      const auto* scenario = nearest<Scenario::ScenarioInterface>(obj);
      if(!scenario)
        scenario = nearest<Scenario::ScenarioInterface>(target);
      if(!scenario)
        scenario = Scenario::focusedScenarioInterface(m_doc);
      if(scenario)
        if(auto state = cue(*scenario, selected, w.type == W::NextCue ? steps : -steps))
        {
          selection.select(*state);
          m_edit.play(state);
        }
      return;
    }
    case W::PreviousProcess:
    case W::NextProcess:
    {
      auto current = nearest<Process::ProcessModel>(obj);
      auto host = obj;
      if(qobject_cast<Scenario::IntervalModel*>(obj)
         || qobject_cast<Scenario::StateModel*>(obj))
        current = nullptr;
      else if(current || target)
      {
        if(!current)
          current = target;
        host = current->parent();
      }
      selectProcess(selection, host, current, w.type == W::NextProcess ? steps : -steps);
      return;
    }
    case W::ParentInterval:
      if(auto parent = nearest<Scenario::IntervalModel>(obj ? obj->parent() : nullptr))
        selection.select(*parent);
      else if(!qobject_cast<Scenario::IntervalModel*>(obj))
        if(auto itv = interval())
          selection.select(*itv);
      return;
    default: break;
  }

  auto p = score::IDocument::try_presenterDelegate<Presenter>(m_doc.document);
  if(!p)
    return;
  switch(w.type)
  {
    case W::ZoomIn:
    case W::ZoomOut:
    {
      const auto amount = w.type == W::ZoomIn ? steps : -steps;
      auto controls = nodalControls(*p);
      for(auto n = std::abs(amount); n > 0; --n)
      {
        if(!controls)
          p->view().zoom(amount, 0.);
        else if(amount > 0)
          controls->zoom();
        else
          controls->dezoom();
      }
      break;
    }
    // The active display pans its canvas or scrolls the timeline.
    case W::ScrollLeft: p->view().view().autoScrollBy({-100 * delta, 0}); break;
    case W::ScrollRight: p->view().view().autoScrollBy({100 * delta, 0}); break;
    case W::ScrollUp: p->view().view().autoScrollBy({0, -100 * delta}); break;
    case W::ScrollDown: p->view().view().autoScrollBy({0, 100 * delta}); break;
    case W::FocusSelection:
      if(auto itv = qobject_cast<Scenario::IntervalModel*>(obj))
        p->setDisplayedInterval(itv);
      else if(auto process = nearest<Process::ProcessModel>(obj))
        centerProcess(*p, *process);
      else if(target)
        centerProcess(*p, *target);
      break;
    case W::FitDocument:
      if(auto controls = nodalControls(*p))
        controls->recenter();
      else
        p->setLargeView();
      break;
    case W::SwitchView: p->setNodalMode(!p->isNodal()); break;
    default: break;
  }
}

void StudioWidgets::decorate(W w, Process::ProcessModel*, Style& s)
{
  if(score::GUIAppContext().currentDocument() != &m_doc)
    return;
  if(auto a = editAction(w.type); a && !canTrigger(m_doc, w.type, *a))
    s.background = QColor{55, 55, 55};
  if(w.type == W::SwitchView)
    if(auto p = score::IDocument::try_presenterDelegate<Presenter>(m_doc.document))
      s.text = p->isNodal() ? QStringLiteral("Timeline") : QStringLiteral("Nodal");
}
}
