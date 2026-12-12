#include <StreamDeck/Engine.hpp>
#include <StreamDeck/Render.hpp>
#include <StreamDeck/SpecificSettings.hpp>

#include <score/serialization/DataStreamVisitor.hpp>
#include <score/serialization/JSONVisitor.hpp>
#include <score/serialization/VisitorCommon.hpp>
#include <score/selection/FocusManager.hpp>

#include <QJsonArray>
#include <QJsonDocument>
#include <QThread>

#include <Explorer/DocumentPlugin/DeviceDocumentPlugin.hpp>
#include <ossia/network/base/device.hpp>
#include <ossia/network/base/node.hpp>
#include <ossia/network/base/parameter.hpp>
#include <algorithm>
#include <bitset>

#include <JS/JSProcessModel.hpp>
#include <JS/Qml/EditContext.hpp>
#include <Scenario/Document/TimeSync/TimeSyncModel.hpp>
#include <Process/Dataflow/WidgetInlets.hpp>
#include <Process/LiveTake.hpp>
#include <Engine/ApplicationPlugin.hpp>
#include <Execution/ExecutionController.hpp>
#include <Scenario/Document/Interval/IntervalModel.hpp>

#include <score_test/App.hpp>
#include <score_test/Events.hpp>
#include <score_test/Process.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

using W = StreamDeck::RemoteWidget;

TEST_CASE("Remote widgets occupy whole columns without replacing regular keys")
{
  const auto& m = *StreamDeck::findModel(StreamDeck::elgato_vendor_id, 0x0080);
  StreamDeck::Layout l;
  l.normalize(m);
  auto& p = l.pages.front();
  p.buttons[6].style.text = "Keep";
  CHECK_FALSE(p.canPlace(m, {W::Pair, 1}));
  CHECK_FALSE(p.canPlace(m, {W::Strip, 5}));
  CHECK_FALSE(p.canPlace(m, {W::Encoder, 0}));
  REQUIRE(p.canPlace(m, {W::Strip, 0}));
  p.widgets.push_back({W::Strip, 0, 2});
  CHECK(p.widgetAt(m, 10) == 0);
  CHECK_FALSE(p.canPlace(m, {W::Compact, 5}));
  CHECK(p.canPlace(m, {W::Pair, 5}, 0));
  p.widgets.push_back({W::NextBank, 4});
  auto loaded = StreamDeck::layoutFromJson(StreamDeck::toJson(l), m);
  loaded.normalize(m);
  CHECK(loaded == l);
  CHECK(loaded.pages[0].nextSlot() == 0);

  REQUIRE(p.dropWidget(m, {W::Pair, 0}, -1, -1));
  CHECK(p.widgetAt(m, 10) < 0);
  CHECK(p.widgets[p.widgetAt(m, 0)].slot == 2);
  CHECK_FALSE(p.dropWidget(m, {W::Pair, 5}, -1, p.widgetAt(m, 0)));
  CHECK_FALSE(p.dropWidget(m, {W::Pair, 1}, -1, -1));
  CHECK(p.buttons[6].style.text == "Keep");
  REQUIRE(p.dropWidget(m, {W::Stop, 5}, -1, -1));
  CHECK(p.widgetAt(m, 0) < 0);
  CHECK(p.widgets[p.widgetAt(m, 5)].type == W::Stop);
}

TEST_CASE("Built-in pages keep related actions together on small, wide and dial decks")
{
  auto check = [](const StreamDeck::Model& model) {
    CAPTURE(model.name, model.columns, model.rows, model.encoders);
    StreamDeck::Layout presets{StreamDeck::pagePresets(model)};
    bool transport{}, tree{}, strip{}, video{};
    for(auto& page : presets.pages)
    {
      CAPTURE(page.name);
      REQUIRE_FALSE(page.widgets.empty());
      page.buttons.resize(model.keyCount());
      page.dials.resize(model.encoders);
      std::bitset<W::Count> types;
      std::bitset<W::maxSlots> assigned;
      for(const auto& w : page.widgets)
      {
        types.set(w.type);
        REQUIRE(w.available());
        if(!model.hasDisplay())
          CHECK_FALSE(w.readOnly());
        if(w.hasSlot())
        {
          REQUIRE_FALSE(assigned.test(w.slot));
          assigned.set(w.slot);
        }
      }
      if(types[W::PlayPause])
      {
        transport = true;
        CHECK_FALSE(types[W::Play]);
        CHECK_FALSE(types[W::Pause]);
        CHECK(types[W::Stop]);
      }
      if(types[W::TreeEntry])
      {
        tree = true;
        CHECK(types[W::TreeUp]);
        CHECK(types[W::TreePrevious]);
        CHECK(types[W::TreeNext]);
      }
      else if(assigned.any())
      {
        CHECK(types[W::PreviousBank]);
        CHECK(types[W::NextBank]);
      }
      strip |= types[W::Strip];
      if(types[W::Video])
      {
        video = true;
        CHECK(types[W::VideoStrip] == (model.hasLcd() && model.encoders > 0));
        for(int i = 0; i < StreamDeck::faceCount(model); ++i)
        {
          const int index = page.widgetAt(model, i);
          REQUIRE(index >= 0);
          CHECK(page.widgets[index].video());
        }
      }
      auto adjacent = [&](W::Type a, W::Type b) {
        CAPTURE(a, b);
        REQUIRE(types[a] == types[b]);
        if(!types[a])
          return;
        const int i = std::ranges::find(page.widgets, a, &W::type)->anchor;
        const int j = std::ranges::find(page.widgets, b, &W::type)->anchor;
        const bool horizontal = i / model.columns == j / model.columns && j == i + 1;
        CHECK((horizontal || j == i + model.columns));
      };
      adjacent(W::TreeDecrease, W::TreeIncrease);
      adjacent(W::TreePrevious, W::TreeNext);
      adjacent(W::JogBack, W::JogForward);
      adjacent(W::Rewind, W::FastForward);
      adjacent(W::ScrollLeft, W::ScrollRight);
      adjacent(W::ScrollUp, W::ScrollDown);
      adjacent(W::PunchIn, W::PunchOut);
      adjacent(W::PreviousBank, W::NextBank);
      CHECK(StreamDeck::pagePresetFromJson(StreamDeck::pagePresetToJson(page, model), model) == page);
    }
    CHECK(transport);
    CHECK(video == model.hasDisplay());
    CHECK(tree == (model.hasDisplay() && model.keyCount() >= 6));
    CHECK(strip == (model.hasDisplay() && model.rows >= 3));
    auto saved = StreamDeck::layoutFromJson(StreamDeck::toJson(presets), model);
    saved.normalize(model);
    CHECK(saved == presets);
  };
  for(const auto& model : StreamDeck::models())
    check(model);
  for(int rows : {2, 3, 4, 6})
    check({.name = "Wide", .columns = 20, .rows = rows, .keyWidth = 72, .keyHeight = 72});
}

