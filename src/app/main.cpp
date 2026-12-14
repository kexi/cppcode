#include "app/automation.hpp"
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
#include <QTemporaryDir>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

using namespace cppcode;
namespace {
int startupError(const QString& reason) {
    trace::start();
    trace::event("cli.error", {{"reason", reason}}, "error");
    trace::stop();
    return 2;
}

bool sharesInput(const QCommandLineParser& cli, const QString& log) {
    auto paths = cli.positionalArguments();
    const auto script = cli.value("script");
    const bool fileInput = !script.isEmpty() && script != "-";
    if (fileInput)
        paths.append(script);
    const auto destination = QDir::cleanPath(QFileInfo(log).absoluteFilePath());
    struct stat output{};
    const bool exists = ::stat(QFile::encodeName(log).constData(), &output) == 0;
    // String comparison misses hard links and redirected standard input.
    const auto same = [&output](const struct stat& source) {
        return output.st_dev == source.st_dev && output.st_ino == source.st_ino;
    };
    for (const auto& path : std::as_const(paths)) {
        const bool identical = QDir::cleanPath(QFileInfo(path).absoluteFilePath()) == destination;
        struct stat input{};
        const bool alias =
            exists && ::stat(QFile::encodeName(path).constData(), &input) == 0 && same(input);
        if (identical || alias)
            return true;
    }
    const bool useStdin =
        !fileInput && (cli.isSet("automation") || cli.isSet("headless") || cli.isSet("script"));
    struct stat redirected{};
    return exists && useStdin && S_ISREG(output.st_mode) &&
           ::fstat(STDIN_FILENO, &redirected) == 0 && same(redirected);
}

int startLogging(const QCommandLineParser& cli) {
    const auto log = cli.value("log-file");
    const bool conflict = !log.isEmpty() && log != "-" && sharesInput(cli, log);
    if (conflict)
        return startupError("log_input_conflict");
    return trace::start(log) ? 0 : startupError("log_open_failed");
}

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
    QCommandLineParser cli;
    cli.setApplicationDescription("CppCode — C++ コードエディタ");
    cli.addOption({"automation", "標準入力から JSON Lines を読み、応答を標準出力に返します。"});
    cli.addOption({"script", "自動操作ファイルの各行を順番に処理し、失敗時は中止します。", "path"});
    cli.addOption({"headless", "画面なしで自動操作します。--script 省略時は標準入力を使います。"});
    cli.addHelpOption();
    cli.addVersionOption();
    cli.addOption(
        {"log-file", "構造化ログを JSON Lines で追記します。既定は標準エラーです。", "path"});
    cli.addOption(
        {"schema",
         "JSON Schema を出力して終了します。指定できる種類は "
         "request、response、log、extension、extension-request、extension-response です。",
         "kind"});
    cli.addOption({"new-window", "前回の作業を復元せずに起動します。"});
    cli.addOption({"disable-gpu", "この起動では CPU で描画します。"});
    cli.addOption({"disable-clangd", "clangd の起動を抑止します。"});
    cli.addOption({"disable-extensions", "すべての拡張機能を無効にして起動します。"});
    cli.addPositionalArgument("paths", "開くファイルまたはフォルダー", "[paths...]");
    // Qt chooses its platform plugin in the QApplication constructor. Parse again
    // after it has removed its own options so normal desktop arguments still work.
    QStringList raw;
    for (int i = 0; i < argc; ++i)
        raw.append(QString::fromLocal8Bit(argv[i]));
    const bool parsed = cli.parse(raw);
    const bool query =
        cli.isSet("schema") || cli.isSet("help") || cli.isSet("version") || cli.isSet("help-all");
    const bool offscreen = query || cli.isSet("headless");
    if (offscreen)
        qputenv("QT_QPA_PLATFORM", "offscreen");
    const bool automation = cli.isSet("headless") || cli.isSet("automation") || cli.isSet("script");
    if (automation)
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const bool earlyLog = parsed && !query;
    const int status = earlyLog ? startLogging(cli) : 0;
    if (status)
        return status;
    Application app(argc, argv);
    app.setOrganizationName("Kexi");
    app.setOrganizationDomain("kexi.dev");
    app.setApplicationName("CppCode");
    app.setApplicationVersion("0.1.0");
    app.setStyle(QStyleFactory::create("Fusion"));
    auto font = app.font();
    font.setPixelSize(13);
    app.setFont(font);
    const bool validOptions = cli.parse(app.arguments());
    if (!validOptions)
        return startupError("invalid_arguments");
    cli.process(app);
    const bool schema = cli.isSet("schema");
    if (schema) {
        const QStringList kinds{"log",       "request",           "response",
                                "extension", "extension-request", "extension-response"};
        const auto kind = cli.value("schema");
        QFile file(":/schemas/" + kind + ".schema.json");
        const bool valid = kinds.contains(kind) && file.open(QIODevice::ReadOnly);
        if (!valid)
            return startupError("unknown_schema");
        const auto bytes = file.readAll();
        const auto count =
            std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stdout);
        return count == static_cast<size_t>(bytes.size()) ? 0 : 1;
    }
    const int logStatus = earlyLog ? 0 : startLogging(cli);
    if (logStatus)
        return logStatus;
    const bool headless = cli.isSet("headless");
    const bool automate = headless || cli.isSet("automation") || cli.isSet("script");
    std::unique_ptr<QTemporaryDir> settings;
    if (automate) {
        settings = std::make_unique<QTemporaryDir>();
        const bool available = settings->isValid();
        if (!available) {
            trace::event("automation.start", {{"reason", "settings"}}, "error");
            trace::stop();
            return 2;
        }
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings->path());
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, settings->path());
        app.setApplicationName("CppCodeAutomation");
    }
    trace::event("app.start", {{"platform", app.platformName()},
                               {"headless", headless},
                               {"qt", qVersion()},
                               {"version", app.applicationVersion()}});
    app.setProperty("noLanguageServer", cli.isSet("disable-clangd"));
    app.setProperty("noExtensions", cli.isSet("disable-extensions"));
    const bool cpu = headless || cli.isSet("disable-gpu");
    if (cpu)
        app.setProperty("noGpu", true);
    setTheme(QSettings().value("ui/theme", "Midnight").toString());
    app.setWindowIcon(icon("logo"));
    int result;
    {
        MainWindow window;
        app.window = &window;
        window.start(cli.positionalArguments() + app.queued, !automate && !cli.isSet("new-window"));
        window.show();
        std::unique_ptr<Automation> driver;
        if (automate)
            driver = std::make_unique<Automation>(window);
        const bool started =
            !driver || driver->start(cli.isSet("script") ? cli.value("script") : QString("-"));
        if (started)
            result = app.exec();
        else {
            trace::event("automation.start", {{"reason", "input"}}, "error");
            result = 2;
        }
        app.window = nullptr;
    }
    trace::event("app.stop", {{"exitCode", result}});
    trace::stop();
    return result;
}
