#pragma once
#include "app/picker.hpp"
#include "editor/code_editor.hpp"
#include "services/build.hpp"
#include "services/clang_tools.hpp"
#include "services/debugger.hpp"
#include "services/extensions.hpp"
#include "services/git.hpp"
#include "services/language_server.hpp"

#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QMainWindow>
#include <QPointer>
#include <QSettings>

class QFileSystemModel;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QTabWidget;
class QToolButton;
class QTreeView;
class QTreeWidget;
class QVBoxLayout;

namespace cppcode {
class FindBar;
class Suggestions;
class Terminal;
class TerminalPanel;
class MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    void start(const QStringList& paths = {}, bool restore = true);
    void setRoot(const QString& path);
    CodeEditor* openFile(const QString& path, int line = 0, int column = 1, int length = 0);
    CodeEditor* newFile();
    CodeEditor* editor() const;
    Buffer* buffer() const;
    Buffer* findBuffer(const QString& path) const;
    bool save(Buffer* file, bool saveAs = false);
    bool saveAll();
    void splitEditor();
    QString root() const {
        return root_;
    }
    QStringList indexedFiles() const {
        return files_;
    }
    void runCommand(const QString& id);
    QString debugState() const {
        return debugger_.stateName();
    }
    bool toolsBusy() const {
        return indexing_ || build_.busy() || git_.busy() || clang_.busy() || clangd_.busy() ||
               extensions_.findChild<Job*>();
    }
    QHash<QString, QString> openTexts() const;
    void applyWorkspaceEdit(const QString& title, const QMap<QString, FileEdit>& changes);

signals:
    void activeChanged(CodeEditor* current);
    void workspaceChanged(const QString& root);
    void workspaceEditApplied();
    void indexChanged();
    void documentOpened(Buffer* file);
    void documentClosed(const QString& path);
    void documentSaved(Buffer* file);
    void toolsChanged();

protected:
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Location {
        QString path;
        int line;
        int column;
    };
    struct Activity {
        QToolButton* button;
        QWidget* view;
        QString title;
    };
    struct ActionInfo {
        QAction* action;
        QString group;
        QString icon;
    };
    void createLayout();
    void createCommands();
    void createClangCommands();
    void setupSearch();
    void setupGit();
    void setupTerminal();
    void setupBuild();
    void setupDebug();
    void launchDebug(const QString& program, const QString& directory);
    Debugger::Breakpoints breakpoints() const;
    Build::Task defaultTask() const;
    void startBuild(Build::Task task, bool debug = false);
    void chooseTarget(bool execute, bool debug);
    void updateBuildIssues(const QVector<Diagnostic>& issues);
    Terminal* startTerminal(const QString& program, const QStringList& arguments,
                            const QString& directory);
    void setupLanguage();
    void setupRefactoring();
    void requestEdit(const QString& method, int position, const QJsonObject& params);
    void restartLanguage();
    void complete(CodeEditor* view, int position, bool automatic);
    void languageRequest(const QString& method, CodeEditor* view, int position, bool automatic);
    void showLocations(const QString& method, const QJsonValue& result, const QString& path);
    void setupExtensions();
    void loadExtensions();
    void refreshExtensions();
    void navigateProblem(int delta);
    void openProblem(int row);
    QWidget* makeTop();
    QWidget* makeStatus();
    QWidget* makeHome();
    QWidget* makeExplorer();
    QTabWidget* makeTabs();
    void registerActivity(const QString& id, const QString& title, const QString& iconId,
                          QWidget* widget);
    void activity(const QString& id, bool toggle = false);
    void registerPanel(const QString& id, const QString& title, QWidget* widget);
    void showPanel(const QString& id, bool focus = true);
    void togglePanel();
    QAction* command(const QString& group, const QString& id, const QString& title,
                     const QString& shortcut, const std::function<void()>& callback,
                     const QString& symbol = "chevron");
    void palette();
    void quickOpen();
    void goToLine();
    void settingsDialog();
    void loadOptions();
    void applyOptions();
    void status();
    void tell(const QString& message, int timeout = 4000);
    void appendOutput(const QString& text);
    void refreshProblems();
    void refreshIndex();
    void followFile();
    void explorerMenu(const QPoint& position);
    void createEntry(bool folder);
    void renameEntry();
    void trashEntry();
    QString explorerPath() const;
    void chooseFile();
    void chooseFolder();
    void addRecent(const QString& path);
    void updateRecentMenu();
    void openPath(const QString& path);
    void saveSession();
    void loadSession();
    void checkDisk(const QString& path);
    void reload(Buffer* file);
    void watch(Buffer* file);
    void track(Buffer* file);
    CodeEditor* attach(Buffer* file, QTabWidget* group);
    QList<CodeEditor*> views() const;
    void updateTabs(Buffer* file);
    void activated(QTabWidget* group);
    void closeCurrent();
    void closeAll();
    bool closeView(QTabWidget* group, int index);
    bool mayClose(Buffer* file);
    void pushLocation();
    void navigate(int delta);
    void openLocation(const Location& loc);
    void showHome();

    QSettings settings_;
    ClangTools clang_;
    LanguageServer clangd_;
    QPointer<Suggestions> suggestions_;
    quint64 completionGeneration_ = 0;
    Extensions extensions_;
    GitRepository git_;
    Build build_;
    Debugger debugger_;
    QHash<QString, QVector<Diagnostic>> buildIssues_;
    bool hasBuildIssues_ = false;
    QString target_;
    QPointer<Terminal> runTerminal_;
    TerminalPanel* terminal_{};
    FindBar* findBar_{};
    QTreeWidget* extensionList_{};
    QStringList extensionActions_;
    EditorOptions options_;
    QString root_;
    QStringList files_;
    Stop indexing_;
    QFutureWatcher<QStringList> indexWatcher_;
    QList<Buffer*> documents_;
    QFileSystemWatcher watcher_;
    int serial_ = 0;
    QList<Location> history_;
    int historyIndex_ = -1;
    bool navigating_ = false;
    bool restoring_ = false;

    QHash<QString, QMenu*> menus_;
    QMenu* recents_{};
    QMap<QString, ActionInfo> actions_;
    QMap<QString, Activity> activities_;
    QMap<QString, QWidget*> panels_;
    QVBoxLayout* rail_{};
    QHBoxLayout* topActions_{};
    QPushButton* quick_{};
    QLabel* heading_{};
    QWidget* sidebar_{};
    QStackedWidget* pages_{};
    QSplitter* mainSplit_{};
    QSplitter* vertical_{};
    QSplitter* groups_{};
    QStackedWidget* deck_{};
    QTabWidget* primary_{};
    QTabWidget* secondary_{};
    QTabWidget* active_{};
    QTabWidget* bottom_{};
    QPlainTextEdit* output_{};
    QTreeWidget* problems_{};
    QWidget* welcome_{};
    QTreeView* tree_{};
    QFileSystemModel* model_{};
    QLabel* folder_{};
    QWidget* emptyExplorer_{};
    QLabel* breadcrumb_{};
    QLabel* statusText_{};
    QToolButton* position_{};
    QToolButton* spacing_{};
    QToolButton* encoding_{};
    QToolButton* lineEnding_{};
    QToolButton* language_{};
    QToolButton* renderer_{};
    QToolButton* issues_{};
    QToolButton* branch_{};
    QTimer messageTimer_;
};
} // namespace cppcode