TEST_CASE("A user page preset preserves its controls and positions, or refuses to insert")
{
  using namespace StreamDeck;
  const auto& plus = *findModel(elgato_vendor_id, 0x0084);
  const auto& mk2 = *findModel(elgato_vendor_id, 0x0080);
  Layout layout;
  layout.normalize(plus);
  auto& page = layout.pages.front();
  page.name = "Live";
  page.buttons[5].style.text = "Cue";
  page.buttons[5].press = {{.type = Action::Trigger, .address = "cue"}};
  page.widgets = {{W::Pair, 0, 4}, {W::Video, 5}, {W::Encoder, 1, 7}};
  page.dials[0].address = "synth:/gain";
  const auto json = QJsonDocument::fromJson(
      QJsonDocument{pagePresetToJson(page, plus)}.toJson()).object();
  CHECK(pagePresetFromJson(json, plus) == page);
  CHECK_FALSE(pagePresetFromJson(json, mk2));

  page.dials[0] = {};
  page.widgets.pop_back();
  auto adapted = pagePresetFromJson(pagePresetToJson(page, plus), mk2);
  REQUIRE(adapted);
  CHECK(adapted->buttons[6] == page.buttons[5]);
  CHECK(adapted->widgetAt(mk2, 6) == 1);
  CHECK(adapted->widgetAt(mk2, 5) == 0);
  page.buttons[4].style.text = "Conflict";
  CHECK_FALSE(pagePresetFromJson(pagePresetToJson(page, plus), plus));

  auto invalid = json;
  invalid["version"] = 2;
  CHECK_FALSE(pagePresetFromJson(invalid, plus));
  invalid = json;
  invalid["page"] = QJsonObject{{"name", "Bad"}, {"buttons", "not an object"}};
  CHECK_FALSE(pagePresetFromJson(invalid, plus));
}

TEST_CASE("Widget settings survive layout edits and invalid options stay in range")
{
  const auto& m = *StreamDeck::findModel(StreamDeck::elgato_vendor_id, 0x0084);
  StreamDeck::Layout l;
  l.pages.resize(3);
  l.doubleClickIntervalMs = 625;
  l.pages[0].widgets = {
      {W::Absolute, 0, 3, 75}, {W::Shift, 1, 0, 2}, {W::Delete, 2, 0, 0, false},
      {W::FrameRate, 3, 0, 0, false, QStringLiteral("Screen")},
      {W::Scrub, 0}, {W::SavePreset, 4, 0, 15},
      {.type = W::Morph, .anchor = 5, .option = 33, .morphSource = 15, .morphDestination = 5},
      {W::Timecode, 6, 0, 30}, {W::ResetAll, 7, 0, 0, true}};
  l.normalize(m);
  REQUIRE(l.pages[0].widgetAt(m, m.keyCount()) >= 0);
  CHECK_FALSE(l.pages[0].canPlace(m, {W::Encoder, 0}));
  auto saved = StreamDeck::layoutFromJson(StreamDeck::toJson(l), m);
  saved.normalize(m);
  CHECK(saved == l);
  saved.pages.resize(1);
  saved.normalize(m);
  CHECK(saved.pages[0].widgets[1].option == 0);
}

TEST_CASE("Video tiles leave key and dial actions intact, including on old video pages")
{
  score::test::run_in_gui_app([](const score::GUIApplicationContext& ctx) {
    using namespace StreamDeck;
    auto doc = score::test::new_document(ctx);
    const auto& m = *findModel(elgato_vendor_id, 0x0084);
    Layout l;
    l.pages.resize(2);
    l.normalize(m);
    auto& p = l.pages[0];
    p.buttons[0].press = {{.type = Action::NextPage}};
    p.dials[0].press = {{.type = Action::NextPage}};
    REQUIRE(p.dropWidget(m, {W::Video, 0}, -1, -1));
    REQUIRE(p.dropWidget(m, {W::VideoStrip, 0}, -1, -1));
    StreamDeck::Engine engine{doc->context(), m};
    engine.setLayout(l);
    CHECK(engine.isTexture(0));
    CHECK_FALSE(engine.isTexture(1));
    CHECK(engine.isTexture(m.keyCount()));
    engine.press(0, true);
    engine.press(0, false);
    CHECK(engine.page() == 1);
    CHECK_FALSE(engine.isTexture(0));
    engine.setPage(0);
    engine.pressDial(0, true);
    CHECK(engine.page() == 1);

    p.widgets = {{W::Pair, 1}};
    auto preset = pagePresetToJson(p, m);
    auto old = preset["page"].toObject();
    old["texture"] = true;
    preset["page"] = old;
    const auto migrated = pagePresetFromJson(preset, m);
    REQUIRE(migrated);
    auto loaded = layoutFromJson({{"pages", QJsonArray{old}}}, m);
    loaded.normalize(m);
    REQUIRE(loaded.pages.at(0) == *migrated);
    CHECK_FALSE(pagePresetToJson(*migrated, m)["page"].toObject().contains("texture"));
    engine.setLayout(loaded);
    for(int i = 0; i < faceCount(m); ++i)
      CHECK(engine.isTexture(i) == (i != 1 && i != 1 + m.columns));
    REQUIRE(loaded.pages[0].dropWidget(m, {W::Stop, 2}, -1, -1));
    engine.setLayout(loaded);
    CHECK_FALSE(engine.isTexture(2));
    CHECK(engine.isTexture(3));
  });
}

