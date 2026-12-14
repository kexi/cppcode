#pragma once
#include "app/theme.hpp"

#include <QApplication>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace cppcode::test {
inline void isolate(const QString& name, const QTemporaryDir& settings) {
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("CppCodeTests");
    QCoreApplication::setApplicationName(name);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    qApp->setProperty("noGpu", true);
    qApp->setProperty("noLanguageServer", true);
    qApp->setProperty("noExtensions", true);
    setTheme("Midnight");
}
} // namespace cppcode::test
