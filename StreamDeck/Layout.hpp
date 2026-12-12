#pragma once
#include <ossia/network/value/value.hpp>

#include <QColor>
#include <QJsonObject>
#include <QString>

#include <optional>
#include <vector>

namespace StreamDeck
{
enum class Align : uint8_t
{
  Center,
  Top,
  Bottom
};

struct Style
{
  QColor background{Qt::black};
  QColor textColor{Qt::white};
  //! A JavaScript template literal when it contains ${...}.
  QString text;
  QString image;
  //! Pixels; 0 fits the text to the key.
  int textSize{};
  Align align{Align::Center};
  int progress{-1}; //!< Live timeline percentage; negative hides the bar.

  bool operator==(const Style&) const = default;
};

//! The parts of a style that a state (active, feedback) replaces.
struct StyleOverride
{
  std::optional<QColor> background;
  std::optional<QColor> textColor;
  std::optional<QString> text;
  std::optional<QString> image;

  bool empty() const noexcept { return !background && !textColor && !text && !image; }
  void applyTo(Style& s) const;
  bool operator==(const StyleOverride&) const = default;
};

struct Action
{
  enum Type : uint8_t
  {
    Send,
    Toggle,
    Step,
    GotoPage,
    NextPage,
    PreviousPage,
    Script,
    Trigger,
  };

  Type type{Send};
  QString address;
  ossia::value value;
  double step{1.};
  int page{};
  QString script;
  bool toggle{};
  //! Milliseconds after the key event.
  int delay{};

  bool needsAddress() const noexcept { return type == Send || type == Toggle || type == Step; }
  QString deckAddress() const { return QStringLiteral("actions/") + address; }
  bool operator==(const Action&) const = default;
};

struct Feedback
{
  enum Condition : uint8_t
  {
    IsTrue,
    IsFalse,
    Equal,
    NotEqual,
    Greater,
    Less,
    Script
  };

  QString address;
  Condition condition{IsTrue};
  ossia::value value;
  QString script;
  bool deckInput{};

  QString deckAddress() const { return QStringLiteral("feedbacks/") + address; }
  StyleOverride style;

  bool needsAddress() const noexcept { return condition != Script; }
  bool needsValue() const noexcept { return condition >= Equal && condition != Script; }
  bool operator==(const Feedback&) const = default;
};

struct Button
{
  enum Mode : uint8_t
  {
    Momentary,
    Toggle
  };

  Style style;
  Mode mode{Momentary};
  //! The key must be held this long (ms) before its actions run.
  int hold{};
  std::vector<Action> press;
  std::vector<Action> release;
  //! Applied while pressed (momentary) or while on (toggle).
  StyleOverride active;
  std::vector<Feedback> feedbacks;

  bool empty() const noexcept { return *this == Button{}; }
  bool operator==(const Button&) const = default;
};

struct Dial
{
  QString address;
  double step{0.01};
  std::vector<Action> press;
  Style style;

  bool empty() const noexcept { return *this == Dial{}; }
  bool operator==(const Dial&) const = default;
};

struct Model;

struct RemoteWidget
{
  enum Type : uint8_t
  {
#define DECK_WIDGET(type, group, id, title, help) type,
#include "RemoteWidgets.inc"
#undef DECK_WIDGET
    Count
  };

  enum Group : uint8_t
  {
    Controls, Mapping, Selection, Transport, Timeline, Tempo, Scenario, Presets,
    Mixer, Recording, View, Editing, Deck, Monitoring, DeviceTree
  };

  Type type{};
  int anchor{}; //!< Top key, or dial index for Encoder.
  int slot{};   //!< Zero-based control within the bank, shared across pages.
  int option{type == Timecode ? 25 : type == Morph || type == Absolute ? 50 : 0};
  bool confirm{type == Delete};
  QString device{};
  int morphSource{};
  int morphDestination{1};

  static constexpr int presetSlots = 16;

  static constexpr int maxSlots = 256;
  Group group() const noexcept;
  QString category() const;
  bool available() const noexcept;
  bool mapped() const noexcept { return group() == Controls; }
  bool hasSlot() const noexcept { return mapped() || type == TreeEntry; }
  int axis() const noexcept
  {
    return type == AxisX ? 0 : type == AxisY ? 1 : type == AxisZ ? 2 : -1;
  }
  bool video() const noexcept { return type == Video || type == VideoStrip; }
  bool dial() const noexcept { return type == Encoder || type == Scrub || type == VideoStrip; }
  bool fits(const Model& model) const noexcept;
  bool pageLink() const noexcept { return type == GoToPage || type == Shift; }
  bool readOnly() const noexcept;
  int height() const noexcept
  {
    return type == Strip ? 3
           : type == Pair || type == Fine || type == Coarse || axis() >= 0
               ? 2 : 1;
  }
  int first(const Model& model) const noexcept;
  QString title() const;
  QString description() const;
  bool operator==(const RemoteWidget&) const = default;
};

struct Page
{
  QString name;
  std::vector<Button> buttons;
  std::vector<Dial> dials;
  std::vector<RemoteWidget> widgets;

  int widgetAt(const Model& model, int face) const noexcept;
  bool canPlace(const Model& model, RemoteWidget widget, int moving = -1) const;
  bool canDrop(const Model& model, RemoteWidget widget, int copying = -1) const;
  bool dropWidget(const Model& model, RemoteWidget widget, int moving, int copying);
  int nextSlot(RemoteWidget::Group group = RemoteWidget::Controls) const noexcept;

  bool operator==(const Page&) const = default;
};

struct Layout
{
  std::vector<Page> pages;
  static constexpr int maxDoubleClickIntervalMs = 5000;
  int doubleClickIntervalMs{125}; //!< Zero follows the system setting.

  //! At least one page, and every page sized for the model.
  void normalize(const Model& model);

  //! The addresses the layout creates in the deck's tree, relative to it.
  std::vector<std::pair<QString, ossia::val_type>> deckAddresses() const;
  bool operator==(const Layout&) const = default;
};

Page remotePage(const Model& model);
std::vector<Page> pagePresets(const Model& model);

QJsonObject pagePresetToJson(const Page& page, const Model& model);
std::optional<Page> pagePresetFromJson(const QJsonObject& obj, const Model& model);

QJsonObject toJson(const Layout& l);
Layout layoutFromJson(const QJsonObject& obj, const Model& model);

//! A path under the deck's root: valid names, separated by slashes.
QString deckPath(const QString& s);

QString valueToString(const ossia::value& v);
ossia::value valueFromString(const QString& s);
}