TEST_CASE("Old remote mode becomes a page without breaking saved page navigation")
{
  score::test::run_in_app([](const score::GUIApplicationContext&) {
    auto settings = fromJson<StreamDeck::SpecificSettings>(QByteArray{R"_({
      "Path":"","Serial":"","ProductId":128,"Mode":1,
      "Layout":"{\"pages\":[{\"name\":\"Show\",\"buttons\":{\"1\":{\"press\":[{\"type\":\"page\",\"page\":0}]}}}]}"
    })_"});
    REQUIRE(settings.layout.pages.size() == 2);
    REQUIRE_FALSE(settings.layout.pages[0].widgets.empty());
    CHECK(settings.layout.pages[0].widgets[0].type == W::Pair);
    const auto& saved = settings.layout.pages[1];
    CHECK(saved.name == "Show");
    REQUIRE_FALSE(saved.buttons.empty());
    REQUIRE_FALSE(saved.buttons[0].press.empty());
    CHECK(saved.buttons[0].press[0].page == 1);
    CHECK(settings.layout.doubleClickIntervalMs == 125);
    settings.layout.doubleClickIntervalMs = 0;
    // The protocol writes members into the enclosing device object.
    JSONReader writer;
    writer.stream.StartObject();
    writer.read(settings);
    writer.stream.EndObject();
    const auto json = writer.toByteArray();
    CHECK_FALSE(QJsonDocument::fromJson(json).object().contains("Mode"));
    const auto expected = StreamDeck::toJson(settings.layout);
    CHECK(StreamDeck::toJson(fromJson<StreamDeck::SpecificSettings>(json).layout) == expected);
    auto bytes = DataStreamReader::marshall(settings);
    auto decoded = DataStreamWriter::unmarshall<StreamDeck::SpecificSettings>(bytes);
    CHECK(StreamDeck::toJson(decoded.layout) == expected);
  });
}

namespace
{
// Native score controls that cannot all be declared by a JS process.
struct ControlProcess final : Process::ProcessModel
{
  explicit ControlProcess(QObject* parent)
      : ProcessModel{TimeVal::fromMsecs(1000), Id<Process::ProcessModel>{999},
                     "Controls", parent}
  {
    m_inlets = {&voices, &wave, &time, &grid, &position};
  }

  Process::IntSpinBox voices{0, 16, 0, "Voices", Id<Process::Port>{0}, this};
  Process::ComboBox wave{
      {{"Sine", 9}, {"Pulse", 1}, {"Saw", 25}}, 9, "Wave", Id<Process::Port>{1}, this};
  Process::TimeChooser time{0.f, 8.f, 1.f, "Time", Id<Process::Port>{2}, this};
  Process::GridChooser grid{
      {1.f, 2.f}, 31, 16, 8., "loop", "Grid", Id<Process::Port>{3}, this};
  Process::XYZSlider position{
      {0.f, 0.f, -5.f}, {1.f, 1.f, 5.f}, {.5f, .25f, 0.f}, "Position",
      Id<Process::Port>{4}, this};

  UuidKey<Process::ProcessModel> concreteKey() const noexcept override
  {
    return UuidKey<Process::ProcessModel>{"8ae38fdb-e560-43ed-b3c2-56070096c129"};
  }
  void serialize_impl(const VisitorVariant&) const override { }
  QString prettyShortName() const noexcept override { return "Controls"; }
  QString category() const noexcept override { return "Test"; }
  QStringList tags() const noexcept override { return {}; }
  Process::ProcessFlags flags() const noexcept override
  {
    return Process::ProcessFlags::SupportsAll;
  }
};
}

