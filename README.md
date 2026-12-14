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
