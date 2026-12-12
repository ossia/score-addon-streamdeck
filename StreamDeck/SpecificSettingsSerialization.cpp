#include "SpecificSettings.hpp"

#include <score/serialization/DataStreamVisitor.hpp>
#include <score/serialization/JSONVisitor.hpp>

#include <QJsonDocument>

namespace
{
QByteArray layoutBytes(const StreamDeck::Layout& l)
{
  return QJsonDocument{StreamDeck::toJson(l)}.toJson(QJsonDocument::Compact);
}

StreamDeck::Layout layoutFromBytes(const QByteArray& b, const StreamDeck::SpecificSettings& s)
{
  return StreamDeck::layoutFromJson(QJsonDocument::fromJson(b).object(), modelFor(s));
}

void migrateRemoteMode(StreamDeck::SpecificSettings& s)
{
  using namespace StreamDeck;
  // The old mode hid any programmed pages. Keep them and their navigation.
  auto shift = [](auto& actions) {
    for(auto& a : actions)
      if(a.type == Action::GotoPage)
        ++a.page;
  };
  for(auto& page : s.layout.pages)
  {
    for(auto& b : page.buttons)
    {
      shift(b.press);
      shift(b.release);
    }
    for(auto& d : page.dials)
      shift(d.press);
  }
  s.layout.pages.insert(s.layout.pages.begin(), remotePage(modelFor(s)));
}
}

template <>
void DataStreamReader::read(const StreamDeck::SpecificSettings& n)
{
  // Preserve the old integer mode field in binary undo records.
  m_stream << n.path << n.serial << n.vendorId << n.productId << int{0} << n.brightness
           << n.rate << layoutBytes(n.layout);
  insertDelimiter();
}

template <>
void DataStreamWriter::write(StreamDeck::SpecificSettings& n)
{
  QByteArray layout;
  int mode{};
  m_stream >> n.path >> n.serial >> n.vendorId >> n.productId >> mode >> n.brightness
      >> n.rate >> layout;
  n.layout = layoutFromBytes(layout, n);
  if(mode == 1)
    migrateRemoteMode(n);
  checkDelimiter();
}

template <>
void JSONReader::read(const StreamDeck::SpecificSettings& n)
{
  obj["Path"] = n.path;
  obj["Serial"] = n.serial;
  obj["VendorId"] = n.vendorId;
  obj["ProductId"] = n.productId;
  obj["Brightness"] = n.brightness;
  obj["Rate"] = n.rate;
  obj["Layout"] = QString::fromUtf8(layoutBytes(n.layout));
}

template <>
void JSONWriter::write(StreamDeck::SpecificSettings& n)
{
  n.path = obj["Path"].toString();
  n.serial = obj["Serial"].toString();
  n.vendorId = StreamDeck::elgato_vendor_id;
  if(auto v = obj.tryGet("VendorId"))
    n.vendorId = v->toInt();
  n.productId = obj["ProductId"].toInt();
  if(auto v = obj.tryGet("Brightness"))
    n.brightness = v->toInt();
  if(auto v = obj.tryGet("Rate"))
    n.rate = v->toDouble();
  if(auto v = obj.tryGet("Layout"))
    n.layout = layoutFromBytes(v->toString().toUtf8(), n);
  if(auto mode = obj.tryGet("Mode"); mode && mode->toInt() == 1)
    migrateRemoteMode(n);
}