TEST_CASE("Device navigation selects without writing and forgets removed parameters")
{
  score::test::run_in_gui_app([](const score::GUIApplicationContext& ctx) {
    auto doc = score::test::new_document(ctx);
    auto& plug = doc->context().plugin<Explorer::DeviceDocumentPlugin>();
    auto& tree = plug.explorer();
    auto local = plug.list().localDevice();
    REQUIRE(local);
    auto folder = local->getDevice()->get_root_node().create_child("deckTest");
    auto gain = folder->create_child("gain")->create_parameter(ossia::val_type::INT);
    auto flag = folder->create_child("flag")->create_parameter(ossia::val_type::BOOL);
    gain->set_value(7);
    flag->set_value(false);
    folder->create_child("level")->create_parameter(ossia::val_type::FLOAT);
    Device::Node dev{local->settings(), nullptr};
    dev.push_back(Device::ToDeviceExplorer(*folder));
    if(!tree.replaceDevice(std::move(dev)))
      tree.addDevice(std::move(dev));
    auto root = Device::try_getNodeFromAddress(
        tree.rootNode(), State::Address{local->name(), {}});
    REQUIRE(root);

    StreamDeck::Engine deck{
        doc->context(), *StreamDeck::findModel(StreamDeck::elgato_vendor_id, 0x0080)};
    StreamDeck::Page page;
    page.widgets = {{W::TreeEntry, 0}, {W::TreeNext, 1}, {W::TreePrevious, 2},
                    {W::TreeIncrease, 3}, {W::TreeDecrease, 4}, {W::TreeUp, 5},
                    {W::TreePath, 6}, {W::TreeRoot, 7}};
    deck.setLayout({{page}});
    auto tap = [&](int k) {
      deck.press(k, true);
      deck.press(k, false);
    };
    for(int i = 0; i < tree.rootNode().indexOfChild(root); ++i)
      tap(1);
    tap(0);
    tap(0);
    REQUIRE(deck.face(0).text.contains("gain"));
    deck.press(1, true);
    CHECK(deck.face(0).text.contains("flag"));
    REQUIRE(score::test::wait_until([&] { return deck.face(0).text.contains("level"); }, 1200));
    deck.press(1, false);
    deck.press(2, true);
    REQUIRE(score::test::wait_until([&] { return deck.face(0).text.contains("gain"); }, 1200));
    deck.press(2, false);
    gain->set_value(12);
    tap(0);
    CHECK(deck.face(0).text.contains("12"));
    CHECK(gain->value() == ossia::value{12});
    tap(3);
    CHECK(gain->value() == ossia::value{13});
    tap(4);
    CHECK(gain->value() == ossia::value{12});

    auto value = [&] { return gain->value().get<int>(); };
    for(int direction : {1, -1})
    {
      const int key = direction > 0 ? 3 : 4;
      const int start = value();
      deck.press(key, true);
      CHECK(value() == start + direction);
      REQUIRE(score::test::wait_until(
          [&] { return (value() - start) * direction >= 3; }, 1500));
      deck.press(key, false);
      const int end = value();
      score::test::run_events_for(180);
      CHECK(value() == end);
    }

    deck.press(3, true);
    const int beforeNavigation = value();
    tap(1);
    tap(0);
    score::test::run_events_for(420);
    CHECK(value() == beforeNavigation);
    CHECK(flag->value() == ossia::value{false});
    deck.press(3, false);
    tap(2);
    tap(1);
    tap(3);
    CHECK(flag->value() == ossia::value{false});
    tap(0);
    CHECK(flag->value() == ossia::value{false});
    deck.press(3, true);
    CHECK(flag->value() == ossia::value{true});
    CHECK_FALSE(score::test::wait_until([&] { return !flag->value().get<bool>(); }, 450));
    deck.press(3, false);
    tap(2);
    tap(0);
    tree.removeNode(root->childAt(0).begin());
    tap(3);
    CHECK(flag->value() == ossia::value{true});
    tap(5);
    CHECK(deck.face(0).text.contains("deckTest"));
    tap(7);
    CHECK(deck.face(6).text.contains("Devices"));
  });
}

TEST_CASE("Held control keys repeat steps until release or remapping")
{
  score::test::run_in_gui_app([](const score::GUIApplicationContext& ctx) {
    auto doc = score::test::new_document(ctx);
    ControlProcess proc{&score::test::base_interval(*doc)};
    doc->context().selectionStack.pushNewSelection({&proc.voices});
    StreamDeck::Engine deck{
        doc->context(), *StreamDeck::findModel(StreamDeck::elgato_vendor_id, 0x0080)};
    StreamDeck::Layout layout;
    layout.doubleClickIntervalMs = 2000;
    layout.pages.resize(2);
    layout.pages[0].widgets = {{W::Pair, 0}, {W::Strip, 1}, {W::NextChannel, 2}};
    layout.pages[1].widgets = {{W::Pair, 0}};
    deck.setLayout(layout);
    auto voices = [&] { return proc.voices.value().get<int>(); };

    deck.press(0, true);
    CHECK(voices() == 1);
    REQUIRE(score::test::wait_until([&] { return voices() >= 3; }, 1500));
    deck.press(0, false);
    const int up = voices();
    CHECK(up < 16);
    score::test::run_events_for(180);
    CHECK(voices() == up);

    // Even with a long double-click interval a new tap after a hold is a step.
    deck.press(0, true);
    deck.press(0, false);
    CHECK(voices() == up + 1);
    proc.voices.setValue(12);
    deck.press(11, true);
    CHECK(voices() == 11);
    REQUIRE(score::test::wait_until([&] { return voices() <= 9; }, 1500));
    deck.press(11, false);
    const int down = voices();
    CHECK(down > 0);
    score::test::run_events_for(180);
    CHECK(voices() == down);

    deck.press(0, true);
    deck.press(2, true);
    deck.press(2, false);
    score::test::run_events_for(420);
    CHECK(voices() == down + 1);
    CHECK(proc.wave.value() == ossia::value{9});
    deck.press(0, false);
    deck.press(0, true);
    CHECK(proc.wave.value() == ossia::value{1});
    deck.setPage(1);
    score::test::run_events_for(420);
    CHECK(proc.wave.value() == ossia::value{1});
    deck.press(0, false);
  });
}

