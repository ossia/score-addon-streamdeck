#include "DeviceTreeWidgets.hpp"

#include <State/ValueConversion.hpp>

#include <Explorer/DocumentPlugin/DeviceDocumentPlugin.hpp>

#include <score/application/GUIApplicationContext.hpp>
#include <score/document/DocumentContext.hpp>

#include <ossia/network/base/node.hpp>
#include <ossia/network/base/parameter.hpp>
#include <ossia/network/domain/domain.hpp>
#include <ossia/network/value/value_conversion.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <type_traits>

namespace StreamDeck
{
namespace
{
using W = RemoteWidget;
using Tree = Explorer::DeviceExplorerModel;
using Type = ossia::val_type;
const QColor dim{0x33, 0x33, 0x33};

bool folder(const Device::Node& node)
{
  return node.is<Device::DeviceSettings>() || node.hasChildren();
}

// The explorer keeps disconnected trees. Resolve the live parameter afresh: even
// a reconnect that preserves every model index can replace the underlying device.
ossia::net::device_base* connectedDevice(const Tree& model, const Device::Node& node)
{
  auto dev = model.deviceModel().list().findDevice(Device::deviceName(node));
  return dev && dev->connected() ? dev->getDevice() : nullptr;
}

ossia::net::parameter_base* parameter(const Tree& model, const Device::Node& node)
{
  auto dev = connectedDevice(model, node);
  if(!dev)
    return nullptr;
  auto live = Device::findNodeFromPath(node, *dev);
  auto p = live ? live->get_parameter() : nullptr;
  return p && Device::hasEditableValue(p->get_type()) ? p : nullptr;
}

QString treeValue(const ossia::value& value)
{
  if(auto str = value.target<std::string>())
    return State::convert::stringCellText(QByteArray::fromRawData(str->data(), str->size()));
  return valueToString(value);
}

ossia::net::parameter_base*
writable(const Tree& model, const QModelIndex& selected, W::Type key)
{
  if(!selected.isValid())
    return nullptr;
  const auto& node = model.nodeFromModelIndex(selected);
  if(node.hasChildren() || !node.isEditable())
    return nullptr;
  auto p = parameter(model, node);
  if(!p || p->get_access() == ossia::access_mode::GET || p->get_disabled()
     || p->get_muted() || p->get_node().children_count())
    return nullptr;
  const auto type = p->get_value_type();
  if(type != node.get<Device::AddressSettings>().value.get_type())
    return nullptr;
  if(type == Type::INT || type == Type::FLOAT
     || (key == W::TreeIncrease && (type == Type::BOOL || type == Type::IMPULSE)))
    return p;
  return nullptr;
}

template <typename T>
ossia::value step(T current, const ossia::domain& domain, int direction)
{
  if(!std::isfinite(current))
    return {};
  if(auto d = domain.v.target<ossia::domain_base<T>>(); d && !d->values.empty())
  {
    std::optional<T> nearest;
    for(auto v : d->values)
      if(std::isfinite(v) && (direction > 0 ? v > current && (!nearest || v < *nearest)
                                            : v < current && (!nearest || v > *nearest)))
        nearest = v;
    return nearest ? ossia::value{*nearest} : ossia::value{};
  }

  const auto min = domain.get_min();
  const auto max = domain.get_max();
  double lo = std::numeric_limits<T>::lowest(), hi = std::numeric_limits<T>::max();
  if(min.valid())
    lo = std::max(lo, ossia::convert<double>(min));
  if(max.valid())
    hi = std::min(hi, ossia::convert<double>(max));
  if(lo > hi)
    return {};
  double delta = 1.;
  if constexpr(std::is_floating_point_v<T>)
    delta = min.valid() && max.valid() ? (hi - lo) * .01 : .01;
  const T next = T(std::clamp(current + direction * delta, lo, hi));
  return next != current ? ossia::value{next} : ossia::value{};
}

}

void DeviceTreeWidgets::adjust(Tree& model, bool repeating)
{
  auto p = writable(model, m_selected, m_action);
  if(!p)
    return stopRepeat();
  const auto value = p->value();
  const bool numeric = value.get_type() == Type::INT || value.get_type() == Type::FLOAT;
  if(value.get_type() != p->get_value_type() || (repeating && !numeric))
    return stopRepeat();

  ossia::value next;
  if(auto b = value.target<bool>())
    next = !*b;
  else if(value.get_type() == Type::IMPULSE)
    next = ossia::impulse{};
  else
  {
    const auto& live = p->get_domain();
    const auto& domain = live ? live
        : model.nodeFromModelIndex(m_selected).get<Device::AddressSettings>().domain.get();
    const int direction = m_action == W::TreeIncrease ? 1 : -1;
    if(auto i = value.target<int>())
      next = step(*i, domain, direction);
    else if(auto f = value.target<float>())
      next = step(*f, domain, direction);
  }
  if(!next.valid())
    return stopRepeat();

  if(numeric && !repeating)
    m_repeat.start(300);
  const auto index
      = model.index(m_selected.row(), int(Explorer::Column::Value), m_selected.parent());
  if(!model.setData(index, QVariant::fromValue(std::move(next)), Qt::EditRole))
    stopRepeat();
}

DeviceTreeWidgets::DeviceTreeWidgets(const score::DocumentContext& doc)
    : m_doc{doc}
{
  QObject::connect(&m_repeat, &QTimer::timeout, &m_repeat, [this] {
    auto model = Explorer::try_deviceExplorerFromContext(m_doc);
    if(!model || m_doc.app.currentDocument() != &m_doc)
      return stopRepeat();
    sync(*model);
    if(m_repeat.interval() != 75)
      m_repeat.setInterval(75);
    adjust(*model, true);
  });
}

void DeviceTreeWidgets::release(int key)
{
  if(key == m_valueKey)
    stopRepeat();
}

void DeviceTreeWidgets::resize(int count)
{
  const int row = m_selected.isValid() ? m_selected.row() : m_page * m_count;
  m_count = std::max(1, count);
  m_page = row / m_count;
}

int DeviceTreeWidgets::sync(const Tree& model)
{
  const int last = std::max(0, model.rowCount(m_folder) - 1) / m_count;
  m_page = std::min(m_page, last);
  if(m_selected.isValid() && m_selected.row() / m_count != m_page)
    m_selected = QModelIndex{};
  return last;
}

QModelIndex DeviceTreeWidgets::entry(const Tree& model, int slot) const
{
  if(slot < 0 || slot >= m_count)
    return {};
  return model.index(m_page * m_count + slot, int(Explorer::Column::Name), m_folder);
}

void DeviceTreeWidgets::press(const W& w)
{
  stopRepeat();
  auto model = Explorer::try_deviceExplorerFromContext(m_doc);
  if(!model)
    return;
  const int last = sync(*model);
  switch(w.type)
  {
    case W::TreeEntry: {
      const auto index = entry(*model, w.slot);
      if(!index.isValid())
        return;
      if(!folder(model->nodeFromModelIndex(index)))
      {
        m_selected = index;
        return;
      }
      m_folder = index;
      m_page = 0;
      break;
    }
    case W::TreeRoot:
      m_folder = QModelIndex{};
      m_page = 0;
      break;
    case W::TreeUp:
      if(!m_folder.isValid())
        return;
      m_page = m_folder.row() / m_count;
      m_folder = m_folder.parent();
      break;
    case W::TreePrevious:
      if(!m_page)
        return;
      --m_page;
      break;
    case W::TreeNext:
      if(m_page == last)
        return;
      ++m_page;
      break;
    case W::TreeDecrease:
    case W::TreeIncrease:
      m_valueKey = w.anchor;
      m_action = w.type;
      return adjust(*model, false);
    default: return;
  }
  m_selected = QModelIndex{};
}

void DeviceTreeWidgets::decorate(const W& w, Style& s)
{
  auto model = Explorer::try_deviceExplorerFromContext(m_doc);
  if(!model)
  {
    s.background = dim;
    s.text = w.type == W::TreeEntry ? QString{} : QObject::tr("Unavailable");
    return;
  }
  const int last = sync(*model);
  bool enabled = true;
  switch(w.type)
  {
    case W::TreeEntry: {
      const auto index = entry(*model, w.slot);
      if(!index.isValid())
      {
        s = {};
        return;
      }
      const auto& node = model->nodeFromModelIndex(index);
      s.text = node.displayName();
      if(folder(node))
        s.text += QChar('/');
      if(auto addr = node.target<Device::AddressSettings>())
      {
        if(addr->value.valid())
        {
          if(auto p = parameter(*model, node))
            s.text += QChar('\n') + treeValue(p->value());
          else
            s.text += QObject::tr("\nOffline");
        }
      }
      else if(!connectedDevice(*model, node))
      {
        s.text += QObject::tr("\nOffline");
        enabled = false;
      }
      if(m_selected == index)
        s.background = QColor{0x2f, 0x7d, 0x32};
      break;
    }
    case W::TreePath:
      s.text = m_folder.isValid()
                   ? Device::address(model->nodeFromModelIndex(m_folder)).address.toString()
                   : QObject::tr("Devices");
      if(last)
        s.text += QStringLiteral("\n%1/%2").arg(m_page + 1).arg(last + 1);
      break;
    case W::TreeRoot: enabled = m_folder.isValid() || m_page; break;
    case W::TreeUp: enabled = m_folder.isValid(); break;
    case W::TreePrevious: enabled = m_page > 0; break;
    case W::TreeNext: enabled = m_page < last; break;
    case W::TreeIncrease:
    case W::TreeDecrease: {
      auto p = writable(*model, m_selected, w.type);
      enabled = p;
      if(p && p->get_value_type() == Type::BOOL)
        s.text = QObject::tr("Toggle");
      else if(p && p->get_value_type() == Type::IMPULSE)
        s.text = QObject::tr("Trigger");
      break;
    }
    default: break;
  }
  if(!enabled)
    s.background = dim;
}
}
