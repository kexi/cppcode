#include "app/theme.hpp"

#include <QApplication>
#include <QFontDatabase>
#include <QPalette>

namespace cppcode {
namespace {
const Colors midnight{"#151922", "#191e28", "#10141d", "#222937", "#2a3343", "#2b3342",
                      "#d9e1ed", "#9aa9be", "#75859f", "#63d9c4", "#102825", "#294965",
                      "#c89aff", "#82c3ff", "#6edcca", "#ecc68c", "#ff9d86", "#8293a9",
                      "#deebfa", "#ff7988", "#f3c069", "#76b7ff", false};
const Colors paper{"#fbfcff", "#f1f4f8", "#e9edf4", "#ffffff", "#e1e9f5", "#d6dee9",
                   "#263345", "#53657e", "#72839d", "#007a71", "#ffffff", "#cde4ff",
                   "#9651c8", "#155ca5", "#087870", "#996011", "#b4452d", "#647889",
                   "#23344c", "#c9354b", "#9a6300", "#206ac2", true};
const Colors* active = &midnight;
} // namespace

const Colors& colors() {
    return *active;
}
QString themeName() {
    return active->light ? "Paper" : "Midnight";
}

QFont editorFont(int size) {
    auto f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    const auto families = QFontDatabase::families();
    for (const auto* name :
         {"JetBrains Mono", "SF Mono", "Menlo", "DejaVu Sans Mono", "Liberation Mono"}) {
        const bool exists = families.contains(name);
        if (exists) {
            f.setFamily(name);
            break;
        }
    }
    f.setStyleHint(QFont::Monospace);
    f.setFixedPitch(true);
    f.setPixelSize(size);
    f.setKerning(false);
    return f;
}

void setTheme(const QString& name) {
    active = name == "Paper" ? &paper : &midnight;
    const auto& c = colors();
    QPalette p;
    p.setColor(QPalette::Window, c.sidebar);
    p.setColor(QPalette::Button, c.raised);
    p.setColor(QPalette::ButtonText, c.text);
    p.setColor(QPalette::WindowText, c.text);
    p.setColor(QPalette::Text, c.text);
    p.setColor(QPalette::Base, c.base);
    p.setColor(QPalette::AlternateBase, c.sidebar);
    p.setColor(QPalette::Highlight, c.selection);
    p.setColor(QPalette::HighlightedText, c.text);
    p.setColor(QPalette::Link, c.accent);
    p.setColor(QPalette::PlaceholderText, c.faint);
    p.setColor(QPalette::ToolTipBase, c.raised);
    p.setColor(QPalette::ToolTipText, c.text);
    p.setColor(QPalette::Disabled, QPalette::Text, c.faint);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, c.faint);
    qApp->setPalette(p);
    qApp->setStyleSheet(styleSheet());
}

