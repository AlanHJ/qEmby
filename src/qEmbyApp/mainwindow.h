#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QCloseEvent>   
#include <QElapsedTimer> 
#include <QMainWindow>
#include "utils/windowplacement.h"
#include <optional>
#include "managers/updatemanager.h"

class QEmbyCore;
class LoginView;
class HomeView;
class QStackedWidget;
class SearchScopeLineEdit;
class QCompleter;
class QStringListModel;
class TrayManager; 
class SearchHistoryPopup;
class UpdateIndicatorButton;
class StandaloneLoginWindow;

class MainWindow : public QMainWindow
{
    Q_OBJECT

    public:
        MainWindow(QWidget *parent = nullptr);
        ~MainWindow();
        void beginEmbeddedPlayback();
        void endEmbeddedPlayback();

    public Q_SLOTS:
        void showCurrentWindow();
        void navigateToHome();
        void navigateToLogin();

    protected:
#ifdef Q_OS_WIN
        bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;
#endif
        bool eventFilter(QObject * watched, QEvent * event) override;
        void closeEvent(QCloseEvent * event) override; 

    private:
        enum class WindowSizeMode { Login, Transition, Home };
        void applyWindowSizeMode(WindowSizeMode mode);
        void saveWindowPlacement();
        std::optional<WindowUtils::Placement> m_beforePlayback;
        quint64 m_placementGeneration = 0;
        void switchStandaloneWindow(bool toHome);
        void setupGlobalSearchHistory();
        void hideGlobalSearchTransientUi();
        void updateGlobalSearchCompleter(const QString &text = QString());
        void showGlobalSearchHistoryPopup(const QString &filterText = QString());
        void submitGlobalSearch(const QString &query);
        QString currentSearchServerId() const;
        void showUpdateConfirmation();

        QEmbyCore *m_core;
        QStackedWidget *m_viewStack;
        LoginView *m_loginView;
        HomeView *m_homeView = nullptr;
        SearchScopeLineEdit *m_globalSearchBox;
        QCompleter *m_globalSearchCompleter = nullptr;
        QStringListModel *m_globalSearchModel = nullptr;
        SearchHistoryPopup *m_globalSearchHistoryPopup = nullptr;
        UpdateIndicatorButton *m_updateButton = nullptr;
        UpdateInfo m_availableUpdate;
        bool m_hasAvailableUpdate = false;
        TrayManager *m_trayManager = nullptr; 

        
        QElapsedTimer m_backClickTimer;

        quint32 m_defaultWidth{450};
        quint32 m_defaultHeight{320};
        StandaloneLoginWindow *m_loginWindow = nullptr;
        bool m_showingLoginWindow = true;
        bool m_loginPaintLogged = false;
        WindowSizeMode m_windowSizeMode = WindowSizeMode::Transition;
        bool m_windowTransitioning = false;
        bool m_realQuit{false};        
        bool m_themeAnimating{false};  
        bool m_wasPausedByTray{false}; 
        bool m_hadPlayerWhenHiddenToTray{false};
};

#endif 
