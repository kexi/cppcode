#include "app/icons.hpp"
#include "app/main_window.hpp"
#include "app/theme.hpp"
#include "core/trace.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QStandardPaths>
#include <QStyleFactory>
#include <cstdio>
#include <cstring>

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
    for (int i = 1; i < argc; ++i) {
        const bool end = std::strcmp(argv[i], "--") == 0;
        if (end)
            break;
        const bool query =
            std::strcmp(argv[i], "--schema") == 0 || std::strncmp(argv[i], "--schema=", 9) == 0;
        if (query)
            qputenv("QT_QPA_PLATFORM", "offscreen");
    }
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
    cli.addOption(
        {"log-file", "構造化ログを JSON Lines で追記します。既定は標準エラーです。", "path"});
    cli.addOption(
        {"schema", "JSON Schema を出力して終了します。指定できる種類は log です。", "kind"});
    cli.addOption({"new-window", "前回の作業を復元せずに起動します。"});
    cli.addOption({"disable-gpu", "この起動では CPU で描画します。"});
    cli.addOption({"disable-clangd", "clangd の起動を抑止します。"});
    cli.addOption({"disable-extensions", "すべての拡張機能を無効にして起動します。"});
    cli.addPositionalArgument("paths", "開くファイルまたはフォルダー", "[paths...]");
    cli.process(app);
    const bool schema = cli.isSet("schema");
    if (schema) {
        const QStringList kinds{"log"};
        const auto kind = cli.value("schema");
        QFile file(":/schemas/" + kind + ".schema.json");
        const bool valid = kinds.contains(kind) && file.open(QIODevice::ReadOnly);
        if (!valid) {
            std::fputs("指定されたスキーマがありません。\n", stderr);
            return 2;
        }
        const auto bytes = file.readAll();
        const auto count =
            std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stdout);
        return count == static_cast<size_t>(bytes.size()) ? 0 : 1;
    }
    const bool logging = trace::start(cli.value("log-file"));
    if (!logging) {
        std::fputs("ログファイルを開けません。\n", stderr);
        return 2;
    }
    trace::event("app.start", {{"platform", app.platformName()},
                               {"qt", qVersion()},
                               {"version", app.applicationVersion()}});
    app.setProperty("noLanguageServer", cli.isSet("disable-clangd"));
    app.setProperty("noExtensions", cli.isSet("disable-extensions"));
    const bool cpu = cli.isSet("disable-gpu");
    if (cpu)
        app.setProperty("noGpu", true);
    setTheme(QSettings().value("ui/theme", "Midnight").toString());
    app.setWindowIcon(icon("logo"));
    int result;
    {
        MainWindow window;
        app.window = &window;
        window.start(cli.positionalArguments() + app.queued, !cli.isSet("new-window"));
        window.show();
        result = app.exec();
        app.window = nullptr;
    }
    trace::event("app.stop", {{"exitCode", result}});
    trace::stop();
    return result;
}
