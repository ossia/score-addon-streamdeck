#pragma once
#include "Layout.hpp"

#include <QPersistentModelIndex>
#include <QTimer>

namespace score
{
struct DocumentContext;
}
namespace Explorer
{
class DeviceExplorerModel;
}

namespace StreamDeck
{
class DeviceTreeWidgets
{
public:
  explicit DeviceTreeWidgets(const score::DocumentContext& doc);

  void resize(int count);
  void press(const RemoteWidget& w);
  void release(int key);
  void stopRepeat() { m_repeat.stop(); }
  void decorate(const RemoteWidget& w, Style& s);

private:
  void adjust(Explorer::DeviceExplorerModel& model, bool repeating);
  int sync(const Explorer::DeviceExplorerModel& model);
  QModelIndex entry(const Explorer::DeviceExplorerModel& model, int slot) const;

  const score::DocumentContext& m_doc;
  // Follow insertions and renames, but never retarget a deleted leaf to its successor.
  QPersistentModelIndex m_folder;
  QPersistentModelIndex m_selected;
  QTimer m_repeat;
  int m_valueKey{-1};
  RemoteWidget::Type m_action{};
  int m_count{1};
  int m_page{};
};
}
