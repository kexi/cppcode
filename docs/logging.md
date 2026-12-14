# 操作をログから追跡する

アプリが出力するログは UTF-8 の JSON Lines です。標準エラーに出力します。`--log-file <path>` で既存ファイルに追記でき、起動ごとに `sessionId` が変わります。ファイルを開けない場合は終了コード 2 で停止します。アプリ自身はログを自動削除しません。

```console
nix run . -- --log-file /tmp/cppcode.jsonl . src/app/main.cpp
nix run . -- --schema log
```

## 読み方

1. コマンドを実行します。たとえば Shift+Alt+F で整形します。
2. `jq -c 'select(.event == "command" and .attributes.command == "format") | {timestamp,traceId}' /tmp/cppcode.jsonl` で操作の ID を見つけます。
3. `jq -c --arg id "対象のID" 'select(.traceId == $id) | [.sequence,.event,.phase,.spanId,.parentSpanId,.outcome,.durationMs]' /tmp/cppcode.jsonl` で前後の処理を追います。

| 項目 | 意味 |
| --- | --- |
| `timestamp`, `sequence` | ミリ秒付きの UTC 時刻と起動ごとの通番 |
| `sessionId`, `pid` | 起動単位の ID とプロセス番号 |
| `traceId` | 非同期処理やスレッドをまたいで引き継ぐ操作の ID |
| `spanId`, `parentSpanId` | 個別処理の ID と親の ID |
| `requestId` | 操作元が付けたリクエスト ID がある場合に記録 |
| `event`, `phase` | 処理名と開始・終了・単発イベントの区別 |
| `outcome`, `durationMs` | 終了時の成否と処理時間。単調クロックで計測 |
| `attributes` | コマンド ID、ツール種別、終了コード、件数など |

`command` の終了はアクションの呼び出しが戻った時点です。非同期で動く clang-format、clang-tidy、拡張プロセスの結果は子の `tool` の終了で判定します。clangd の要求と応答は `clangd.request`、ドキュメントの同期と診断は `clangd.sync` と `clangd.diagnostics` を確認します。フォルダーの索引と検索は `workspace.index`、`workspace.search` です。

## 記録範囲

ログには本文、選択文字列、検索語、ファイルパス、ツールの引数や出力本文を含めません。Qt のメッセージもカテゴリとレベルを記録します。コマンド ID とリクエスト ID はログに残るので秘密情報を含めないでください。画面の「出力」パネルはツールのメッセージを読むためのもので、ソースやパスが表示されることがあります。

[JSON Schema](../schemas/log.schema.json) は 1 行を 1 オブジェクトとして検証します。`trace_test` は外部ツールの実行とスレッド間の受け渡しを行い、出力した各行をスキーマと照合します。
