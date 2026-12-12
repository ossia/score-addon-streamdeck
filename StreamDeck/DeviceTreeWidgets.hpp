#pragma once
#include "Layout.hpp"

#include <QPersistentModelIndex>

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
  void decorate(const RemoteWidget& w, Style& s);

private:
  int sync(const Explorer::DeviceExplorerModel& model);
  QModelIndex entry(const Explorer::DeviceExplorerModel& model, int slot) const;

  const score::DocumentContext& m_doc;
  // Follow insertions and renames, but never retarget a deleted leaf to its successor.
  QPersistentModelIndex m_folder;
  QPersistentModelIndex m_selected;
  int m_count{1};
  int m_page{};
};
}
