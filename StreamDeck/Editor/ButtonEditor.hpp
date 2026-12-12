#pragma once
#include <StreamDeck/Layout.hpp>

#include <QPlainTextEdit>
#include <QWidget>

#include <verdigris>

class QComboBox;
class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QDoubleSpinBox;
class QScrollArea;
class QStackedWidget;
namespace score
{
struct DocumentContext;
}
namespace Process
{
class AddressAccessorEditWidget;
}

namespace StreamDeck
{
class ActionList;
class ColorButton;
class FeedbackList;
class OverrideEditor;

//! A multi-line text field that reports an edit once, when it loses focus.
class TextField final : public QPlainTextEdit
{
  W_OBJECT(TextField)
public:
  using QPlainTextEdit::QPlainTextEdit;
  void editingFinished() W_SIGNAL(editingFinished);

protected:
  void focusOutEvent(QFocusEvent* e) override;
};

class ButtonEditor final : public QWidget
{
  W_OBJECT(ButtonEditor)
public:
  ButtonEditor(const score::DocumentContext& ctx, QWidget* parent = nullptr);

  void showButton(
      const QString& title, const Button& b, QStringList pages, QString defaultName);
  void showDial(
      const QString& title, const Dial& d, QStringList pages, QString defaultName);
  void setVideo(const RemoteWidget* video);
  void showWidget(const RemoteWidget& widget, const QStringList& pages);
  void applyWidgetOptions(RemoteWidget& widget) const;
  void showMessage(const QString& text);
  void setScriptError(const QString& error);

  Button button() const;
  Dial dial() const;

  void buttonChanged() W_SIGNAL(buttonChanged);
  void dialChanged() W_SIGNAL(dialChanged);
  void widgetChanged() W_SIGNAL(widgetChanged);
  void removeWidgetRequested() W_SIGNAL(removeWidgetRequested);

private:
  QWidget* makeButtonForm();
  QWidget* makeDialForm();
  void updateModeLabels();

  const score::DocumentContext& m_ctx;
  QStackedWidget* m_stack{};
  QPushButton* m_removeVideo{};
  QLabel* m_message{};
  QLabel* m_widgetTitle{};
  QLabel* m_widgetHelp{};
  QSpinBox* m_slot{};
  QSpinBox* m_option{};
  QSpinBox* m_morphSource{};
  QSpinBox* m_morphDestination{};
  QComboBox* m_destination{};
  QComboBox* m_deviceName{};
  QCheckBox* m_confirm{};

  QLabel* m_buttonTitle{};
  QLabel* m_buttonError{};
  QLabel* m_dialError{};
  TextField* m_text{};
  ColorButton* m_textColor{};
  ColorButton* m_background{};
  QSpinBox* m_textSize{};
  QComboBox* m_align{};
  QLineEdit* m_image{};
  QComboBox* m_mode{};
  QSpinBox* m_hold{};
  QLabel* m_activeLabel{};
  OverrideEditor* m_active{};
  QLabel* m_pressLabel{};
  ActionList* m_press{};
  QLabel* m_releaseLabel{};
  ActionList* m_release{};
  FeedbackList* m_feedbacks{};

  QLabel* m_dialTitle{};
  Process::AddressAccessorEditWidget* m_dialAddress{};
  QDoubleSpinBox* m_dialStep{};
  TextField* m_dialText{};
  ColorButton* m_dialTextColor{};
  ColorButton* m_dialBackground{};
  ActionList* m_dialPress{};
  QString m_dialAddressText;
};
}
