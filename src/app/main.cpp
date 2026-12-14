#include "app/icons.hpp"
#include "app/main_window.hpp"
#include "app/theme.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QStandardPaths>
#include <QStyleFactory>

using namespace cppcode;
namespace {
class Application final : public QApplication {
public:
    using QApplication::QApplication;
    MainWindow* window{};
    QStringList queued;
    bool event(QEvent* e) override {
        const bool open = e->type() == QEvent::FileOpen;
        if (!open)
            return QApplication::event(e);
        const auto path = static_cast<QFileOpenEvent*>(e)->file();
        const bool ready = window != nullptr;
        if (!ready)
            queued.append(path);
        else if (QFileInfo(path).isDir())
            window->setRoot(path);
        else
            window->openFile(path);
        return true;
    }
};
} // namespace

int main(int argc, char* argv[]) {
    Application app(argc, argv);
    app.setOrganizationName("Kexi");
    app.setOrganizationDomain("kexi.dev");
    app.setApplicationName("CppCode");
    app.setApplicationVersion("0.1.0");
    app.setStyle(QStyleFactory::create("Fusion"));
    auto font = app.font();
    font.setPixelSize(13);
    app.setFont(font);
    QCommandLineParser cli;
    cli.setApplicationDescription("CppCode — C++ コードエディタ");
    cli.addHelpOption();
    cli.addVersionOption();
    cli.addOption({"new-window", "前回の作業を復元せずに起動します。"});
    cli.addOption({"disable-gpu", "この起動では CPU で描画します。"});
    cli.addOption({"disable-clangd", "clangd の起動を抑止します。"});
    cli.addOption({"disable-extensions", "すべての拡張機能を無効にして起動します。"});
    cli.addPositionalArgument("paths", "開くファイルまたはフォルダー", "[paths...]");
    cli.process(app);
    app.setProperty("noLanguageServer", cli.isSet("disable-clangd"));
    app.setProperty("noExtensions", cli.isSet("disable-extensions"));
    const bool cpu = cli.isSet("disable-gpu");
    if (cpu)
        app.setProperty("noGpu", true);
    setTheme(QSettings().value("ui/theme", "Midnight").toString());
    app.setWindowIcon(icon("logo"));
    MainWindow window;
    app.window = &window;
    window.start(cli.positionalArguments() + app.queued, !cli.isSet("new-window"));
    window.show();
    const int result = app.exec();
    app.window = nullptr;
    return result;
}
