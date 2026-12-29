#ifndef METADATATAGEDITOR_H
#define METADATATAGEDITOR_H

#include <QFrame>
#include <QStringList>

class FlowLayout;
class QEvent;
class QLineEdit;
class QMouseEvent;
class QResizeEvent;
class QToolButton;
class QWidget;


class MetadataTagEditor : public QFrame
{
    Q_OBJECT
public:
    explicit MetadataTagEditor(QWidget* parent = nullptr);

    void setValues(const QStringList& values);
    QStringList values() const;
    void setPlaceholderText(const QString& text);
    void commitPendingText();
    void clear();

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void valuesChanged(const QStringList& values);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    static QStringList splitDelimitedTokens(QString text);
    bool appendTokens(const QStringList& tokens);
    void rebuildChips();
    void updateClearButtonState();
    void updateInlineEditWidth();
    void setFocusedProperty(bool focused);
    QWidget* createChipWidget(const QString& value);

    QWidget* m_flowContainer = nullptr;
    FlowLayout* m_flowLayout = nullptr;
    QLineEdit* m_lineEdit = nullptr;
    QToolButton* m_clearButton = nullptr;
    QStringList m_values;
    QString m_placeholderText;
    bool m_updatingInlineText = false;
};

#endif
