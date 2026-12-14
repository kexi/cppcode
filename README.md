# CppCode

C++20 と Qt 6 で開発するデスクトップ向けコードエディタです。macOS と Linux を対象にしています。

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
