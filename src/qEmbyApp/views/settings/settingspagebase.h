#ifndef SETTINGSPAGEBASE_H
#define SETTINGSPAGEBASE_H

#include <QWidget>
#include <QVBoxLayout>
#include <QString>

class QEmbyCore;
class QScrollArea;
class QLabel;

class SettingsPageBase : public QWidget {
    Q_OBJECT
public:
    explicit SettingsPageBase(QEmbyCore* core, const QString& pageTitle, QWidget* parent = nullptr);
    ~SettingsPageBase() override = default;
    QScrollArea *scrollArea() const { return m_scrollArea; }

signals:
    void scrollToTopRequested();

protected:
    void addSectionTitle(const QString &title);
    QVBoxLayout *m_headerLayout;
    QEmbyCore* m_core;          
    QVBoxLayout* m_mainLayout;  
private:
    void updateSectionTitle();
    QLabel *m_currentSection = nullptr;
    QList<QLabel *> m_sections;
    QScrollArea *m_scrollArea;
};

#endif 
