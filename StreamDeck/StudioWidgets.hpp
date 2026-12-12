#pragma once
#include "Layout.hpp"

#include <JS/Qml/EditContext.hpp>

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
class StudioWidgets
{
public:
  explicit StudioWidgets(const score::DocumentContext& doc);
  void press(RemoteWidget w, Process::ProcessModel* target, int delta = 1);
  void decorate(RemoteWidget w, Process::ProcessModel* target, Style& s);

private:
  const score::DocumentContext& m_doc;
  JS::EditJsContext m_edit;
};
}
