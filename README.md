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

macOS では Ctrl は ⌘、Alt は Option です。設定の「ツール」で実行ファイルの指定、保存前の整形、保存後の検査を切り替えられます。自動処理は初期状態では無効です。

整形では編集中の内容とファイル名を clang-format に渡し、近くの `.clang-format` を使います。整形全体は 1 回で元に戻せます。clang-tidy は一時ファイルと仮想ファイルシステムを使って、ディスク上の元ファイルを変更せずに編集中の内容を検査します。実行中に編集が進んだ場合は古い結果を捨てます。

`compile_commands.json` は対象ファイルからワークスペースまでの親ディレクトリと各階層の `build`、`out/build`、`cmake-build-debug`、`build/Debug` から検索します。見つからない場合の言語設定は C17 または C++20 です。ビルド設定を読み込むため、信頼できるプロジェクトで実行してください。

## 拡張機能

⌘⇧X または Ctrl+Shift+X で管理画面を開きます。同梱の C++ 拡張 Text Tools は大文字・小文字変換、行の並べ替え、行末空白の検出・削除、文字数の表示、範囲 for 文の挿入を提供します。

独自の [拡張 API v1](docs/extensions.md) に対応します。VSIX は読み込めません。外部プラグインはローカルのフォルダーを登録し、明示的に有効化します。実行権限はユーザーと同じです。`--disable-extensions` で全拡張を停止できます。

## 開発

Nix の flakes を有効にした環境で次のコマンドを実行します。direnv の場合は `direnv allow` でも開発環境に入れます。

```console
nix develop
just test-app
just check-code
just check-all
```

`just install-hooks` でコミット前の検査を有効にします。`nix fmt` で C++、Objective-C++、Nix と justfile をまとめて整形できます。コンパイルデータベースは `build/compile_commands.json` に生成されます。

## Metal 4 の検証

macOS 26 以降、対応 GPU、macOS 26 以降の SDK を使って `just test-metal` を実行すると、実機で描画したフレームを読み戻し、CPU の描画結果と比較します。通常テストは GPU が利用できないときにこの比較のみをスキップします。

文字の組版と行画像の生成は Qt が担当します。Metal 4 は行画像と矩形を 3 フレーム分のバッファで管理し、シェーダーで画面に合成します。比較テスト以外の描画では GPU から CPU への画像の読み戻しを行いません。`-DCPPCODE_METAL4=OFF` を CMake に渡すと CPU 専用ビルドになります。
