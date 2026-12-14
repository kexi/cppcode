# CppCode

C++20 と Qt 6 で開発するデスクトップ向けコードエディタです。macOS と Linux を対象にしています。

## 起動

```console
nix run . -- . src/app/main.cpp
```

引数にフォルダーとファイルを指定できます。引数なしでは前回開いたファイルを復元します。`--new-window` で復元を省略し、`--disable-gpu` で CPU 描画に固定できます。開発中は `nix develop` の中で `just run-app .` も使えます。

| 操作 | macOS | Linux |
| --- | --- | --- |
| コマンドパレット | ⌘⇧P または F1 | Ctrl+Shift+P または F1 |
| ファイル名や `main.cpp:42:5` で移動 | ⌘P | Ctrl+P |
| タブを左右に分割 | ⌘\ | Ctrl+\ |
| 次の一致を編集に追加 | ⌘D | Ctrl+D |
| 選択範囲のコメントを切り替え | ⌘/ | Ctrl+/ |
| 検索 / 置換 | ⌘F / ⌘⌥F | Ctrl+F / Ctrl+H |
| フォルダー内の検索 / 置換 | ⌘⇧F / ⌘⇧H | Ctrl+Shift+F / Ctrl+Shift+H |
| 設定・キーボード割り当て | ⌘, | Ctrl+, |

同じファイルを分割して開くと編集内容と Undo 履歴を共有します。Option / Alt を押しながらクリックするとカーソルを追加できます。未保存の変更があるときは、外部で同時に更新されたファイルを自動で上書きしません。

テキストは UTF-8 または BOM 付き UTF-16 を使用してください。1 ファイルの上限は 32 MiB です。保存時はファイル単位で統一した改行コードを使います。

## C / C++ の整形と診断

| コマンド | 既定キー |
| --- | --- |
| clang-format で全文を整形 | Shift+Alt+F |
| 選択した行を整形 | Ctrl+K → Ctrl+F |
| clang-tidy で検査 | Ctrl+Alt+T |
| 次／前の問題に移動 | F8 / Shift+F8 |

macOS では Ctrl は ⌘、Alt は Option です。設定の「ツール」で実行ファイルの指定、保存前の整形、保存後の検査を切り替えられます。保存時の自動整形と自動検査は初期状態では無効です。

整形では編集中の内容とファイル名を clang-format に渡し、近くの `.clang-format` を使います。整形全体は 1 回で元に戻せます。clang-tidy は一時ファイルと仮想ファイルシステムを使って、ディスク上の元ファイルを変更せずに編集中の内容を検査します。実行中に編集が進んだ場合は古い結果を捨てます。

`compile_commands.json` は対象ファイルからワークスペースまでの親ディレクトリと各階層の `build`、`out/build`、`cmake-build-debug`、`build/Debug` から検索します。見つからない場合の言語設定は C17 または C++20 です。ビルド設定を読み込むため、信頼できるプロジェクトで実行してください。

## clangd による C / C++ の言語支援

名前の付いた C / C++ ファイルを開くと、ワークスペースの clangd が未保存の変更を含めて解析します。ファイル単位で 4,194,304 UTF-16 コード単位まで対応します。CMake の構成後にコンパイルデータベースが変わった場合は「実行」から clangd を再起動できます。

| 操作 | 既定キー |
| --- | --- |
| 補完候補を表示 | Control+Space（macOS でも Control） |
| 定義へ移動 | F12 または Ctrl+クリック |
| 実装へ移動 | Ctrl+F12 |
| すべての参照を検索 | Shift+F12 |
| シンボル一覧 | Ctrl+Shift+O |
| ヘッダーとソースを切り替え | Alt+O |
| カーソル位置の情報を表示 | Ctrl+K → Ctrl+I |

識別子を 2 文字以上入力したときや `.`、`->`、`::` の入力後に補完候補が開きます。上下キーで選び、Tab または Enter で確定、Esc で閉じます。ヘッダーの追加と補完はまとめて Undo できます。clangd の候補がない場合はファイル内の単語も対象にします。C++ で `forr` を入力すると同梱のスニペットを選べます。

