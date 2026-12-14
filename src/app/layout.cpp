#include "app/icons.hpp"
#include "app/main_window.hpp"
#include "app/theme.hpp"

#include <QApplication>
#include <QBoxLayout>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
#include <QToolButton>
#include <QTreeWidget>

namespace cppcode {
namespace {
template <class Layout> Layout* layoutFor(QWidget* parent, int gap = 0) {
    auto* layout = new Layout(parent);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(gap);
    return layout;
}
QWidget* surface(const QString& name) {
    auto* widget = new QWidget;
    widget->setObjectName(name);
    widget->setAttribute(Qt::WA_StyledBackground);
    return widget;
}
QSplitter* splitter(Qt::Orientation orientation) {
    auto* widget = new QSplitter(orientation);
    widget->setChildrenCollapsible(false);
    widget->setHandleWidth(1);
    return widget;
}
QString displayPath(QString path) {
    const auto home = QDir::homePath();
    const bool relative = path.startsWith(home + "/");
    if (relative)
        path.replace(0, home.size(), "~");
    return path;
}
} // namespace

QWidget* MainWindow::makeTop() {
    auto* top = surface("top");
    top->setFixedHeight(46);
    auto* bar = layoutFor<QHBoxLayout>(top, 4);
    bar->setContentsMargins(13, 0, 11, 0);
    auto* logo = label("");
    logo->setPixmap(icon("logo").pixmap({24, 24}));
    bar->addWidget(logo);
    auto* title = label("CppCode");
    title->setStyleSheet(
        "font-size: 14px; font-weight: 650; letter-spacing: 0.2px; padding-left: 4px;");
    bar->addWidget(title);
    bar->addStretch();
    for (const auto& name : {QString("back"), QString("forward")}) {
        auto* b = toolButton(name, name == "back" ? "戻る" : "進む");
        b->setObjectName(name);
        connect(b, &QToolButton::clicked, this,
                [this, name] { navigate(name == "back" ? -1 : 1); });
        bar->addWidget(b);
    }
    quick_ = new QPushButton(icon("search"), "ファイルを検索");
    quick_->setObjectName("commandBar");
    quick_->setToolTip("クイックオープン  " +
                       QKeySequence("Ctrl+P").toString(QKeySequence::NativeText));
    quick_->setCursor(Qt::PointingHandCursor);
    quick_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    quick_->setMaximumWidth(510);
    quick_->setMinimumWidth(175);
    quick_->setFocusPolicy(Qt::NoFocus);
    connect(quick_, &QPushButton::clicked, this, &MainWindow::quickOpen);
    bar->addWidget(quick_, 3);
    bar->addStretch();
    topActions_ = new QHBoxLayout;
    topActions_->setSpacing(3);
    bar->addLayout(topActions_);
    const auto add = [&](QString name, QString text, QString cmd) {
        auto* b = toolButton(name, text);
        b->setObjectName("top-" + cmd);
        connect(b, &QToolButton::clicked, this, [this, cmd] { runCommand(cmd); });
        bar->addWidget(b);
    };
    add("side", "サイドバーを切り替え", "sidebar");
    add("panel", "パネルを切り替え", "panel");
    add("split", "エディタを分割", "split");
    return top;
}

QWidget* MainWindow::makeStatus() {
    auto* footer = surface("status");
    auto* row = layoutFor<QHBoxLayout>(footer, 1);
    footer->setFixedHeight(28);
    row->setContentsMargins(6, 0, 6, 0);
    const auto add = [&](const QString& hint, const QString& action,
                         const QString& symbol = QString{}) {
        auto* b = new QToolButton;
        b->setObjectName("statusButton");
        b->setToolTip(hint);
        b->setAccessibleName(hint);
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setIconSize({14, 14});
        const bool hasIcon = !symbol.isEmpty();
        if (hasIcon)
            b->setIcon(icon(symbol));
        connect(b, &QToolButton::clicked, this, [this, action] { runCommand(action); });
        row->addWidget(b);
        return b;
    };
    branch_ = add("ソース管理", "git", "branch");
    branch_->hide();
    issues_ = add("問題を表示", "problems", "error");
    statusText_ = label("", "muted");
    statusText_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    statusText_->setMargin(5);
    row->addWidget(statusText_, 1);
    position_ = add("行と列に移動", "line");
    spacing_ = add("インデントの設定", "settings");
    encoding_ = add("文字コードを変更して保存", "encoding");
    lineEnding_ = add("改行コードを変更", "eol");
    language_ = add("ファイル情報", "fileInfo", "code");
    renderer_ = add("描画の設定", "settings");
    return footer;
}

QWidget* MainWindow::makeHome() {
    auto* scroll = new QScrollArea;
    scroll->setObjectName("homeScroll");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* home = surface("home");
    scroll->setWidget(home);
    auto* outer = layoutFor<QVBoxLayout>(home);
    outer->addStretch(3);
    auto* content = new QWidget;
    content->setMinimumWidth(460);
    content->setMaximumWidth(810);
    auto* body = layoutFor<QVBoxLayout>(content, 10);
    body->setContentsMargins(36, 25, 36, 25);
    outer->addWidget(content, 0, Qt::AlignHCenter);
    auto* identity = new QHBoxLayout;
    auto* mark = label("");
    mark->setPixmap(icon("logo").pixmap(60, 60));
    identity->addWidget(mark);
    identity->addSpacing(10);
    auto* intro = new QVBoxLayout;
    intro->setSpacing(3);
    auto* title = label("CppCode");
    title->setStyleSheet("font-size: 36px; font-weight: 700; letter-spacing: -1px;");
    intro->addWidget(title);
    auto* subtitle = label("C++  ワークスペース", "muted");
    intro->addWidget(subtitle);
    identity->addLayout(intro);
    identity->addStretch();
    body->addLayout(identity);
    body->addSpacing(21);
    body->addWidget(rule());
    body->addSpacing(12);
    auto* columns = new QHBoxLayout;
    columns->setSpacing(36);
    body->addLayout(columns);
    auto* tasks = new QVBoxLayout;
    tasks->setSpacing(6);
    columns->addLayout(tasks, 5);
    tasks->addWidget(label("はじめる", "heading"));
    const auto add = [&](const QString& key, const QString& text, const QString& action) {
        auto* link = new QPushButton(icon(key, colors().accent), text);
        link->setObjectName("home-" + action);
        link->setCursor(Qt::PointingHandCursor);
        link->setMinimumHeight(32);
        link->setStyleSheet("text-align: left; padding: 8px 6px;");
        connect(link, &QPushButton::clicked, this, [this, action] { runCommand(action); });
        tasks->addWidget(link);
    };
    add("new", "  新しいファイル", "new");
    add("file", "  ファイルを開く…", "open");
    add("open", "  フォルダーを開く…", "folder");
    add("chevron", "  コマンドパレット", "palette");
    tasks->addStretch();
    auto* recent = new QVBoxLayout;
    recent->setSpacing(7);
    columns->addLayout(recent, 7);
    const auto paths = settings_.value("recent").toStringList();
    int count = 0;
    for (const auto& path : paths) {
        const QFileInfo info(path);
        const bool missing = !info.exists();
        if (missing)
            continue;
        const bool first = count == 0;
        if (first)
            recent->addWidget(label("最近開いた項目", "heading"));
        const auto name = info.fileName();
        auto* entry = new QPushButton(info.isDir() ? icon("folder", colors().blue) : fileIcon(name),
                                      "  " + name);
        entry->setCursor(Qt::PointingHandCursor);
        entry->setToolTip(path);
        entry->setStyleSheet("text-align: left; padding: 3px;");
        entry->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        recent->addWidget(entry);
        auto* dir =
            label(fontMetrics().elidedText(displayPath(info.absolutePath()), Qt::ElideMiddle, 285),
                  "muted");
        dir->setStyleSheet("font-size: 11px; padding-left: 24px;");
        recent->addWidget(dir);
        connect(entry, &QPushButton::clicked, this, [this, path] { openPath(path); });
        const bool enough = ++count == 4;
        if (enough)
            break;
    }
    const bool fresh = count == 0;
    if (fresh) {
        recent->addWidget(label("キーボードショートカット", "heading"));
        recent->addSpacing(5);
        const auto key = [&](const QString& text, const QString& chord) {
            auto* row = new QHBoxLayout;
            row->addWidget(label(text, "muted"));
            row->addStretch();
            auto* keys = label(QKeySequence(chord).toString(QKeySequence::NativeText));
            keys->setStyleSheet(QString("background: %1; padding: 5px 9px; border-radius: 4px;")
                                    .arg(colors().raised.name()));
            row->addWidget(keys);
            recent->addLayout(row);
        };
        key("クイックオープン", "Ctrl+P");
        key("コマンドの検索", "Ctrl+Shift+P");
        key("エディタの分割", "Ctrl+\\");
        key("設定", "Ctrl+,");
    }
    recent->addStretch();
    body->addSpacing(20);
    auto* tools = new QHBoxLayout;
    tools->setSpacing(20);
    for (const auto* program : {"clangd", "clang-format", "clang-tidy", "git"}) {
        const auto path = findTool(program);
        auto* tool = label(QString(path.isEmpty() ? "○  " : "●  ") + program, "muted");
        tool->setToolTip(path.isEmpty() ? "見つかりません" : path);
        tool->setStyleSheet(QString("font-size: 12px; color: %1")
                                .arg((path.isEmpty() ? colors().yellow : colors().accent).name()));
        tools->addWidget(tool);
    }
    tools->addStretch();
    body->addLayout(tools);
    outer->addStretch(4);
    return scroll;
}

QTabWidget* MainWindow::makeTabs() {
    auto* tabs = new QTabWidget;
    tabs->setObjectName("editorGroup");
    tabs->setDocumentMode(true);
    tabs->setMovable(true);
    tabs->setTabsClosable(false);
    tabs->setElideMode(Qt::ElideMiddle);
    tabs->setUsesScrollButtons(true);
    tabs->tabBar()->setExpanding(false);
    tabs->tabBar()->setSelectionBehaviorOnRemove(QTabBar::SelectPreviousTab);
    tabs->setMinimumWidth(220);
    connect(tabs, &QTabWidget::tabCloseRequested, this,
            [this, tabs](int i) { closeView(tabs, i); });
    connect(tabs, &QTabWidget::currentChanged, this, [this, tabs](int i) {
        const bool valid = i >= 0 && tabs->isVisible();
        if (valid)
            activated(tabs);
    });
    connect(tabs->tabBar(), &QTabBar::tabBarDoubleClicked, this, [this, tabs](int i) {
        const bool empty = i < 0;
        if (empty) {
            active_ = tabs;
            newFile();
        }
    });
    return tabs;
}

void MainWindow::createLayout() {
    auto* central = new QWidget;
    auto* box = layoutFor<QVBoxLayout>(central);
    setCentralWidget(central);
    box->addWidget(makeTop());
    auto* middle = new QHBoxLayout;
    middle->setSpacing(0);
    box->addLayout(middle, 1);
    auto* rail = surface("rail");
    rail->setFixedWidth(52);
    rail_ = layoutFor<QVBoxLayout>(rail, 6);
    rail_->setContentsMargins(5, 8, 5, 8);
    rail_->addStretch();
    auto* gear = toolButton("gear", "設定", rail, 22);
    gear->setFixedSize(41, 41);
    connect(gear, &QToolButton::clicked, this, &MainWindow::settingsDialog);
    rail_->addWidget(gear);
    middle->addWidget(rail);
    mainSplit_ = splitter(Qt::Horizontal);
    middle->addWidget(mainSplit_, 1);
    sidebar_ = surface("sidebar");
    sidebar_->setMinimumWidth(180);
    sidebar_->setMaximumWidth(650);
    auto* sidebar = layoutFor<QVBoxLayout>(sidebar_);
    heading_ = label("エクスプローラー", "heading");
    heading_->setContentsMargins(16, 0, 0, 0);
    heading_->setFixedHeight(40);
    sidebar->addWidget(heading_);
    pages_ = new QStackedWidget;
    sidebar->addWidget(pages_, 1);
    mainSplit_->addWidget(sidebar_);
    vertical_ = splitter(Qt::Vertical);
    mainSplit_->addWidget(vertical_);
    mainSplit_->setStretchFactor(0, 0);
    mainSplit_->setStretchFactor(1, 1);
    mainSplit_->setSizes({260, 1000});
    deck_ = new QStackedWidget;
    vertical_->addWidget(deck_);
    welcome_ = makeHome();
    deck_->addWidget(welcome_);
    auto* body = surface("editorBody");
    auto* editorLayout = layoutFor<QVBoxLayout>(body);
    groups_ = splitter(Qt::Horizontal);
    primary_ = makeTabs();
    secondary_ = makeTabs();
    active_ = primary_;
    groups_->addWidget(primary_);
    groups_->addWidget(secondary_);
    secondary_->hide();
    auto* crumbs = surface("crumbs");
    auto* strip = layoutFor<QHBoxLayout>(crumbs);
    strip->setContentsMargins(15, 0, 8, 0);
    breadcrumb_ = label("", "muted");
    breadcrumb_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    strip->addWidget(breadcrumb_, 1);
    auto* locate = toolButton("files", "エクスプローラーで表示", crumbs, 14);
    connect(locate, &QToolButton::clicked, this, [this] {
        activity("explorer");
        followFile();
    });
    strip->addWidget(locate);
    crumbs->setFixedHeight(29);
    editorLayout->addWidget(crumbs);
    editorLayout->addWidget(groups_, 1);
    deck_->addWidget(body);
    bottom_ = new QTabWidget;
    bottom_->setObjectName("panel");
    bottom_->setMinimumHeight(90);
    bottom_->setDocumentMode(true);
    bottom_->tabBar()->setObjectName("panelTabs");
    auto* close = toolButton("close", "パネルを閉じる");
    connect(close, &QToolButton::clicked, this, &MainWindow::togglePanel);
    bottom_->setCornerWidget(close);
    vertical_->addWidget(bottom_);
    vertical_->setSizes({620, 215});
    vertical_->setStretchFactor(0, 1);
    vertical_->setStretchFactor(1, 0);
    problems_ = new QTreeWidget;
    problems_->setObjectName("problems");
    problems_->setRootIsDecorated(false);
    problems_->setHeaderLabels({"メッセージ", "ファイル", "行・列", "ソース"});
    problems_->header()->setStretchLastSection(false);
    problems_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    problems_->setColumnWidth(1, 160);
    problems_->setColumnWidth(2, 80);
    problems_->setColumnWidth(3, 110);
    connect(problems_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
        const auto path = item->data(0, Qt::UserRole).toString();
        const bool valid = !path.isEmpty();
        if (valid)
            openFile(path, item->data(1, Qt::UserRole).toInt(),
                     item->data(2, Qt::UserRole).toInt());
    });
    registerPanel("problems", "問題", problems_);
    output_ = new QPlainTextEdit;
    output_->setObjectName("output");
    output_->setReadOnly(true);
    output_->setFont(editorFont(13));
    output_->setMaximumBlockCount(15000);
    registerPanel("output", "出力", output_);
    bottom_->hide();
    box->addWidget(makeStatus());
    registerActivity("explorer", "エクスプローラー", "files", makeExplorer());
    activity("explorer");
}