QString styleSheet() {
    const auto& c = colors();
    QString sheet = R"css(
QWidget { color: @text; selection-color: @text; selection-background-color: @select; }
QMainWindow, QDialog, QWidget#sidebar, QWidget#panel { background: @side; }
QWidget#editorGroup, QWidget#editorBody, QWidget#home, QWidget#crumbs { background: @base; }
QWidget#rail, QWidget#top, QWidget#status { background: @rail; }
QWidget#rail { border-right: 1px solid @stroke; }
QWidget#top { border-bottom: 1px solid @stroke; }
QWidget#status { border-top: 1px solid @stroke; }
QWidget#crumbs, QWidget#panelHeader { border-bottom: 1px solid @stroke; }
QLabel { background: transparent; border: none; }
QLabel#muted { color: @muted; }
QLabel#heading { font-size: 11px; font-weight: 650; color: @muted; letter-spacing: 1.3px; }
QLabel#accent { color: @accent; font-weight: 600; }
QLabel#badge { color: @accent; background: @raised; border-radius: 7px; padding: 2px 6px; }
QLineEdit, QComboBox, QSpinBox { background: @base; border: 1px solid @stroke; border-radius: 5px; padding: 5px 7px; min-height: 17px; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border: 1px solid @accent; }
QPlainTextEdit, QTextEdit, QAbstractItemView { background: @base; border: none; outline: none; }
QTreeView, QListView { background: transparent; outline: none; border: none; }
QTreeView::item, QListView::item { padding: 3px 4px; min-height: 20px; border-radius: 4px; }
QTreeView::item:hover, QListView::item:hover { background: @hover; }
QTreeView::item:selected, QListView::item:selected { background: @select; color: @text; }
QHeaderView::section { background: @side; border: none; border-bottom: 1px solid @stroke; padding: 5px; color: @muted; }
QToolButton, QPushButton { background: transparent; border: 1px solid transparent; border-radius: 5px; padding: 4px; }
QPushButton { padding: 6px 10px; }
QToolButton:hover, QPushButton:hover { background: @hover; }
QToolButton:checked, QPushButton:checked { color: @accent; background: @raised; }
QToolButton:disabled, QPushButton:disabled { color: @faint; }
QToolButton#railButton { border-radius: 8px; }
QToolButton#railButton:checked { background: @hover; }
QToolButton#statusButton { color: @muted; padding: 1px 5px; }
QToolButton#statusButton:hover { color: @text; }
QPushButton#primary, QPushButton#editApply { background: @accent; color: @onAccent; font-weight: 600; }
QPushButton#primary:hover, QPushButton#editApply:hover { border-color: @text; }
QPushButton#secondary, QPushButton#commandBar { color: @muted; background: @side; border: 1px solid @stroke; }
QPushButton#commandBar { border-radius: 7px; padding: 4px 12px; }
QPushButton#secondary:hover, QPushButton#commandBar:hover { background: @hover; color: @text; }
QTabWidget::pane { border: none; background: @base; }
QTabBar { background: @rail; qproperty-drawBase: 0; }
QTabBar::tab { padding: 8px 13px; min-height: 20px; background: @side; color: @muted; border-top: 2px solid transparent; border-right: 1px solid @stroke; }
QTabBar::tab:hover { background: @hover; }
QTabBar::tab:selected { background: @base; border-top: 2px solid @accent; color: @text; }
QTabBar#panelTabs::tab { padding: 6px 10px; color: @muted; background: @side; border: none; border-bottom: 2px solid transparent; }
QTabBar#panelTabs::tab:selected { color: @text; border-bottom: 2px solid @accent; }
QSplitter::handle { background: @stroke; }
QSplitter::handle:hover { background: @accent; }
QScrollBar { background: transparent; border: none; margin: 0; }
QScrollBar:vertical { width: 10px; }
QScrollBar:horizontal { height: 10px; }
QScrollBar::handle { background: @hover; border-radius: 4px; min-height: 24px; min-width: 24px; }
QScrollBar::handle:hover { background: @faint; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QMenuBar, QMenu { background: @raised; color: @text; }
QMenu { padding: 4px; border: 1px solid @stroke; }
QMenu::item { padding: 5px 22px; border-radius: 4px; }
QMenu::item:selected, QMenuBar::item:selected { background: @select; }
QMenu::separator { height: 1px; background: @stroke; margin: 4px 6px; }
QToolTip { color: @text; background: @raised; padding: 5px; border: 1px solid @stroke; }
QFrame#popup { background: @raised; border: 1px solid @stroke; border-radius: 9px; }
QFrame#rule { color: @stroke; background: @stroke; border: none; }
QFrame#find { background: @side; border-bottom: 1px solid @stroke; }
QCheckBox { spacing: 6px; padding: 3px; }
QGroupBox { border: 1px solid @stroke; border-radius: 6px; margin-top: 13px; padding-top: 10px; }
QGroupBox::title { color: @muted; subcontrol-origin: margin; left: 8px; }
)css";
    sheet.replace("@text", c.text.name())
        .replace("@muted", c.muted.name())
        .replace("@faint", c.faint.name())
        .replace("@base", c.base.name())
        .replace("@side", c.sidebar.name())
        .replace("@rail", c.rail.name())
        .replace("@raised", c.raised.name())
        .replace("@hover", c.hover.name())
        .replace("@stroke", c.stroke.name())
        .replace("@accent", c.accent.name())
        .replace("@onAccent", c.accentText.name())
        .replace("@select", c.selection.name());
    return sheet;
}
} // namespace cppcode
