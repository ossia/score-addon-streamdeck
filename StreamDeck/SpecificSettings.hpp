#pragma once
#include <StreamDeck/Layout.hpp>
#include <StreamDeck/Model.hpp>

#include <QString>

#include <verdigris>

namespace StreamDeck
{
struct SpecificSettings
{
  QString path;
  QString serial;
  int vendorId{elgato_vendor_id};
  int productId{};
  int brightness{70};
  double rate{30.};
  Layout layout;

  //! Whether these settings open another deck, or another kind of deck.
  bool sameDeck(const SpecificSettings& o) const noexcept
  {
    return path == o.path && serial == o.serial && vendorId == o.vendorId
           && productId == o.productId && rate == o.rate;
  }
};

inline const Model& modelFor(const SpecificSettings& s)
{
  if(auto m = findModel(uint16_t(s.vendorId), uint16_t(s.productId)))
    return *m;
  return *findModel(elgato_vendor_id, 0x0080);
}
}

Q_DECLARE_METATYPE(StreamDeck::SpecificSettings)
W_REGISTER_ARGTYPE(StreamDeck::SpecificSettings)