TEST_CASE("Held keys step independently and navigation never counts as a click")
{
  score::test::run_in_gui_app([](const score::GUIApplicationContext& ctx) {
    auto doc = score::test::new_document(ctx);
    ControlProcess proc{&score::test::base_interval(*doc)};
    doc->context().selectionStack.pushNewSelection({&proc.voices});
    StreamDeck::Engine deck{
        doc->context(), *StreamDeck::findModel(StreamDeck::elgato_vendor_id, 0x0080)};
    StreamDeck::Page page;
    page.widgets = {{W::Compact, 0}, {W::Cycle, 1, 1}, {W::Brighter, 2}, {W::Dimmer, 3},
                    {W::NextBank, 4}, {W::PreviousBank, 5}, {W::NextChannel, 6},
                    {W::PreviousChannel, 7}};
    deck.setLayout({{page}});
    deck.press(0, true);
    deck.press(1, true);
    deck.press(2, true);
    CHECK(proc.voices.value() == ossia::value{1});
    CHECK(proc.wave.value() == ossia::value{1});
    CHECK(deck.brightness() == 80);
    REQUIRE(score::test::wait_until([&] { return deck.brightness() == 100; }, 1200));
    deck.press(2, false);
    CHECK(proc.voices.value().get<int>() >= 2);
    REQUIRE(score::test::wait_until([&] { return proc.wave.value() == ossia::value{25}; }, 1000));
    deck.press(0, false);
    const auto stopped = proc.voices.value();
    REQUIRE(score::test::wait_until([&] { return proc.wave.value() == ossia::value{9}; }, 1000));
    deck.press(1, false);
    CHECK(proc.voices.value() == stopped);
    deck.press(3, true);
    REQUIRE(score::test::wait_until([&] { return deck.brightness() <= 70; }, 1200));
    deck.press(3, false);

    auto navigate = [&](int key, const char* destination) {
      deck.press(key, true);
      REQUIRE(score::test::wait_until(
          [&] { return deck.face(0).text.contains(destination); }, 1500));
      deck.press(key, false);
    };
    navigate(4, "Position");
    navigate(5, "Voices");
    navigate(6, "Time");
    navigate(7, "Voices");
    deck.press(0, true);
    const auto before = proc.voices.value();
    deck.setDeck({});
    score::test::run_events_for(450);
    CHECK(proc.voices.value() == before);
  });
}

TEST_CASE("Remote controls step through discrete values and keep the current time unit")
{
  score::test::run_in_gui_app([](const score::GUIApplicationContext& ctx) {
    auto doc = score::test::new_document(ctx);
    ControlProcess proc{&score::test::base_interval(*doc)};
    auto& selection = doc->context().selectionStack;
    selection.pushNewSelection({&proc.voices});
    StreamDeck::Engine deck{
        doc->context(), *StreamDeck::findModel(StreamDeck::elgato_vendor_id, 0x0080)};
    StreamDeck::Page page;
    page.widgets = {{W::Coarse, 0}, {W::Pair, 1, 1}, {W::Strip, 2, 2},
                    {W::Pair, 3, 3}, {W::Strip, 4, 5}, {W::NextBank, 10},
                    {W::NextChannel, 11}, {W::Compact, 13, 6}};
    deck.setLayout({{page}});
    auto press = [&](int key) {
      deck.press(key, true);
      deck.press(key, false);
    };
    press(0);
    CHECK(proc.voices.value() == ossia::value{1});
    press(5);
    CHECK(proc.voices.value() == ossia::value{0});
    press(1);
    CHECK(proc.wave.value() == ossia::value{1});
    CHECK(deck.face(6).text.contains("Pulse"));
    press(6);
    CHECK(proc.wave.value() == ossia::value{9});

    press(2);
    auto free = proc.time.value().get<ossia::vec2f>();
    CHECK(free[0] > 1.f);
    CHECK(free[1] == 0.f);
    press(12);
    CHECK(std::abs(proc.time.value().get<ossia::vec2f>()[0] - 1.f) < 1e-5f);
    for(float mode : {1.f, 2.f, 3.f})
    {
      proc.time.setValue(ossia::vec2f{.125f, mode});
      press(2);
      CHECK(proc.time.value() == ossia::value{ossia::vec2f{.25f, mode}});
      CHECK(deck.face(7).text.contains("1/4"));
      press(12);
      CHECK(proc.time.value() == ossia::value{ossia::vec2f{.125f, mode}});
    }
    press(2);
    press(2);
    CHECK(proc.time.value() == ossia::value{ossia::vec2f{4.f, 3.f}});
    press(7);
    press(7);
    CHECK(proc.time.value() == ossia::value{ossia::vec2f{.125f, 3.f}});

    press(3);
    CHECK(proc.grid.value() == ossia::value{ossia::vec2f{2.f, 2.f}});
    CHECK(deck.face(8).text.contains("2 bars"));
    press(8);
    CHECK(proc.grid.value() == ossia::value{ossia::vec2f{1.f, 2.f}});
    proc.grid.setValue(ossia::vec3f{4.f, 3.f, .25f});
    press(3);
    CHECK(proc.grid.value() == ossia::value{ossia::vec3f{8.f, 3.f, .25f}});
    proc.grid.setValue(ossia::vec2f{0.f, -1.f});
    press(8);
    CHECK(proc.grid.value() == ossia::value{ossia::vec2f{0.f, -1.f}});

    for(int key : {4, 9, 14, 13})
      CHECK(deck.face(key).text.isEmpty());
    press(11);
    CHECK(deck.face(4).text.isEmpty());
    page.widgets = {{W::AxisZ, 0, 4}, {W::AxisZ, 1, 2}};
    deck.setLayout({{page}});
    CHECK(deck.face(1).text.isEmpty());
    press(0);
    CHECK(proc.position.value() == ossia::value{ossia::vec3f{.5f, .25f, 1.f}});
    press(0);
    CHECK(proc.position.value() == ossia::value{ossia::vec3f{.5f, .25f, 5.f}});
    press(5);
    press(5);
    CHECK(proc.position.value() == ossia::value{ossia::vec3f{.5f, .25f, -5.f}});
    selection.pushNewSelection({});
    CHECK(deck.face(0).text.isEmpty());
  });
}

