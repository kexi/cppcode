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
