#import <AppKit/AppKit.h>
#include <QAccessible>
#include <QTableWidget>
#include <QTest>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <functional>

namespace {
id<NSAccessibility> findTable(id<NSAccessibility> node, int depth = 0) {
    const bool limit = depth > 16;
    if (limit)
        return nil;
    const bool table = [node.accessibilityRole isEqualToString:NSAccessibilityTableRole] ||
                       [node.accessibilityRole isEqualToString:NSAccessibilityOutlineRole];
    if (table)
        return node;
    for (id<NSAccessibility> child in node.accessibilityChildren) {
        auto target = findTable(child, depth + 1);
        if (target)
            return target;
    }
    return nil;
}

void verifySelection(QAbstractItemView* view, const std::function<void()>& removeRow) {
    QWidget host;
    auto* layout = new QVBoxLayout(&host);
    layout->addWidget(view);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    view->setCurrentIndex(view->model()->index(0, 0));
    QCoreApplication::processEvents();

    NSView* native = (__bridge NSView*)reinterpret_cast<void*>(host.winId());
    id<NSAccessibility> table = findTable(native.window);
    QVERIFY(table != nil);
    auto* interface = QAccessible::queryAccessibleInterface(view);
    QVERIFY(interface);
    const auto tableId = QAccessible::uniqueId(interface);
    @autoreleasepool {
        NSArray* rows = table.accessibilityRows;
        QCOMPARE(rows.count, 3U);
        id<NSAccessibility> row = rows.firstObject;
        id<NSAccessibility> cell = row.accessibilityChildren.firstObject;
        QVERIFY(cell != nil);
        QVERIFY([cell.accessibilityTitle isEqualToString:@"main.cpp"]);
        removeRow();
    }
    QCoreApplication::processEvents();
    // A stale native row used to dispose the interface of the entire table (QTBUG-149612).
    QCOMPARE(QAccessible::accessibleInterface(tableId), interface);
    NSArray* selected = table.accessibilitySelectedChildren;
    QCOMPARE(selected.count, 1U);
    id<NSAccessibility> item = selected.firstObject;
    QVERIFY([item.accessibilityTitle isEqualToString:@"main.cpp"]);
}
} // namespace

class AccessibilityTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QCOMPARE(QGuiApplication::platformName(), QString("cocoa"));
    }
    void keepsSelectionAfterTreeRefresh() {
        auto* tree = new QTreeWidget;
        tree->setHeaderHidden(true);
        for (const auto* name : {"main.cpp", "util.hpp", "old.cpp"})
            new QTreeWidgetItem(tree, {QString(name)});
        verifySelection(tree, [tree] { delete tree->takeTopLevelItem(2); });
    }
    void keepsSelectionAfterTableRefresh() {
        auto* table = new QTableWidget(3, 1);
        table->setItem(0, 0, new QTableWidgetItem("main.cpp"));
        table->setItem(1, 0, new QTableWidgetItem("util.hpp"));
        table->setItem(2, 0, new QTableWidgetItem("old.cpp"));
        verifySelection(table, [table] { table->removeRow(2); });
    }
};
QTEST_MAIN(AccessibilityTest)
#include "accessibility_test.moc"
