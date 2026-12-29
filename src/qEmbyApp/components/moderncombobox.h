#ifndef MODERNCOMBOBOX_H
#define MODERNCOMBOBOX_H

#include <QColor>
#include <QComboBox>
#include <QPalette>
#include <QPointer>
#include <QString>
#include <functional>

class QFrame;
class QListView;


class ModernComboBox : public QComboBox {
  Q_OBJECT
  Q_PROPERTY(QColor popupTextColor MEMBER m_popupTextColor)
  Q_PROPERTY(QColor popupHoverColor MEMBER m_popupHoverColor)
  Q_PROPERTY(QColor popupSelectedColor MEMBER m_popupSelectedColor)
  Q_PROPERTY(QColor popupSelectedTextColor MEMBER m_popupSelectedTextColor)

public:
  enum class Density { Normal, Compact };

  explicit ModernComboBox(QWidget *parent = nullptr);
  ~ModernComboBox() override = default;

  
  
  void setMaxTextWidth(int pixels);
  void setPopupSurface(QWidget *surface, Density density = Density::Normal);
  bool isCompact() const { return m_density == Density::Compact; }
  void setFieldPopupFontPreview(const QString &sample);
  void setBeforePopupCallback(std::function<void()> callback);
  void setItemIconPath(int index, const QString &path);
  QPalette popupItemPalette(QPalette fallback) const;

  
  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

protected:
  
  void paintEvent(QPaintEvent *event) override;
  void showPopup() override;
  void hidePopup() override;
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  void refreshItemIcons();
  void polishPopupView();
  void adjustPopupGeometry();
  void showEmbeddedPopup();
  void showFieldPopup();
  void configurePopupScrollBar(QFrame *frame, QListView *list);
  void closeEmbeddedPopup();
  QColor m_popupTextColor;
  QColor m_popupHoverColor;
  QColor m_popupSelectedColor;
  QColor m_popupSelectedTextColor;
  int m_maxTextWidth = 0;
  Density m_density = Density::Normal;
  QString m_fieldPopupFontSample;
  std::function<void()> m_beforePopup;
  QPointer<QWidget> m_embeddedPopup;
  QPointer<QWidget> m_popupSurface;
};

#endif 
