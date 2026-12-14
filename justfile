set shell := ["bash", "-euo", "pipefail", "-c"]
set positional-arguments

# 利用可能なコマンドを表示する
default:
    @just --list

# CMake のビルド定義とコンパイルデータベースを生成する
configure-build:
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug

# エディタとテストをビルドする
build-app: configure-build
    cmake --build build --parallel 6

# フォルダーやファイルを指定してエディタを起動する
run-app *args: build-app
    {{ if os() == "macos" { "./build/cppcode.app/Contents/MacOS/cppcode" } else { "./build/bin/cppcode" } }} "$@"

# テストを実行する
test-app: build-app
    ctest --test-dir build --output-on-failure

# LLDB でテスト用のプログラムを起動し、停止・変数検査・ステップ実行を検証する
test-debugger: build-app
    CPPCODE_REAL_DAP=1 ./build/debugger_test

# 実際の擬似端末で対話入力と自動操作を検証する
test-terminal: build-app
    QT_QPA_PLATFORM=offscreen ./build/terminal_test
    QT_QPA_PLATFORM=offscreen ./build/automation_test operatesTerminalAndCorrelatesItsExit
    QT_QPA_PLATFORM=offscreen ./build/build_test runsFileInTheIntegratedTerminal

# macOS の選択項目が行更新後もアクセシビリティ API から読めるか検証する
test-accessibility: build-app
    QT_QPA_PLATFORM=cocoa ./build/accessibility_test

# GPU が認識できない場合も失敗として Metal 4 の描画結果を比較する
test-metal: build-app
    CPPCODE_REQUIRE_METAL=1 ctest --test-dir build -R '^canvas_test$' --verbose
    QT_QPA_PLATFORM=cocoa CPPCODE_REQUIRE_METAL=1 ./build/editor_test nativeMetalViewport

# フォーマッターを全言語に適用する
format-code:
    nix fmt

# 自動生成されたコードを除いて clang-tidy で静的解析する
check-code: build-app
    run-clang-tidy -quiet -p build -j 4 '/(src|tests|plugins)/.*\.(cpp|mm)$'

# レシピの整形と説明コメントを検査する
check-justfile:
    just --unstable --fmt --check
    awk '/^[a-zA-Z0-9_-]+( [^:]*)?:($| )/ && prev !~ /^# .+/ { print NR, "説明コメントがありません"; bad=1 } { prev=$0 } END { exit bad }' justfile

# CI 設定と SHA 固定を検査する
check-workflows:
    actionlint
    pinact run --check --fix=false --no-api

# フォーマットと隔離環境でのビルド・テストを検証する
check-flake:
    nix flake check

# CI と共通のチェックを実行する
check-all: check-justfile check-workflows check-flake test-app check-code

# ローカルのコミット前とプッシュ前の検査を有効化する
install-hooks:
    lefthook install
