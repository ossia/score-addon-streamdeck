#include "Layout.hpp"
#include "Model.hpp"

#include <State/Value.hpp>
#include <State/ValueConversion.hpp>

#include <ossia/network/base/name_validation.hpp>

#include <QJsonArray>
#include <QObject>

#include <algorithm>
#include <bitset>

namespace StreamDeck
{
void StyleOverride::applyTo(Style& s) const
{
  if(background)
    s.background = *background;
  if(textColor)
    s.textColor = *textColor;
  if(text)
    s.text = *text;
  if(image)
    s.image = *image;
}

namespace
{
struct WidgetInfo
{
  RemoteWidget::Group group;
  const char* id;
  const char* title;
  const char* description;
};

constexpr WidgetInfo widgetInfo[]{
#define DECK_WIDGET(type, group, id, title, help) \
    {RemoteWidget::group, id, QT_TR_NOOP(title), QT_TR_NOOP(help)},
#include "RemoteWidgets.inc"
#undef DECK_WIDGET
};
static_assert(std::size(widgetInfo) == RemoteWidget::Count);
}

RemoteWidget::Group RemoteWidget::group() const noexcept
{
  return widgetInfo[type].group;
}

QString RemoteWidget::category() const
{
  static constexpr const char* names[]{
      QT_TR_NOOP("Controls"), QT_TR_NOOP("Mapping"), QT_TR_NOOP("Selection"),
      QT_TR_NOOP("Transport"), QT_TR_NOOP("Timeline"), QT_TR_NOOP("Tempo"),
      QT_TR_NOOP("Scenario"), QT_TR_NOOP("Presets"), QT_TR_NOOP("Mixer"),
      QT_TR_NOOP("Recording"), QT_TR_NOOP("View"), QT_TR_NOOP("Editing"),
      QT_TR_NOOP("Deck"), QT_TR_NOOP("Monitoring"), QT_TR_NOOP("Device tree")};
  static_assert(std::size(names) == DeviceTree + 1);
  return QObject::tr(names[group()]);
}

bool RemoteWidget::available() const noexcept
{
#if !defined(STREAMDECK_RECORDING)
  if(group() == Recording || group() == Tempo)
    return false;
#endif
  return true;
}

bool RemoteWidget::readOnly() const noexcept
{
  return video() || group() == Timeline || group() == Monitoring || type == ProcessName
         || type == LevelMeter || type == Bpm || type == TreePath;
}

QString RemoteWidget::title() const
{
  return QObject::tr(widgetInfo[type].title);
}

QString RemoteWidget::description() const
{
  return QObject::tr(widgetInfo[type].description);
}

bool RemoteWidget::fits(const Model& model) const noexcept
{
  if(video() && (!model.hasDisplay() || (dial() && !model.hasLcd())))
    return false;
  return dial() ? model.encoders > 0 : height() <= model.rows;
}

int RemoteWidget::first(const Model& model) const noexcept
{
  return dial() ? model.keyCount() + anchor : anchor;
}

int Page::widgetAt(const Model& model, int face) const noexcept
{
  for(int i = 0; i < int(widgets.size()); ++i)
  {
    const auto& w = widgets[i];
    const int delta = face - w.first(model);
    if(delta >= 0 && delta < w.height() * model.columns && delta % model.columns == 0)
      return i;
  }
  return -1;
}

bool Page::canDrop(const Model& model, RemoteWidget w, int copying) const
{
  if(!w.fits(model) || w.anchor < 0 || w.slot < 0 || w.slot >= RemoteWidget::maxSlots)
    return false;
  if(w.dial())
  {
    if(w.anchor >= model.encoders || (!w.video() && !dials[w.anchor].empty()))
      return false;
  }
  else if(w.anchor >= (model.rows - w.height() + 1) * model.columns)
    return false;

  for(int row = 0; row < w.height(); ++row)
  {
    const int face = w.first(model) + row * model.columns;
    if(!w.video() && face < model.keyCount() && !buttons[face].empty())
      return false;
    if(copying >= 0 && widgetAt(model, face) == copying)
      return false;
  }
  return true;
}

bool Page::canPlace(const Model& model, RemoteWidget w, int moving) const
{
  if(!canDrop(model, w))
    return false;
  for(int row = 0; row < w.height(); ++row)
  {
    const int i = widgetAt(model, w.first(model) + row * model.columns);
    if(i >= 0 && i != moving)
      return false;
  }
  return true;
}

bool Page::dropWidget(const Model& model, RemoteWidget w, int moving, int copying)
{
  if(!canDrop(model, w, copying))
    return false;
  // Replace whole widgets, including the parts outside the drop rectangle.
  const int first = w.first(model);
  const int target = widgetAt(model, first);
  const bool reuse = moving < 0 && copying < 0 && w.hasSlot() && target >= 0
                     && widgets[target].hasSlot() && widgets[target].group() == w.group();
  if(reuse)
    w.slot = widgets[target].slot;
  if(moving >= 0)
    widgets.erase(widgets.begin() + moving);
  for(int row = 0; row < w.height(); ++row)
    if(const int i = widgetAt(model, first + row * model.columns); i >= 0)
      widgets.erase(widgets.begin() + i);
  if(w.hasSlot() && moving < 0 && !reuse)
    w.slot = nextSlot(w.group());
  if(w.slot >= RemoteWidget::maxSlots)
    return false;
  widgets.push_back(std::move(w));
  return true;
}

int Page::nextSlot(RemoteWidget::Group group) const noexcept
{
  std::bitset<RemoteWidget::maxSlots> used;
  for(const auto& w : widgets)
    if(w.hasSlot() && w.group() == group)
      used.set(w.slot);
  for(int i = 0; i < RemoteWidget::maxSlots; ++i)
    if(!used[i])
      return i;
  return RemoteWidget::maxSlots;
}

Page remotePage(const Model& m)
{
  using W = RemoteWidget;
  Page p;
  p.name = QObject::tr("Remote control");
  p.buttons.resize(m.keyCount());
  p.dials.resize(m.encoders);
  int slot = 0;
  for(int i = 0; i < m.encoders; ++i)
    p.widgets.push_back({W::Encoder, i, slot++});

  // Leave a transport row on larger decks, two columns on two-row decks.
  const auto type = m.rows >= 4 ? W::Strip : m.rows >= 2 ? W::Pair : W::Compact;
  const int columns = !m.hasDisplay() ? 0 : m.rows == 2 ? std::max(1, m.columns - 2) : m.columns;
  for(int i = 0; i < columns; ++i)
    p.widgets.push_back({type, i, slot++});

  constexpr W::Type actions[]{W::PlayPause, W::Stop, W::PreviousBank, W::NextBank,
                              W::Position, W::SelectionLock, W::ProcessName};
  int next = 0;
  for(int i = 0; i < m.keyCount() && next < int(std::size(actions)); ++i)
    if(p.widgetAt(m, i) < 0)
      p.widgets.push_back({actions[next++], i});
  return p;
}

// Video only replaces the face. Keep the key and dial bindings underneath it.
static void fillVideo(Page& page, const Model& model)
{
  if(!model.hasDisplay())
    return;
  const int keys = model.keyCount();
  const int count = keys + (model.hasLcd() ? model.encoders : 0);
  page.widgets.reserve(count);
  for(int i = 0; i < count; ++i)
    if(page.widgetAt(model, i) < 0)
      page.widgets.push_back(i < keys ? RemoteWidget{RemoteWidget::Video, i}
                                     : RemoteWidget{RemoteWidget::VideoStrip, i - keys});
}

std::vector<Page> pagePresets(const Model& m)
{
  using W = RemoteWidget;
  std::vector<Page> pages;
  if(m.hasDisplay() && m.rows >= 2)
    pages.push_back(remotePage(m));

  // Fill whole columns, leaving at least two keys to navigate the bank.
  auto controls = [&](QString name, W::Type type) {
    const int height = W{type}.height();
    if(!m.hasDisplay() || height > m.rows || m.keyCount() < height + 2)
      return;
    Page p{.name = std::move(name)};
    const int count = std::min((m.keyCount() - 2) / height, m.rows / height * m.columns);
    for(int slot = 0; slot < count; ++slot)
    {
      const int anchor = slot / m.columns * height * m.columns + slot % m.columns;
      p.widgets.push_back({type, anchor, slot});
    }
    for(int i = 0; i < m.encoders; ++i)
      p.widgets.push_back({W::Encoder, i, count + i});
    constexpr W::Type navigation[]{W::PreviousBank, W::NextBank, W::SelectionLock,
                                   W::ProcessName};
    int next = 0;
    for(int k = 0; k < m.keyCount() && next < std::ssize(navigation); ++k)
      if(p.widgetAt(m, k) < 0)
        p.widgets.push_back({navigation[next++], k});
    pages.push_back(std::move(p));
  };
  controls(QObject::tr("Controls (1 key)"), W::Compact);
  controls(QObject::tr("Controls (2 keys)"), W::Pair);
  controls(QObject::tr("Controls (3 keys)"), W::Strip);

  if(m.hasDisplay() && m.keyCount() >= 6)
  {
    auto tree = [&](QString name, bool edit) {
      Page p{.name = std::move(name)};
      const int spare = m.keyCount() - (edit ? 5 : 3);
      const bool path = spare >= 3;
      const bool root = spare >= 5;
      const int entries = spare - int(path) - int(root);
      for(int i = 0; i < entries; ++i)
        p.widgets.push_back({W::TreeEntry, i, i});
      int k = entries;
      if(path)
        p.widgets.push_back({W::TreePath, k++});
      if(root)
        p.widgets.push_back({W::TreeRoot, k++});
      const bool parentFirst = edit && k % m.columns == m.columns - 1;
      if(parentFirst)
        p.widgets.push_back({W::TreeUp, k++});
      if(edit)
      {
        p.widgets.push_back({W::TreeDecrease, k++});
        p.widgets.push_back({W::TreeIncrease, k++});
      }
      if(!parentFirst)
        p.widgets.push_back({W::TreeUp, k++});
      p.widgets.push_back({W::TreePrevious, k++});
      p.widgets.push_back({W::TreeNext, k});
      pages.push_back(std::move(p));
    };
    tree(QObject::tr("Browse devices"), false);
    tree(QObject::tr("Device controls"), true);
  }

  // The first actions are the ones to keep on smaller decks.
  // Keep paired actions together, even if only one key remains.
  using Group = std::initializer_list<W>;
  auto actions = [&](QString name, std::initializer_list<Group> groups) {
    Page p{.name = std::move(name)};
    for(auto group : groups)
    {
      const auto& first = *group.begin();
      if(!first.available() || (!m.hasDisplay() && (first.readOnly() || first.type == W::Morph)))
        continue;
      if(first.dial())
      {
        if(m.encoders)
          p.widgets.push_back(first);
        continue;
      }

      // Prefer adjacent keys in a row. On a Mini the last pair can share a column.
      const int n = group.size();
      auto space = [&](int stride) {
        for(int k = 0; k + (n - 1) * stride < m.keyCount(); ++k)
        {
          if(stride == 1 && k % m.columns + n > m.columns)
            continue;
          int i = 0;
          while(i < n && p.widgetAt(m, k + i * stride) < 0)
            ++i;
          if(i == n)
            return k;
        }
        return -1;
      };
      int stride = 1;
      int key = space(stride);
      if(key < 0 && n > 1)
      {
        stride = m.columns;
        key = space(stride);
      }
      if(key < 0)
        continue;
      for(auto w : group)
      {
        w.anchor = key;
        key += stride;
        p.widgets.push_back(std::move(w));
      }
    }
    if(!p.widgets.empty())
      pages.push_back(std::move(p));
  };
  actions(QObject::tr("Transport"), {
      {{W::PlayPause}}, {{W::Stop}}, {{W::Restart}}, {{W::JogBack}, {W::JogForward}},
      {{W::Position}}, {{W::Rewind}, {W::FastForward}}, {{W::Remaining}}, {{W::Progress}},
      {{W::BarsBeats}}, {{W::Timecode}}, {{W::CurrentInterval}}, {{W::Scrub}}});
  actions(QObject::tr("Tempo"), {
      {{W::TapTempo}}, {{W::TempoDown}, {W::TempoUp}}, {{W::Bpm}}, {{W::Metronome}}});
  actions(QObject::tr("Cues and intervals"), {
      {{W::PreviousCue}, {W::TriggerEvent}, {W::NextCue}}, {{W::LaunchInterval}, {W::StopInterval}},
      {{W::ActivateState}}, {{W::CurrentInterval}}, {{W::Position}}, {{W::ParentInterval}}, {{W::Stop}}});
  actions(QObject::tr("Mixer"), {
      {{W::GainDown}, {W::Mute}, {W::GainUp}}, {{W::PanLeft}, {W::PanRight}},
      {{W::LevelMeter}}, {{W::GainReset}}, {{W::ProcessName}},
      {{W::PreviousProcess}, {W::NextProcess}}, {{W::SelectionLock}}});
  actions(QObject::tr("Recording"), {
      {{W::Arm}}, {{W::Record}}, {{W::Capture}}, {{W::PunchIn}, {W::PunchOut}},
      {{W::RecordAutomation}}, {{W::Metronome}}});
  actions(QObject::tr("Process presets"), {
      {{W::PreviousPreset}, {W::NextPreset}}, {{W::SavePreset}, {W::RecallPreset}},
      {{W::SavePreset, 0, 0, 1}, {W::RecallPreset, 0, 0, 1}},
      {{W::ProcessName}}, {{W::Morph}}, {{W::ResetAll}}, {{W::Randomize}},
      {{W::Morph, 0, 0, 25}, {W::Morph, 0, 0, 75}}});
  actions(QObject::tr("Editing"), {
      {{W::Undo}, {W::Redo}}, {{W::Save}}, {{W::Copy}, {W::Paste}}, {{W::Duplicate}}, {{W::Delete}}});
  if(m.keyCount() >= 6 && m.keyCount() < 9)
  {
    actions(QObject::tr("View"), {
        {{W::ZoomOut}, {W::ZoomIn}}, {{W::FitDocument}}, {{W::FocusSelection}}, {{W::SwitchView}}});
    actions(QObject::tr("Pan and zoom"), {
        {{W::ScrollLeft}, {W::ScrollRight}}, {{W::ScrollUp}, {W::ScrollDown}},
        {{W::ZoomOut}, {W::ZoomIn}}});
  }
  else
    actions(QObject::tr("View"), {
        {{W::ZoomOut}, {W::ZoomIn}}, {{W::FitDocument}}, {{W::FocusSelection}}, {{W::SwitchView}},
        {{W::ScrollLeft}, {W::ScrollRight}}, {{W::ScrollUp}, {W::ScrollDown}}});
  actions(QObject::tr("Monitoring"), {
      {{W::Cpu}}, {{W::Dropouts}}, {{W::DeviceStatus}}, {{W::FrameRate}}, {{W::LevelMeter}},
      {{W::CurrentInterval}}, {{W::Position}}, {{W::Progress}}});
  if(m.hasDisplay())
  {
    Page video{.name = QObject::tr("Video")};
    fillVideo(video, m);
    pages.push_back(std::move(video));
  }
  return pages;
}

void Layout::normalize(const Model& model)
{
  const int keys = model.keyCount();
  const int dials = model.encoders;
  if(pages.empty())
    pages.push_back({.name = QStringLiteral("Page 1")});
  for(auto& p : pages)
  {
    if(int(p.buttons.size()) < keys)
      p.buttons.resize(keys);
    if(int(p.dials.size()) < dials)
      p.dials.resize(dials);
    // First valid placement wins. Never hide an existing button or dial.
    if(!p.widgets.empty())
    {
      auto widgets = std::move(p.widgets);
      p.widgets.clear();
      p.widgets.reserve(widgets.size());
      for(auto& w : widgets)
      {
        if(w.pageLink())
          w.option = std::clamp(w.option, 0, int(pages.size()) - 1);
        if(p.canPlace(model, w))
          p.widgets.push_back(std::move(w));
      }
    }
  }
}

std::vector<std::pair<QString, ossia::val_type>> Layout::deckAddresses() const
{
  std::vector<std::pair<QString, ossia::val_type>> res;
  auto add = [&](const QString& path, ossia::val_type t) {
    if(path.endsWith(QChar{'/'}))
      return;
    for(auto& [p, type] : res)
      if(p == path)
      {
        if(t == ossia::val_type::BOOL || type == ossia::val_type::IMPULSE)
          type = t;
        return;
      }
    res.emplace_back(path, t);
  };
  auto actions = [&](const std::vector<Action>& list) {
    for(const auto& a : list)
      if(a.type == Action::Trigger && !a.address.isEmpty())
        add(a.deckAddress(), a.toggle ? ossia::val_type::BOOL : ossia::val_type::IMPULSE);
  };
  for(const auto& p : pages)
  {
    for(const auto& b : p.buttons)
    {
      actions(b.press);
      actions(b.release);
      for(const auto& f : b.feedbacks)
        if(f.deckInput && f.needsAddress() && !f.address.isEmpty())
          add(f.deckAddress(),
              f.needsValue() ? ossia::val_type::FLOAT : ossia::val_type::BOOL);
    }
    for(const auto& d : p.dials)
      actions(d.press);
  }
  return res;
}

QString deckPath(const QString& s)
{
  QStringList parts;
  for(const auto& part : s.split(QChar{'/'}, Qt::SkipEmptyParts))
  {
    auto name = ossia::net::sanitize_name(part.trimmed().toStdString());
    if(!name.empty())
      parts.push_back(QString::fromStdString(name));
  }
  return parts.join(QChar{'/'});
}

QString valueToString(const ossia::value& v)
{
  if(!v.valid())
    return {};
  return State::convert::toPrettyString(v);
}

ossia::value valueFromString(const QString& s)
{
  const auto str = s.trimmed();
  if(str.isEmpty())
    return {};
  if(auto v = State::parseValue(str.toStdString()))
    return *v;
  return str.toStdString();
}

namespace
{
QString colorToString(const QColor& c)
{
  return c.name(QColor::HexArgb);
}

QColor colorFromJson(const QJsonValue& v, QColor def)
{
  if(!v.isString())
    return def;
  QColor c = QColor::fromString(v.toString());
  return c.isValid() ? c : def;
}

const char* alignName(Align a)
{
  switch(a)
  {
    case Align::Top:
      return "top";
    case Align::Bottom:
      return "bottom";
    default:
      return "center";
  }
}

Align alignFromString(const QString& s)
{
  if(s == "top")
    return Align::Top;
  if(s == "bottom")
    return Align::Bottom;
  return Align::Center;
}

QJsonObject toJson(const Style& s)
{
  const Style def;
  QJsonObject o;
  if(s.background != def.background)
    o["background"] = colorToString(s.background);
  if(s.textColor != def.textColor)
    o["textColor"] = colorToString(s.textColor);
  if(!s.text.isEmpty())
    o["text"] = s.text;
  if(!s.image.isEmpty())
    o["image"] = s.image;
  if(s.textSize != 0)
    o["textSize"] = s.textSize;
  if(s.align != Align::Center)
    o["align"] = alignName(s.align);
  return o;
}

Style styleFromJson(const QJsonObject& o)
{
  Style s;
  s.background = colorFromJson(o["background"], s.background);
  s.textColor = colorFromJson(o["textColor"], s.textColor);
  s.text = o["text"].toString();
  s.image = o["image"].toString();
  s.textSize = o["textSize"].toInt();
  s.align = alignFromString(o["align"].toString());
  return s;
}

QJsonObject toJson(const StyleOverride& s)
{
  QJsonObject o;
  if(s.background)
    o["background"] = colorToString(*s.background);
  if(s.textColor)
    o["textColor"] = colorToString(*s.textColor);
  if(s.text)
    o["text"] = *s.text;
  if(s.image)
    o["image"] = *s.image;
  return o;
}

StyleOverride overrideFromJson(const QJsonObject& o)
{
  StyleOverride s;
  if(o.contains("background"))
    s.background = colorFromJson(o["background"], Qt::black);
  if(o.contains("textColor"))
    s.textColor = colorFromJson(o["textColor"], Qt::white);
  if(o.contains("text"))
    s.text = o["text"].toString();
  if(o.contains("image"))
    s.image = o["image"].toString();
  return s;
}

constexpr const char* action_names[]
    = {"send", "toggle", "step", "page", "next_page", "previous_page", "script", "trigger"};
constexpr const char* condition_names[]
    = {"true", "false", "equal", "not_equal", "greater", "less", "script"};

template <std::size_t N>
int indexOf(const char* const (&names)[N], const QString& s)
{
  for(std::size_t i = 0; i < N; i++)
    if(s == QLatin1String(names[i]))
      return int(i);
  return 0;
}

QJsonArray toJson(const std::vector<Action>& actions)
{
  QJsonArray arr;
  for(const auto& a : actions)
  {
    QJsonObject o;
    o["type"] = action_names[a.type];
    if(a.needsAddress())
      o["address"] = a.address;
    if(a.type == Action::Send && a.value.valid())
      o["value"] = valueToString(a.value);
    if(a.type == Action::Step)
      o["step"] = a.step;
    if(a.type == Action::GotoPage)
      o["page"] = a.page;
    if(a.type == Action::Script)
      o["script"] = a.script;
    if(a.type == Action::Trigger)
    {
      o["address"] = a.address;
      if(a.toggle)
        o["toggle"] = true;
    }
    if(a.delay > 0)
      o["delay"] = a.delay;
    arr.append(o);
  }
  return arr;
}

std::vector<Action> actionsFromJson(const QJsonArray& arr)
{
  std::vector<Action> res;
  for(const auto& v : arr)
  {
    const auto o = v.toObject();
    Action a;
    a.type = Action::Type(indexOf(action_names, o["type"].toString()));
    a.address = o["address"].toString();
    a.value = valueFromString(o["value"].toString());
    a.step = o["step"].toDouble(1.);
    a.page = o["page"].toInt();
    a.script = o["script"].toString();
    a.toggle = o["toggle"].toBool();
    a.delay = o["delay"].toInt();
    res.push_back(std::move(a));
  }
  return res;
}

QJsonObject toJson(const Button& b)
{
  QJsonObject o;
  if(auto s = toJson(b.style); !s.isEmpty())
    o["style"] = s;
  if(b.mode == Button::Toggle)
    o["mode"] = "toggle";
  if(b.hold > 0)
    o["hold"] = b.hold;
  if(!b.press.empty())
    o["press"] = toJson(b.press);
  if(!b.release.empty())
    o["release"] = toJson(b.release);
  if(!b.active.empty())
    o["active"] = toJson(b.active);
  if(!b.feedbacks.empty())
  {
    QJsonArray arr;
    for(const auto& f : b.feedbacks)
    {
      QJsonObject fo;
      if(f.needsAddress())
        fo["address"] = f.address;
      if(f.deckInput)
        fo["input"] = true;
      else
        fo["script"] = f.script;
      fo["condition"] = condition_names[f.condition];
      if(f.needsValue())
        fo["value"] = valueToString(f.value);
      fo["style"] = toJson(f.style);
      arr.append(fo);
    }
    o["feedbacks"] = arr;
  }
  return o;
}

Button buttonFromJson(const QJsonObject& o)
{
  Button b;
  b.style = styleFromJson(o["style"].toObject());
  b.mode = o["mode"].toString() == "toggle" ? Button::Toggle : Button::Momentary;
  b.hold = o["hold"].toInt();
  b.press = actionsFromJson(o["press"].toArray());
  b.release = actionsFromJson(o["release"].toArray());
  b.active = overrideFromJson(o["active"].toObject());
  for(const auto& v : o["feedbacks"].toArray())
  {
    const auto fo = v.toObject();
    Feedback f;
    f.address = fo["address"].toString();
    f.condition = Feedback::Condition(indexOf(condition_names, fo["condition"].toString()));
    f.value = valueFromString(fo["value"].toString());
    f.script = fo["script"].toString();
    f.deckInput = fo["input"].toBool();
    f.style = overrideFromJson(fo["style"].toObject());
    b.feedbacks.push_back(std::move(f));
  }
  return b;
}

QJsonObject toJson(const Dial& d)
{
  QJsonObject o;
  if(!d.address.isEmpty())
    o["address"] = d.address;
  o["step"] = d.step;
  if(!d.press.empty())
    o["press"] = toJson(d.press);
  if(auto s = toJson(d.style); !s.isEmpty())
    o["style"] = s;
  return o;
}

Dial dialFromJson(const QJsonObject& o)
{
  Dial d;
  d.address = o["address"].toString();
  d.step = o["step"].toDouble(0.01);
  d.press = actionsFromJson(o["press"].toArray());
  d.style = styleFromJson(o["style"].toObject());
  return d;
}

QJsonObject pageToJson(const Page& p)
{
  QJsonObject po;
  po["name"] = p.name;

  QJsonObject buttons;
  for(std::size_t i = 0; i < p.buttons.size(); i++)
    if(!p.buttons[i].empty())
      buttons[QString::number(i + 1)] = toJson(p.buttons[i]);
  if(!buttons.isEmpty())
    po["buttons"] = buttons;

  QJsonObject dials;
  for(std::size_t i = 0; i < p.dials.size(); i++)
    if(!p.dials[i].empty())
      dials[QString::number(i + 1)] = toJson(p.dials[i]);
  if(!dials.isEmpty())
    po["dials"] = dials;

  if(!p.widgets.empty())
  {
    QJsonArray widgets;
    for(const auto& w : p.widgets)
    {
      QJsonObject item;
      item["type"] = widgetInfo[w.type].id;
      item["anchor"] = w.anchor + 1;
      if(w.hasSlot())
        item["slot"] = w.slot + 1;
      if(w.type == RemoteWidget::Morph)
      {
        item["source"] = w.morphSource + 1;
        item["destination"] = w.morphDestination + 1;
      }
      const RemoteWidget defaults{w.type};
      if(w.option != defaults.option)
        item["option"] = w.option;
      if(w.confirm != defaults.confirm)
        item["confirm"] = w.confirm;
      if(!w.device.isEmpty())
        item["device"] = w.device;
      widgets.push_back(item);
    }
    po["widgets"] = widgets;
  }
  return po;
}

Page pageFromJson(const QJsonObject& po)
{
  Page p;
  p.name = po["name"].toString();

  const auto buttons = po["buttons"].toObject();
  for(auto it = buttons.begin(); it != buttons.end(); ++it)
  {
    const int index = it.key().toInt();
    if(index < 1 || index > 256)
      continue;
    const int idx = index - 1;
    if(int(p.buttons.size()) <= idx)
      p.buttons.resize(idx + 1);
    p.buttons[idx] = buttonFromJson(it.value().toObject());
  }

  const auto dials = po["dials"].toObject();
  for(auto it = dials.begin(); it != dials.end(); ++it)
  {
    const int index = it.key().toInt();
    if(index < 1 || index > 16)
      continue;
    const int idx = index - 1;
    if(int(p.dials.size()) <= idx)
      p.dials.resize(idx + 1);
    p.dials[idx] = dialFromJson(it.value().toObject());
  }

  for(const auto& entry : po["widgets"].toArray())
  {
    const auto item = entry.toObject();
    const auto type = item["type"].toString();
    const int anchor = item["anchor"].toInt();
    const int slot = item["slot"].toInt(1);
    if(anchor < 1 || anchor > 256 || slot < 1 || slot > RemoteWidget::maxSlots)
      continue;
    for(int i = 0; i < RemoteWidget::Count; ++i)
      if(type == QLatin1String(widgetInfo[i].id))
      {
        RemoteWidget w{RemoteWidget::Type(i), anchor - 1, slot - 1};
        const int option = item["option"].toInt(w.option);
        if(w.pageLink())
          w.option = option;
        else if(w.type == RemoteWidget::Timecode)
          w.option = std::clamp(option, 1, 120);
        else if(w.type == RemoteWidget::Absolute || w.type == RemoteWidget::Morph)
        {
          w.option = std::clamp(option, 0, 100);
          if(w.type == RemoteWidget::Morph)
          {
            w.morphSource = std::clamp(item["source"].toInt(1), 1, w.presetSlots) - 1;
            w.morphDestination = std::clamp(item["destination"].toInt(2), 1, w.presetSlots) - 1;
          }
        }
        else if(w.type == RemoteWidget::SavePreset || w.type == RemoteWidget::RecallPreset)
          w.option = std::clamp(option, 0, w.presetSlots - 1);
        if(!w.readOnly() && !w.dial() && !w.mapped() && w.type != RemoteWidget::Shift)
          w.confirm = item["confirm"].toBool(w.confirm);
        if(w.type == RemoteWidget::FrameRate || w.type == RemoteWidget::DeviceStatus)
          w.device = item["device"].toString();
        p.widgets.push_back(std::move(w));
        break;
      }
  }
  return p;
}
}

QJsonObject toJson(const Layout& l)
{
  QJsonArray pages;
  for(const auto& p : l.pages)
    pages.append(pageToJson(p));
  QJsonObject o;
  o["pages"] = pages;
  o["doubleClickIntervalMs"] = l.doubleClickIntervalMs;
  return o;
}

Layout layoutFromJson(const QJsonObject& obj, const Model& model)
{
  Layout l;
  l.doubleClickIntervalMs = std::clamp(
      obj["doubleClickIntervalMs"].toInt(l.doubleClickIntervalMs), 0,
      Layout::maxDoubleClickIntervalMs);
  for(const auto& v : obj["pages"].toArray())
  {
    const auto json = v.toObject();
    auto& page = l.pages.emplace_back(pageFromJson(json));
    if(json["texture"].toBool())
      fillVideo(page, model);
  }
  return l;
}

QJsonObject pagePresetToJson(const Page& page, const Model& model)
{
  return {{"version", 1}, {"columns", model.columns}, {"page", pageToJson(page)}};
}

std::optional<Page> pagePresetFromJson(const QJsonObject& obj, const Model& model)
{
  const int columns = obj["columns"].toInt();
  const auto json = obj["page"].toObject();
  if(obj["version"].toInt() != 1 || columns <= 0 || !json["name"].isString())
    return {};

  // Unlike opening a document, inserting a preset must not silently drop keys.
  auto page = pageFromJson(json);
  if(std::ssize(page.dials) > model.encoders
     || std::ssize(page.widgets) != json["widgets"].toArray().size()
     || (json.contains("widgets") && !json["widgets"].isArray()))
    return {};

  auto validFaces = [](const QJsonValue& value, int count) {
    if(value.isUndefined())
      return true;
    if(!value.isObject())
      return false;
    const auto faces = value.toObject();
    for(auto it = faces.begin(); it != faces.end(); ++it)
    {
      const int index = it.key().toInt();
      if(index < 1 || index > count || !it.value().isObject())
        return false;
    }
    return true;
  };
  if(!validFaces(json["buttons"], page.buttons.size())
     || !validFaces(json["dials"], page.dials.size()))
    return {};

  auto key = [&](int i) {
    const int row = i / columns, col = i % columns;
    return row < model.rows && col < model.columns ? row * model.columns + col : -1;
  };
  if(columns != model.columns)
  {
    auto buttons = std::move(page.buttons);
    page.buttons.resize(model.keyCount());
    for(int i = 0; i < std::ssize(buttons); ++i)
    {
      if(buttons[i].empty())
        continue;
      const int dst = key(i);
      if(dst < 0)
        return {};
      page.buttons[dst] = std::move(buttons[i]);
    }
  }
  else if(std::ssize(page.buttons) > model.keyCount())
    return {};
  else
    page.buttons.resize(model.keyCount());

  page.dials.resize(model.encoders);
  auto widgets = std::move(page.widgets);
  page.widgets.clear();
  page.widgets.reserve(widgets.size());
  for(auto& w : widgets)
  {
    if(!w.dial())
      w.anchor = key(w.anchor);
    if(!w.available() || !page.canPlace(model, w))
      return {};
    page.widgets.push_back(std::move(w));
  }
  if(json["texture"].toBool())
    fillVideo(page, model);
  return page;
}
}