TEST_CASE("Stream Deck remote presses trigger bangs and reset mapped controls")
{
  score::test::run_in_gui_app([](const score::GUIApplicationContext& ctx) {
    auto doc = score::test::new_document(ctx);
    auto js = qobject_cast<JS::ProcessModel*>(score::test::add_process(
        *doc, QStringLiteral("846a5de5-47f9-46c5-a898-013cb20951d0"), {}));
    REQUIRE(js);
    (void)js->setProgram(JS::QmlSource{R"_(import Score
Script {
  Impulse { objectName: "Dial bang" }
  IntSlider { objectName: "Count"; min: 3; max: 23; init: 7 }
  Toggle { objectName: "Enabled"; checked: true }
  FloatSlider { objectName: "Mix" }
  Impulse { objectName: "Key bang" }
  FloatSlider { objectName: "Gain"; min: -10; max: 10; init: 2 }
  Enum { objectName: "Choice"; choices: ["Blue", "Green", "Red"] }
  XYSlider { objectName: "Point"; min: Qt.vector2d(-5, 2); max: Qt.vector2d(5, 22); init: Qt.vector2d(0, 12) }
  AudioOutlet { objectName: "Out" }
  tick: function(token, state) { }
})_", {}});

    const auto model = StreamDeck::findModel(StreamDeck::elgato_vendor_id, 0x0084);
    REQUIRE(model);
    StreamDeck::Engine engine{doc->context(), *model};
    StreamDeck::Layout layout;
    layout.pages.resize(2);
    layout.normalize(*model);
    auto& page = layout.pages[0];
    page.widgets = {{W::Encoder, 0, 0}, {W::Encoder, 1, 1}, {W::Encoder, 2, 2},
                    {W::Encoder, 3, 3}, {W::Compact, 0, 4}, {W::Pair, 1, 5},
                    {W::Compact, 2, 5}, {W::Position, 3}};
    page.buttons[6].press = {{.type = StreamDeck::Action::NextPage}};
    layout.pages[1].buttons[0].press = {{.type = StreamDeck::Action::PreviousPage}};
    engine.setLayout(layout);
    auto& count = score::test::control_named(*js, QStringLiteral("Count"));
    auto& gain = score::test::control_named(*js, QStringLiteral("Gain"));
    count.setValue(13);
    gain.setValue(5.f);
    doc->context().selectionStack.pushNewSelection({js});
    REQUIRE(engine.face(0).text.contains(QStringLiteral("Key bang")));

    auto click = [&](int key) {
      engine.press(key, true);
      engine.press(key, false);
    };
    auto push = [&](int dial) {
      engine.pressDial(dial, true);
      engine.pressDial(dial, false);
    };

    int keys{}, dials{};
    auto watch = [&](QString name, int& hits) {
      QObject::connect(
          &score::test::control_named(*js, name), &Process::ControlInlet::valueChanged,
          &engine, [&hits](const ossia::value& v) {
        if(v.get_type() == ossia::val_type::IMPULSE)
          ++hits;
      });
    };
    watch(QStringLiteral("Key bang"), keys);
    watch(QStringLiteral("Dial bang"), dials);
    for(int i = 1; i <= 3; ++i)
    {
      click(0);
      push(0);
      CHECK(keys == i);
      CHECK(dials == i);
    }

    click(2);
    push(1);
    CHECK(gain.value() == ossia::value{7.f});
    CHECK(count.value() == ossia::value{13});
    click(2);
    push(1);
    CHECK(gain.value() == ossia::value{2.f});
    CHECK(count.value() == ossia::value{7});
    click(2);
    push(1);
    CHECK(gain.value() == ossia::value{-10.f});
    CHECK(count.value() == ossia::value{3});

    auto& enabled = score::test::control_named(*js, QStringLiteral("Enabled"));
    push(2);
    CHECK(enabled.value() == ossia::value{false});
    push(2);
    CHECK(enabled.value() == ossia::value{true});
    push(2);
    CHECK(enabled.value() == ossia::value{false});

    click(2);
    CHECK(gain.value() == ossia::value{-8.f});
    doc->context().selectionStack.pushNewSelection({});
    doc->context().selectionStack.pushNewSelection({js});
    click(2);
    CHECK(gain.value() == ossia::value{-6.f});

    CHECK(engine.face(1).text.contains("+"));
    CHECK(engine.face(5).text.contains(QStringLiteral("−")));
    click(1);
    CHECK(gain.value() == ossia::value{-4.f});
    click(5);
    CHECK(gain.value() == ossia::value{-6.f});
    click(5);
    CHECK(gain.value() == ossia::value{-10.f});
    click(1);
    click(1);
    CHECK(gain.value() == ossia::value{10.f});
    click(6);
    REQUIRE(engine.page() == 1);
    click(0);
    REQUIRE(engine.page() == 0);

    // Presses outside the configured window start fresh on keys and dials.
    layout.doubleClickIntervalMs = 1;
    engine.setLayout(layout);
    gain.setValue(0.f);
    count.setValue(13);
    click(1);
    push(1);
    QThread::msleep(10);
    click(1);
    push(1);
    CHECK(gain.value() == ossia::value{4.f});
    CHECK(count.value() == ossia::value{13});

    // Changing timing must not complete a gesture started under the old setting.
    layout.doubleClickIntervalMs = 1000;
    engine.setLayout(layout);
    click(1);
    push(1);
    CHECK(gain.value() == ossia::value{6.f});
    CHECK(count.value() == ossia::value{13});
    click(1);
    push(1);
    CHECK(gain.value() == ossia::value{10.f});
    CHECK(count.value() == ossia::value{7});
    push(1);
    CHECK(count.value() == ossia::value{3});
    layout.doubleClickIntervalMs = 0;

    // Resize the bank while the process stays selected. A bank is two
    // distinct slots, not the number of physical keys (or a fixed eight).
    page.widgets = {{W::Compact, 0, 0}, {W::Pair, 1, 1}, {W::NextBank, 2},
                    {W::PreviousBank, 3}, {W::NextChannel, 4}, {W::PreviousChannel, 7}};
    engine.setLayout(layout);
    CHECK(engine.face(0).text.contains("Dial bang"));
    click(2);
    CHECK(engine.face(0).text.contains("Enabled"));
    click(4);
    CHECK(engine.face(0).text.contains("Mix"));
    click(7);
    CHECK(engine.face(0).text.contains("Enabled"));
    click(3);
    CHECK(engine.face(0).text.contains("Dial bang"));
    click(1);
    CHECK(count.value().get_type() == ossia::val_type::INT);
    CHECK(count.value() == ossia::value{4});
    click(1);
    CHECK(count.value() == ossia::value{23});
    click(5);
    click(5);
    CHECK(count.value() == ossia::value{3});

    const auto& large = *StreamDeck::findModel(StreamDeck::elgato_vendor_id, 0x0080);
    engine.setLayout({});
    StreamDeck::Engine strips{doc->context(), large};
    StreamDeck::Page video;
    video.widgets = {{W::Strip, 0, 5}, {W::Video, 1}};
    gain.setValue(4.f);
    strips.setLayout({{video}});
    CHECK_FALSE(strips.isTexture(0));
    CHECK(strips.isTexture(1));
    CHECK(strips.face(5).text.contains("4.00"));
    auto hit = [&](int key) {
      strips.press(key, true);
      strips.press(key, false);
    };
    hit(0);
    CHECK(gain.value() == ossia::value{6.f});
    hit(0);
    CHECK(gain.value() == ossia::value{10.f});
    hit(5);
    CHECK(gain.value() == ossia::value{10.f});
    hit(5);
    CHECK(gain.value() == ossia::value{2.f});
    hit(10);
    CHECK(gain.value() == ossia::value{0.f});
    hit(10);
    CHECK(gain.value() == ossia::value{-10.f});

    // A lock is local to one deck. Its slot remains addressable after deselection.
    auto& point = score::test::control_named(*js, QStringLiteral("Point"));
    auto& choice = score::test::control_named(*js, QStringLiteral("Choice"));
    StreamDeck::Page controls;
    controls.widgets = {{W::AxisX, 0, 7}, {W::AxisY, 1, 7}, {W::Fine, 2, 5},
                        {W::Coarse, 3, 5}, {W::Cycle, 4, 6}, {W::Absolute, 9, 5, 75},
                        {W::SelectionLock, 10}, {W::ResetAll, 11}, {W::SavePreset, 12},
                        {W::SavePreset, 13, 0, 1}, {W::Morph, 14, 0, 25}};
    strips.setLayout({{controls}});
    hit(10);
    doc->context().selectionStack.pushNewSelection({});
    hit(0);
    hit(6);
    CHECK(point.value() == ossia::value{ossia::vec2f{1.f, 10.f}});
    hit(6);
    CHECK(point.value() == ossia::value{ossia::vec2f{1.f, 2.f}});
    hit(4);
    CHECK(choice.value() == ossia::value{std::string{"Green"}});
    hit(4);
    hit(4);
    CHECK(choice.value() == ossia::value{std::string{"Blue"}});
    hit(9);
    CHECK(gain.value() == ossia::value{5.f});
    hit(8);
    CHECK(gain.value() == ossia::value{0.f});
    hit(2);
    CHECK(gain.value() == ossia::value{0.2f});
    hit(11);
    CHECK(gain.value() == ossia::value{2.f});
    CHECK(point.value() == ossia::value{ossia::vec2f{0.f, 12.f}});
    CHECK(keys == 3);
    CHECK(dials == 3);
    hit(12);
    gain.setValue(10.f);
    hit(13);
    hit(14);
    CHECK(gain.value() == ossia::value{4.f});
    controls.widgets = {{W::SavePreset, 5, 0, 15}, {W::SavePreset, 6, 0, 5},
                        {.type = W::Morph, .anchor = 7, .option = 25,
                         .morphSource = 15, .morphDestination = 5},
                        {W::Absolute, 9, 5, 75}, {W::SelectionLock, 10}};
    strips.setLayout({{controls}});
    hit(5);
    gain.setValue(-8.f);
    hit(6);
    hit(7);
    CHECK(gain.value() == ossia::value{1.f});
    hit(10);
    hit(9);
    CHECK(gain.value() == ossia::value{1.f});

    doc->context().selectionStack.pushNewSelection({js});
    StreamDeck::Page audio;
    audio.widgets = {{W::GainDown, 0}, {W::GainReset, 1}, {W::PanLeft, 2},
                     {W::Mute, 3}, {W::Arm, 4}, {W::Timecode, 5}, {W::TempoUp, 6},
                     {W::TempoDown, 7}, {W::RecallPreset, 8}, {W::LevelMeter, 9},
                     {W::BarsBeats, 10}, {W::Remaining, 11}, {W::Progress, 12},
                     {W::DeviceStatus, 13, 0, 0, false, QStringLiteral("Missing")},
                     {W::CurrentInterval, 14}};
    strips.setLayout({{audio}});
    auto outlet = qobject_cast<Process::AudioOutlet*>(js->outlets().back());
    REQUIRE(outlet);
    hit(1);
    hit(0);
    CHECK(outlet->gain() == 0.95);
    hit(1);
    CHECK(outlet->gain() == 1.);
    hit(2);
    CHECK(outlet->pan()[0] > outlet->pan()[1]);
    hit(3);
    CHECK(js->muted());
    hit(3);
    CHECK_FALSE(js->muted());
    strips.press(0, true);
    strips.press(2, true);
    strips.press(3, true);
    const auto initialPan = outlet->pan()[0];
    REQUIRE(score::test::wait_until(
        [&] { return outlet->gain() < .9 && outlet->pan()[0] > initialPan; }, 1200));
    strips.press(0, false);
    strips.press(2, false);
    strips.press(3, false);
    CHECK(js->muted());
    hit(3);
    StreamDeck::Page reverse;
    reverse.widgets = {{W::GainUp, 0}, {W::PanRight, 1}, {W::Compact, 2, 4}};
    strips.setLayout({{reverse}});
    strips.press(0, true);
    strips.press(1, true);
    strips.press(2, true);
    const auto firstGain = outlet->gain();
    const auto firstPan = outlet->pan()[0];
    REQUIRE(score::test::wait_until(
        [&] { return outlet->gain() > firstGain && outlet->pan()[0] < firstPan; }, 1200));
    strips.press(0, false);
    strips.press(1, false);
    strips.press(2, false);
    CHECK(keys == 4);
    strips.setLayout({{audio}});
    hit(1);
    CHECK(strips.face(5).text == QStringLiteral("00:00:00:00"));
    CHECK(strips.face(13).text.contains(QStringLiteral("Offline")));
#if defined(STREAMDECK_RECORDING)
    hit(4);
    CHECK(Process::RecordArm::instance().armed(*js));
    hit(4);
    CHECK_FALSE(Process::RecordArm::instance().armed(*js));
    const auto& exec = ctx.guiApplicationPlugin<::Engine::ApplicationPlugin>().execution();
    auto* itv = exec.execution_interval();
    REQUIRE(itv);
    const auto speed = itv->duration.speed();
    strips.press(6, true);
    const auto faster = itv->duration.speed();
    CHECK(faster > speed);
    REQUIRE(score::test::wait_until([&] { return itv->duration.speed() > faster; }, 1200));
    strips.press(6, false);
    strips.press(7, true);
    REQUIRE(score::test::wait_until(
        [&] { return std::abs(itv->duration.speed() - speed) < 1.e-6; }, 1200));
    strips.press(7, false);
#endif
    hit(8);
    CHECK(score::test::control_named(*js, QStringLiteral("Gain")).value() == ossia::value{2.f});

    StreamDeck::Layout layers;
    layers.pages.resize(3);
    layers.pages[0].widgets = {{W::Shift, 0, 0, 2}, {W::GoToPage, 1, 0, 1},
                               {W::Brighter, 2, 0, 0, true}};
    layers.pages[1].widgets = {{W::Back, 2}, {W::Home, 3}};
    layers.pages[2].widgets = {{W::Dimmer, 1}};
    strips.setLayout(layers);
    strips.press(0, true);
    CHECK(strips.page() == 2);
    hit(1);
    strips.press(0, false);
    CHECK(strips.page() == 0);
    CHECK(strips.brightness() == 60);
    hit(2);
    CHECK(strips.brightness() == 60);
    hit(1);
    CHECK(strips.page() == 1);
    hit(2);
    CHECK(strips.page() == 0);
    hit(2);
    CHECK(strips.brightness() == 60);
    hit(2);
    CHECK(strips.brightness() == 70);
    hit(1);
    hit(3);
    CHECK(strips.page() == 0);

    // Navigation skips empty states, orders by date, and wraps both ways.
    JS::EditJsContext edit;
    auto& scenario = score::test::base_scenario(*doc);
    auto box = edit.createBox(&scenario, QStringLiteral("1s"), QStringLiteral("2s"), 0.4);
    REQUIRE(box);
    auto start = edit.startState(box);
    auto end = edit.endState(box);
    REQUIRE(start);
    REQUIRE(end);
    const QVariantList messages{
        QVariantMap{{"address", QStringLiteral("test:/cue")}, {"value", 42}}};
    edit.setMessages(start, messages);
    edit.setMessages(end, messages);
    edit.select(start);
    StreamDeck::Page cues;
    cues.widgets = {{W::PreviousCue, 0}, {W::NextCue, 1}, {W::TriggerEvent, 2},
                    {W::Undo, 3}, {W::Redo, 4}, {W::ParentInterval, 5},
                    {W::Duplicate, 6}};
    strips.setLayout({{cues}});
    hit(1);
    CHECK(edit.selectedObject() == end);
    hit(1);
    CHECK(edit.selectedObject() == start);
    hit(0);
    CHECK(edit.selectedObject() == end);
    auto sync = qobject_cast<Scenario::TimeSyncModel*>(edit.endSync(box));
    REQUIRE(sync);
    int triggers{};
    QObject::connect(sync, &Scenario::TimeSyncModel::triggeredByGui, &strips,
                     [&] { ++triggers; });
    hit(2);
    CHECK(triggers == 1);
    hit(3);
    CHECK(edit.messages(end).empty());
    hit(4);
    CHECK_FALSE(edit.messages(end).empty());

    edit.select(box);
    const auto before = scenario.intervals.size();
    doc->focusManager().set(nullptr);
    hit(6);
    CHECK(scenario.intervals.size() == before);
    doc->focusManager().set(QPointer<Scenario::ProcessModel>{&scenario});
    hit(6);
    CHECK(scenario.intervals.size() == before + 1);
    edit.select(js);
    hit(5);
    CHECK(edit.selectedObject() == js->parent());
  });
}
