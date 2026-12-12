#include "DeckView.hpp"

#include <State/MessageListSerialization.hpp>

#include <Device/Node/DeviceNode.hpp>
#include <Device/Node/NodeListMimeSerialization.hpp>

#include <score/serialization/MimeVisitor.hpp>

#include <QApplication>
#include <QContextMenuEvent>
#include <QDrag>
#include <QFileInfo>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>

#include <wobjectimpl.h>
W_OBJECT_IMPL(StreamDeck::DeckView)

namespace StreamDeck
{
namespace
{
constexpr const char* key_mime = "application/x-score-streamdeck-key";
constexpr const char* widget_mime = "application/x-score-streamdeck-widget";

std::optional<QString> droppedAddress(const QMimeData& mime)
{
  if(mime.hasFormat(score::mime::nodelist()))
  {
    Mime<Device::FreeNodeList>::Deserializer des{mime};
    if(auto res = Device::addressOfDroppedNodes(des.deserialize(), {}))
      return res->address.address.toString();
  }
  else if(mime.hasFormat(score::mime::messagelist()))
  {
    Mime<State::MessageList>::Deserializer des{mime};
    State::MessageList ml = des.deserialize();
    if(!ml.empty())
      return ml[0].address.address.toString();
  }
  return std::nullopt;
}

bool isImage(const QString& path)
{
  static const QStringList ext{"png", "jpg", "jpeg", "bmp", "gif", "svg", "webp"};
  return ext.contains(QFileInfo{path}.suffix().toLower());
}
}

WidgetPalette::WidgetPalette(QWidget* parent)
    : QListWidget{parent}
{
  setDragDropMode(DragOnly);
  setDefaultDropAction(Qt::CopyAction);
  setEditTriggers(NoEditTriggers);
  setSpacing(1);
  std::optional<RemoteWidget::Group> group;
  for(int i = 0; i < RemoteWidget::Count; ++i)
  {
    const RemoteWidget w{RemoteWidget::Type(i)};
    if(!w.available())
      continue;
    if(group != w.group())
    {
      group = w.group();
      auto header = new QListWidgetItem{w.category(), this};
      auto font = header->font();
      font.setBold(true);
      header->setFont(font);
      header->setFlags(Qt::ItemIsEnabled);
    }
    auto item = new QListWidgetItem{w.title(), this};
    item->setData(Qt::UserRole, i);
    item->setToolTip(w.description());
  }
}

void WidgetPalette::setModelGeometry(const Model& model)
{
  m_geometry = &model;
  filter(m_filter);
}

void WidgetPalette::filter(const QString& text)
{
  m_filter = text;
  QListWidgetItem* header{};
  for(int i = 0; i < count(); ++i)
  {
    auto entry = item(i);
    const auto data = entry->data(Qt::UserRole);
    if(!data.isValid())
    {
      header = entry;
      header->setHidden(true);
      continue;
    }
    const RemoteWidget w{RemoteWidget::Type(data.toInt())};
    const bool fits = !m_geometry || (w.height() <= m_geometry->rows
                                     && (!w.dial() || m_geometry->encoders));
    const bool match = text.isEmpty() || entry->text().contains(text, Qt::CaseInsensitive)
                       || header->text().contains(text, Qt::CaseInsensitive);
    entry->setHidden(!fits || !match);
    if(fits && match)
      header->setHidden(false);
  }
}

QMimeData* WidgetPalette::mimeData(const QList<QListWidgetItem*>& items) const
{
  if(items.isEmpty())
    return nullptr;
  auto mime = new QMimeData;
  mime->setData(widget_mime, QByteArray::number(items.front()->data(Qt::UserRole).toInt()));
  return mime;
}

DeckView::DeckView(QWidget* parent)
    : QWidget{parent}
{
  setAcceptDrops(true);
  setMouseTracking(false);
  setFocusPolicy(Qt::StrongFocus);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void DeckView::setModel(const Model* m)
{
  m_model = m;
  m_page = nullptr;
  m_selected = -1;
  updateGeometry();
  update();
}

void DeckView::setPage(const Page* page)
{
  m_page = page;
  m_dropTarget = -1;
  m_dragFace = -1;
  update();
}

void DeckView::setFaces(std::vector<QImage> faces)
{
  m_faces = std::move(faces);
  update();
}

void DeckView::setPressed(std::vector<bool> pressed)
{
  if(pressed == m_pressed)
    return;
  m_pressed = std::move(pressed);
  update();
}

void DeckView::setSelected(int face)
{
  if(face == m_selected)
    return;
  m_selected = face;
  update();
}

void DeckView::setTestMode(bool t)
{
  if(!t && m_testPressed >= 0)
  {
    pressed(m_testPressed, false);
    m_testPressed = -1;
  }
  m_dragFace = -1;
  m_test = t;
  setCursor(t ? Qt::PointingHandCursor : Qt::ArrowCursor);
  update();
}

namespace
{
struct Proportions
{
  double aspect{1.};
  double gap{0.2};
  double keysW{}, keysH{};
  double stripH{};
  double knobH{};
  double width{}, height{};
};

Proportions proportions(const Model& m)
{
  Proportions p;
  if(m.keyWidth > 0 && m.keyHeight > 0)
    p.aspect = double(m.keyWidth) / m.keyHeight;
  const double cols = std::max(1, m.columns);
  const double rows = std::max(1, m.rows);
  p.keysW = cols * p.aspect + (cols - 1) * p.gap;
  p.keysH = rows + (rows - 1) * p.gap;
  if(m.hasLcd() && m.encoders > 0)
    p.stripH = std::max(0.3, p.keysW * m.lcdHeight / double(m.lcdWidth));
  if(m.encoders > 0)
    p.knobH = 0.75;
  p.width = p.keysW + 2 * p.gap;
  p.height = p.keysH + 2 * p.gap + (p.stripH > 0 ? p.stripH + p.gap : 0.)
             + (p.knobH > 0 ? p.knobH + p.gap : 0.);
  return p;
}
}

QSize DeckView::sizeHint() const
{
  if(!m_model)
    return {420, 260};
  const auto p = proportions(*m_model);
  const double k = 84;
  return QSize(p.width * k, p.height * k);
}

QSize DeckView::minimumSizeHint() const
{
  return {200, 120};
}

DeckView::Geometry DeckView::geometry() const
{
  Geometry g;
  if(!m_model)
    return g;

  const auto p = proportions(*m_model);
  const double k = std::min(width() / p.width, height() / p.height);
  const double gap = k * p.gap;
  const double kw = k * p.aspect;

  const QPointF origin{(width() - p.width * k) / 2., (height() - p.height * k) / 2.};
  g.body = QRectF{origin, QSizeF{p.width * k, p.height * k}};

  for(int r = 0; r < m_model->rows; r++)
    for(int c = 0; c < m_model->columns; c++)
      g.faces.emplace_back(
          origin.x() + gap + c * (kw + gap), origin.y() + gap + r * (k + gap), kw, k);

  if(m_model->encoders > 0)
  {
    double y = origin.y() + gap + p.keysH * k + gap;
    const double stripW = p.keysW * k;
    const double segW = stripW / m_model->encoders;
    if(p.stripH > 0)
    {
      for(int i = 0; i < m_model->encoders; i++)
        g.faces.emplace_back(origin.x() + gap + i * segW, y, segW, p.stripH * k);
      y += p.stripH * k + gap;
    }
    const double d = p.knobH * k;
    for(int i = 0; i < m_model->encoders; i++)
      g.knobs.emplace_back(origin.x() + gap + i * segW + (segW - d) / 2., y, d, d);
  }
  return g;
}

int DeckView::faceAt(QPointF p) const
{
  const auto g = geometry();
  for(int i = 0; i < int(g.faces.size()); i++)
    if(g.faces[i].contains(p))
      return i;
  for(int i = 0; i < int(g.knobs.size()); i++)
    if(g.knobs[i].contains(p))
      return m_model->keyCount() + i;
  return -1;
}

void DeckView::paintEvent(QPaintEvent*)
{
  QPainter p{this};
  p.setRenderHint(QPainter::Antialiasing);
  p.setRenderHint(QPainter::SmoothPixmapTransform);
  if(!m_model)
  {
    p.setPen(palette().color(QPalette::PlaceholderText));
    p.drawText(rect(), Qt::AlignCenter, tr("No Stream Deck"));
    return;
  }

  const auto g = geometry();
  p.setPen(m_test ? QPen{QColor{0x38, 0xd6, 0xad}, 3} : QPen{Qt::NoPen});
  p.setBrush(QColor{0x14, 0x14, 0x16});
  p.drawRoundedRect(g.body, 10, 10);

  const QColor accent{0xf0, 0xa0, 0x20};
  const int selectedWidget = m_page ? m_page->widgetAt(*m_model, m_selected) : -1;
  auto selected = [&](int face) {
    return face == m_selected || (selectedWidget >= 0
        && m_page->widgetAt(*m_model, face) == selectedWidget);
  };
  auto dropping = [&](int face) {
    const int d = face - m_dropTarget;
    return m_dropTarget >= 0 && d >= 0 && d < m_dropHeight * m_model->columns
           && d % m_model->columns == 0;
  };
  for(int i = 0; i < int(g.faces.size()); i++)
  {
    const auto r = g.faces[i];
    QPainterPath clip;
    clip.addRoundedRect(r, std::min(r.width(), r.height()) * 0.08, std::min(r.width(), r.height()) * 0.08);
    p.save();
    p.setClipPath(clip);
    if(i < int(m_faces.size()) && !m_faces[i].isNull())
      p.drawImage(r, m_faces[i]);
    else
      p.fillRect(r, QColor{0x2a, 0x2a, 0x2e});
    if(i < int(m_pressed.size()) && m_pressed[i])
      p.fillRect(r, QColor{255, 255, 255, 60});
    p.restore();

    p.setBrush(Qt::NoBrush);
    if(dropping(i))
      p.setPen(QPen{accent, 3, Qt::DashLine});
    else if(selected(i))
      p.setPen(QPen{accent, 3});
    else
      p.setPen(QPen{QColor{0x40, 0x40, 0x46}, 1});
    p.drawRoundedRect(r, std::min(r.width(), r.height()) * 0.08, std::min(r.width(), r.height()) * 0.08);
  }

  for(int i = 0; i < int(g.knobs.size()); i++)
  {
    const auto r = g.knobs[i];
    QRadialGradient grad{r.center(), r.width() / 2};
    grad.setColorAt(0, QColor{0x50, 0x50, 0x56});
    grad.setColorAt(1, QColor{0x26, 0x26, 0x2a});
    p.setBrush(grad);
    const int face = m_model->keyCount() + i;
    const bool highlight = selected(face) || dropping(face);
    p.setPen(QPen{highlight ? accent : QColor{0x40, 0x40, 0x46},
                  highlight ? 3. : 1., dropping(face) ? Qt::DashLine : Qt::SolidLine});
    p.drawEllipse(r);
    if(!m_model->hasLcd() && face < std::ssize(m_faces) && m_page
       && m_page->widgetAt(*m_model, face) >= 0)
      p.drawImage(r.adjusted(r.width() * .17, r.height() * .17,
                             -r.width() * .17, -r.height() * .17), m_faces[face]);
  }

}

void DeckView::mousePressEvent(QMouseEvent* e)
{
  const int f = faceAt(e->position());
  if(e->button() != Qt::LeftButton)
    return;

  if(m_test)
  {
    if(f >= 0)
    {
      m_testPressed = f;
      pressed(f, true);
    }
    return;
  }

  if(f != m_selected)
  {
    m_selected = f;
    update();
    selectedChanged(f);
  }
  m_dragStart = e->position();
  m_dragFace = f;
}

void DeckView::mouseMoveEvent(QMouseEvent* e)
{
  if(m_test || m_dragFace < 0 || !m_model || !m_page
     || (m_dragFace >= m_model->keyCount() && m_page->widgetAt(*m_model, m_dragFace) < 0))
    return;
  if((e->position() - m_dragStart).manhattanLength() < QApplication::startDragDistance())
    return;

  auto drag = new QDrag{this};
  auto mime = new QMimeData;
  mime->setData(key_mime, QByteArray::number(m_dragFace));
  drag->setMimeData(mime);
  if(m_dragFace < int(m_faces.size()) && !m_faces[m_dragFace].isNull())
    drag->setPixmap(QPixmap::fromImage(m_faces[m_dragFace].scaled(48, 48)));
  m_dragFace = -1;
  drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
}

void DeckView::mouseReleaseEvent(QMouseEvent* e)
{
  m_dragFace = -1;
  if(m_test && m_testPressed >= 0)
  {
    pressed(m_testPressed, false);
    m_testPressed = -1;
  }
}

void DeckView::wheelEvent(QWheelEvent* e)
{
  if(!m_test || !m_model)
    return;
  const int f = faceAt(e->position());
  if(f < m_model->keyCount())
    return;
  const int steps = e->angleDelta().y() / 120;
  if(steps != 0)
    dialTurned(f - m_model->keyCount(), steps);
  e->accept();
}

void DeckView::contextMenuEvent(QContextMenuEvent* e)
{
  const int f = faceAt(e->pos());
  if(f < 0)
    return;
  if(f != m_selected)
  {
    m_selected = f;
    update();
    selectedChanged(f);
  }
  contextMenuRequested(f, e->globalPos());
}

void DeckView::dragEnterEvent(QDragEnterEvent* e)
{
  const auto& mime = *e->mimeData();
  if(m_page && (mime.hasFormat(widget_mime) || mime.hasFormat(key_mime)
      || mime.hasUrls() || mime.hasFormat(score::mime::nodelist())
      || mime.hasFormat(score::mime::messagelist())))
    e->acceptProposedAction();
}

void DeckView::dragMoveEvent(QDragMoveEvent* e)
{
  e->ignore();
  m_dropTarget = -1;
  m_dropWidget.reset();
  m_moving = m_copying = -1;
  update();
  if(!m_page || !m_model)
    return;

  const auto& mime = *e->mimeData();
  const int f = faceAt(e->position());
  if(f < 0)
    return;
  const int keys = m_model->keyCount();
  int anchor = f;
  if(mime.hasFormat(widget_mime))
  {
    bool ok{};
    const int type = mime.data(widget_mime).toInt(&ok);
    if(!ok || type < 0 || type >= RemoteWidget::Count)
      return;
    m_dropWidget = RemoteWidget{RemoteWidget::Type(type)};
    e->setDropAction(Qt::CopyAction);
  }
  else if(mime.hasFormat(key_mime))
  {
    bool ok{};
    const int from = mime.data(key_mime).toInt(&ok);
    if(!ok || from < 0 || from >= keys + m_model->encoders)
      return;
    const bool copy = e->modifiers() & Qt::ControlModifier;
    const int i = m_page->widgetAt(*m_model, from);
    if(i >= 0)
    {
      m_dropWidget = m_page->widgets[i];
      anchor -= from - m_dropWidget->first(*m_model);
      if(copy)
        m_copying = i;
      else
        m_moving = i;
    }
    else if(from >= keys)
      return;
    e->setDropAction(copy ? Qt::CopyAction : Qt::MoveAction);
  }

  if(m_dropWidget)
  {
    auto& w = *m_dropWidget;
    if(w.dial() != (f >= keys))
      return;
    w.anchor = w.dial() ? f - keys : anchor;
    if(!m_page->canDrop(*m_model, w, m_copying))
      return;
  }
  else if(f >= keys)
    return;

  m_dropTarget = anchor;
  m_dropHeight = m_dropWidget ? m_dropWidget->height() : 1;
  e->accept();
}

void DeckView::dragLeaveEvent(QDragLeaveEvent* e)
{
  m_dropTarget = -1;
  update();
  e->accept();
}

void DeckView::dropEvent(QDropEvent* e)
{
  const int f = m_dropTarget;
  m_dropTarget = -1;
  update();
  if(f < 0 || !m_page)
    return;

  if(m_dropWidget)
  {
    e->setDropAction(m_moving < 0 ? Qt::CopyAction : Qt::MoveAction);
    e->accept();
    widgetDropped(m_dropWidget->type, m_dropWidget->anchor, m_moving, m_copying);
    return;
  }
  const auto& mime = *e->mimeData();
  if(mime.hasFormat(key_mime))
  {
    const int from = mime.data(key_mime).toInt();
    if(from != f)
      moveRequested(from, f, e->modifiers() & Qt::ControlModifier);
    e->acceptProposedAction();
    return;
  }

  if(auto addr = droppedAddress(mime))
  {
    addressDropped(f, *addr);
    e->acceptProposedAction();
    return;
  }

  for(const auto& url : mime.urls())
  {
    if(url.isLocalFile() && isImage(url.toLocalFile()))
    {
      fileDropped(f, url.toLocalFile());
      e->acceptProposedAction();
      return;
    }
  }
}
}