void MainWindow::registerActivity(const QString& id, const QString& title, const QString& iconId,
                                  QWidget* view) {
    auto* b = toolButton(iconId, title, nullptr, 23);
    b->setObjectName("railButton");
    b->setProperty("activityId", id);
    b->setFixedSize(41, 41);
    b->setCheckable(true);
    rail_->insertWidget(rail_->count() - 2, b);
    pages_->addWidget(view);
    activities_.insert(id, {b, view, title});
    connect(b, &QToolButton::clicked, this, [this, id] { activity(id, true); });
}

void MainWindow::activity(const QString& id, bool toggle) {
    const bool exists = activities_.contains(id);
    if (!exists)
        return;
    const auto current = activities_.value(id);
    const bool collapse =
        toggle && !sidebar_->isHidden() && pages_->currentWidget() == current.view;
    sidebar_->setVisible(!collapse);
    heading_->setText(current.title);
    pages_->setCurrentWidget(current.view);
    for (const auto& a : std::as_const(activities_))
        a.button->setChecked(!collapse && a.view == current.view);
    const bool showEditor = collapse && editor();
    if (showEditor)
        editor()->setFocus();
}

void MainWindow::registerPanel(const QString& id, const QString& title, QWidget* widget) {
    panels_.insert(id, widget);
    bottom_->addTab(widget, title);
}

void MainWindow::showPanel(const QString& id, bool focus) {
    auto* widget = panels_.value(id);
    const bool exists = widget != nullptr;
    if (!exists)
        return;
    bottom_->show();
    bottom_->setCurrentWidget(widget);
    if (focus)
        widget->setFocus();
}

void MainWindow::togglePanel() {
    const bool hide = !bottom_->isHidden();
    bottom_->setVisible(!hide);
    const bool returnFocus = hide && editor();
    if (returnFocus)
        editor()->setFocus();
}
} // namespace cppcode
