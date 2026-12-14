#include "app/main_window.hpp"
#include "app/theme.hpp"

#include <QApplication>
#include <QDir>
#include <QLineEdit>
#include <QMessageBox>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeView>

using namespace cppcode;

class WorkbenchTest : public QObject {
    Q_OBJECT
    QTemporaryDir temp_;
    QString workspace_;
    bool create(const QString& path, const QString& value) {
        TextFile contents{value};
        return writeFile(workspace_ + "/" + path, contents, true).status == SaveStatus::Saved;
    }
    static bool snapshot(QWidget& widget, const QString& name) {
        const auto target = qEnvironmentVariable("CPPCODE_SNAPSHOT_DIR");
        const bool skip = target.isEmpty();
        if (skip)
            return true;
        QCoreApplication::processEvents();
        return widget.grab().save(QDir(target).filePath(name + ".png"));
    }
private slots:
    void initTestCase() {
        QVERIFY(temp_.isValid());
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("CppCodeTests");
        QCoreApplication::setApplicationName("Workbench");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp_.path());
        qApp->setStyle(QStyleFactory::create("Fusion"));
        auto font = qApp->font();
        font.setPixelSize(13);
        qApp->setFont(font);
        qApp->setProperty("noGpu", true);
        qApp->setProperty("noLanguageServer", true);
        workspace_ = temp_.filePath("constellation");
        QVERIFY(QDir().mkpath(workspace_ + "/src"));
        QVERIFY(QDir().mkpath(workspace_ + "/include"));
        QVERIFY(create("src/main.cpp", R"cpp(#include "catalog.hpp"
#include <algorithm>
#include <iostream>
#include <vector>

namespace sky {

// Find the brightest stars above the horizon.
std::vector<Star> visible(const Catalog& catalog, double limit) {
    std::vector<Star> stars;
    for (const auto& star : catalog) {
        const bool bright = star.magnitude <= limit;
        if (bright && star.altitude > 0) {
            stars.push_back(star);
        }
    }
    std::ranges::sort(stars, {}, &Star::magnitude);
    return stars;
}

} // namespace sky

int main() {
    const auto catalog = sky::read_catalog("winter.csv");
    const auto stars = sky::visible(catalog, 2.0);

    for (const auto& star : stars) {
        std::cout << star.name << "  " << star.magnitude << '\n';
    }
    return 0;
}
)cpp"));
        QVERIFY(
            create("include/catalog.hpp", "#pragma once\nstruct Star { double magnitude; };\n"));
        QVERIFY(create("src/catalog.cpp", "#include \"catalog.hpp\"\n"));
        QVERIFY(create("CMakeLists.txt", "project(constellation)\n"));
        QVERIFY(create("README.md", "# Constellation\n"));
    }
    void init() {
        QSettings().clear();
        setTheme("Midnight");
    }
    void opensEditsSavesAndRestoresSplitSession() {
        const auto path = workspace_ + "/src/main.cpp";
        const auto header = workspace_ + "/include/catalog.hpp";
        {
            MainWindow w;
            w.start({}, false);
            w.resize(1320, 830);
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            QVERIFY(snapshot(w, "home"));
            w.setRoot(workspace_);
            QTRY_VERIFY(w.indexedFiles().size() >= 5);
            QVERIFY(w.openFile(header));
            auto* left = w.openFile(path, 12, 15);
            QVERIFY(left);
            QCOMPARE(w.editor(), left);
            QCOMPARE(w.editor()->textCursor().blockNumber(), 11);
            auto* tree = w.findChild<QTreeView*>("explorer");
            QVERIFY(tree);
            QTRY_VERIFY(tree->model()->rowCount(tree->rootIndex()) >= 4);
            tree->expandAll();
            QCoreApplication::processEvents();
            QVERIFY(snapshot(w, "editor"));
            w.runCommand("split");
            auto* right = w.editor();
            QVERIFY(right);
            QVERIFY(right != left);
            QCOMPARE(right->document(), left->document());
            right->jump(1, 1);
            right->insertPlainText("// 日本語\n");
            QVERIFY(w.buffer()->document.isModified());
            w.runCommand("save");
            QVERIFY(readFile(path).file.text.startsWith("// 日本語"));
            right->jump(14, 3);
            QVERIFY(w.close());
        }
        {
            MainWindow restored;
            restored.start();
            restored.show();
            QCOMPARE(restored.root(), normalizedPath(workspace_));
            QVERIFY(restored.editor());
            QCOMPARE(restored.buffer()->path, normalizedPath(path));
            QCOMPARE(restored.editor()->textCursor().blockNumber(), 13);
            QCOMPARE(restored.findChildren<CodeEditor*>().size(), 3);
            restored.runCommand("closeAll");
            QVERIFY(!restored.editor());
            QVERIFY(restored.close());
        }
    }
    void quickOpenUnderstandsLineNumbersAndCommandPaletteDispatches() {
        MainWindow w;
        w.start({workspace_}, false);
        w.show();
        QTRY_VERIFY(!w.indexedFiles().isEmpty());
        w.runCommand("quick");
        auto* q = w.findChild<QLineEdit*>("pickerInput");
        QVERIFY(q);
        q->setText("main.cpp:4:2");
        QTest::keyClick(q, Qt::Key_Return);
        QTRY_VERIFY(w.editor());
        QCOMPARE(w.buffer()->name(), QString("main.cpp"));
        QCOMPARE(w.editor()->textCursor().blockNumber(), 3);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        w.runCommand("palette");
        auto* commands = w.findChild<QLineEdit*>("pickerInput");
        QVERIFY(commands);
        commands->setText("エディタを分割");
        QTest::keyClick(commands, Qt::Key_Return);
        QTRY_COMPARE(w.findChildren<CodeEditor*>().size(), 2);
        w.runCommand("theme");
        QCOMPARE(themeName(), QString("Paper"));
    }
    void externalChangesReloadOnlyCleanDocuments() {
        const auto path = workspace_ + "/external.cpp";
        QVERIFY(create("external.cpp", "one"));
        MainWindow w;
        w.start({path}, false);
        w.show();
        QVERIFY(create("external.cpp", "two"));
        QTRY_COMPARE(w.buffer()->text(), QString("two"));
        w.editor()->selectAll();
        w.editor()->insertPlainText("local");
        QVERIFY(create("external.cpp", "three"));
        QTRY_VERIFY(w.buffer()->externalChange);
        QCOMPARE(w.buffer()->text(), QString("local"));
        QCOMPARE(w.buffer()->save(path).status, SaveStatus::Conflict);
        QTimer::singleShot(40, [] {
            auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (dialog)
                dialog->done(QMessageBox::Cancel);
        });
        QVERIFY(!w.close());
        QCOMPARE(w.buffer()->text(), QString("local"));
        QCOMPARE(readFile(path).file.text, QString("three"));
    }
};
QTEST_MAIN(WorkbenchTest)
#include "workbench_test.moc"
