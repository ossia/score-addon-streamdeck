#pragma once
#include <StreamDeck/Layout.hpp>

#include <QApplication>
#include <QSpinBox>

namespace StreamDeck
{
inline QSpinBox* makeClickIntervalSpinBox(QWidget* parent)
{
  auto spin = new QSpinBox{parent};
  spin->setRange(0, Layout::maxDoubleClickIntervalMs);
  spin->setSingleStep(25);
  spin->setSuffix(QObject::tr(" ms"));
  spin->setSpecialValueText(QObject::tr("System"));
  spin->setKeyboardTracking(false);
  spin->setToolTip(QObject::tr(
      "Maximum time between presses for double- and triple-clicks on this deck’s keys "
      "and dials. Set to 0 to use the system interval (%1 ms).")
                       .arg(QApplication::doubleClickInterval()));
  return spin;
}
}