clangd はビルド設定を読み込みます。信頼できないプロジェクトを開くときは `--disable-clangd` を付けて起動してください。設定の「ツール」から継続的に無効化することもできます。`.clangd` の読み込みは無効です。

## 拡張機能

⌘⇧X または Ctrl+Shift+X で管理画面を開きます。同梱の C++ 拡張 Text Tools は大文字・小文字変換、行の並べ替え、行末空白の検出・削除、文字数の表示、範囲 for 文の挿入を提供します。

独自の [拡張 API v1](docs/extensions.md) に対応します。VSIX は読み込めません。外部プラグインはローカルのフォルダーを登録し、明示的に有効化します。実行権限はユーザーと同じです。`--disable-extensions` で全拡張を停止できます。

## 検索と置換

正規表現では `$1` でキャプチャを、`$$` でドル記号を挿入できます。Enter と Shift+Enter で次と前の一致へ移動します。ファイル内の一括置換は 1 万件までです。

フォルダー検索には開いているファイルの未保存の内容も使います。未読込のファイルは 2 MiB までが対象です。`*.cpp` のようなファイル名パターンで絞り込めます。2,000 件または 100 ファイルを超えたときは、対象を絞ってから置換してください。プレビューで対象ファイルを選んで変更を適用した後、ファイル単位で Undo または保存できます。

## 自動操作 API / CLI

```console
nix run . -- --headless --script examples/automation/smoke.jsonl
```

画面なしで入力、整形、選択範囲の検証、分割表示まで実行します。`--automation` でウィンドウを表示したまま標準入力から操作できます。各操作の応答は標準出力に 1 行ずつ返ります。[自動操作ガイド](docs/automation.md) に操作一覧、待機条件、JSON Schema の取得方法があります。

## ログ

`--log-file <path>` で JSON Lines のログを保存します。既定の出力先は標準エラーです。`--schema log` で JSON Schema を取得できます。[操作をログから追跡する](docs/logging.md) に `traceId` から外部ツールの結果まで追う手順があります。

## 開発

Nix の flakes を有効にした環境で次のコマンドを実行します。direnv の場合は `direnv allow` でも開発環境に入れます。

```console
nix develop
just test-app
just check-code
just check-all
```

`just install-hooks` で Lefthook を有効にします。コミット前はステージ済みの差分を Gitleaks で検査します。プッシュ前に整形を検査し、変更対象に応じて clang-tidy、justfile の検査、actionlint と pinact を実行します。

`nix fmt` で C++、Objective-C++、Nix と justfile をまとめて整形できます。コンパイルデータベースは `build/compile_commands.json` に生成されます。

## macOS のアクセシビリティ

macOS は Qt 6.12.1 以降でビルドします。Qt 6.12.0 では、リストの更新後に支援技術が選択中の項目を取得するとクラッシュする場合があります（[QTBUG-149612](https://qt-project.atlassian.net/browse/QTBUG-149612)）。旧版をビルド済みの場合は新しい `nix develop` 環境で `cmake --fresh -S . -B build -G Ninja` を実行してからビルドしてください。`just test-accessibility` は実際の Cocoa ウィンドウを使い、行を削除しても選択が保持されることを確かめます。

## Metal 4 の検証

macOS 26 以降、対応 GPU、macOS 26 以降の SDK を使って `just test-metal` を実行すると、実機で描画したフレームを読み戻し、CPU の描画結果と比較します。通常テストは GPU が利用できないときにこの比較のみをスキップします。

文字の組版と行画像の生成は Qt が担当します。Metal 4 は行画像と矩形を 3 フレーム分のバッファで管理し、シェーダーで画面に合成します。比較テスト以外の描画では GPU から CPU への画像の読み戻しを行いません。`-DCPPCODE_METAL4=OFF` を CMake に渡すと CPU 専用ビルドになります。
