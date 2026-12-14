# CppCode の自動操作 API

GUI で使うコマンド、エディタ、拡張機能を同じプロセス内で操作します。HTTP サーバーや外部から接続できるポートは開きません。通常の起動では API を無効にしています。

## まず試す

```console
nix run . -- --headless --script examples/automation/smoke.jsonl
```

[このシナリオ](../examples/automation/smoke.jsonl) は新しいタブに C++ を入力し、実際の clang-format による整形を待ち、範囲選択を検証してエディタを分割します。最後の応答の `result.editors` は 2、`result.selection` は `answer` になります。ファイルは保存しません。

| オプション | 動作 |
| --- | --- |
| `--headless` | 画面なしの CPU 描画。スクリプトを指定しない場合は標準入力を読む |
| `--automation` | ウィンドウを表示して標準入力を読む |
| `--script FILE` | ファイルの行を順に実行し最初の失敗で停止。画面を消すには `--headless` も付ける |
| `--log-file FILE` | 標準エラーの代わりに JSON Lines を追記 |
| `--schema KIND` | 組み込んだ JSON Schema を出力し終了。`request`、`response`、`log` と[拡張用の 3 種類](extensions.md) に対応 |

テスト専用の一時設定を使い、前回のセッションを復元しません。保存していない変更は終了時に破棄します。**ファイル保存、スクリーンショット、拡張や外部ツールの実行は実際の操作です**。信頼できるスクリプトを作業用フォルダーで実行してください。必要に応じて `--disable-extensions` と `--disable-clangd` を指定できます。

## パイプからの利用

```console
printf '%s\n' '{"method":"new"}' '{"method":"insert","params":{"text":"こんにちは"}}' '{"method":"state"}' | nix run . -- --headless --log-file /tmp/cppcode-test.jsonl
```

UTF-8 の JSON を 1 行に 1 件送ります。1 行の上限は 1 MiB で空行は読み飛ばします。標準出力には順番に応答を 1 行ずつ書き、毎回フラッシュします。クライアントは 1 件送信するたびに応答を読み取れます。標準入力ではエラーの次の行も処理しますが、上限を超えた行は入力を打ち切ります。入力の終了または `quit` でプロセスが終了します。終了コードは成功時に 0、操作失敗時に 1、入力ファイルなどの初期化エラー時に 2 です。

ログの保存先は操作用スクリプト、リダイレクトした標準入力、起動時に指定する編集ファイルと分けてください。同じファイルを指定すると、書き込む前に終了コード 2 で停止します。引数やログ初期化のエラーは標準エラーに `cli.error` として出力します。

| `attributes.reason` | 対処 |
| --- | --- |
| `log_input_conflict` | 入力とは別のログファイルに変更します。シンボリックリンクやハードリンクも確認します。 |
| `log_open_failed` | 保存先フォルダーの存在と書き込み権限を確認します。 |
| `unknown_schema` | `--schema` に渡した種類を確認します。 |
| `invalid_arguments` | `--help` で引数の名前と必須の値を確認します。 |

```json
{"id":"move.1","method":"cursor","params":{"line":2,"column":3,"length":4}}
```

```json
{"id":"move.1","method":"cursor","ok":true,"traceId":"cb1a605dc9b24128907cdac33b90c58a","result":{}}
```

`id` は任意の識別子で、省略時は行番号の文字列です。英数字、ハイフン、アンダースコア、先頭以外のピリオドを 64 文字まで使えます。失敗時は `ok:false` と `error.code`、`error.message` が返ります。応答の `traceId` で[処理を追跡](logging.md)できます。リクエスト側から 32 桁の小文字 16 進数で指定すると、複数の操作に同じ ID を引き継げます。`id` はログの `requestId` になるため、秘密情報を使わないでください。

## 操作

パスはワークスペース基準です。フォルダーを開いていない場合はカレントディレクトリ基準です。行と列は 1 始まり、オフセットと一覧の行番号は 0 始まりです。列、オフセット、長さの単位は UTF-16 コード単位です。サロゲートペアの途中を選択するとエラーになります。

| method | params と結果 |
| --- | --- |
| `workspace` | `path` のフォルダーを開く |
| `new` | 空のタブを作成。存在しないファイルの `path` を指定すると `save` で作成できる |
| `open` | `path` を開く。任意で `line`、`column`、`length` を指定 |
| `setText` | アクティブな文書全体を `text` に置き換え、先頭に移動 |
| `insert` | フォーカスのある入力欄または指定した `target` に `text` を入力 |
| `cursor` / `select` | `line` と任意の `column`、または `start` で移動。`length` で選択 |
| `save` | 名前があるアクティブなファイルを保存。外部の変更を無断で上書きしない |
| `commands` / `command` | 利用可能なコマンドを列挙、または `id` で実行。非同期処理は `wait` を併用 |
| `state` | 本文、位置、選択、変更状態、診断、補完候補、表示中のウィジェット名などを取得 |
| `widget` / `focus` | オブジェクト名 `target` で状態取得、またはフォーカスの移動 |
| `key` | `key` に Qt の PortableText 形式の 1 キーを指定。例は `Tab`、`Esc`、`Down`。任意で `target` を指定 |
| `click` | `target` のボタンを押す。一覧では `row` にトップレベルの行を指定 |
| `screenshot` | ウィンドウを新しい PNG に保存。`path` の既存ファイルは上書きしない |
| `assert` / `wait` | 状態を即時に検証、または条件成立まで待機 |
| `quit` | 応答後に終了 |

`target` の例は `codeEditor`、`findQuery`、`top-split`、`suggestions` です。`state.visible` に表示中の名前が入ります。同期的な確認ダイアログが必要な操作はキャンセルし、`blocked` を返します。入力や診断、画像にはソースやパスが含まれるため、テスト結果の共有範囲に注意してください。

## 非同期処理を待つ

```jsonl
{"method":"command","params":{"id":"completion"}}
{"method":"wait","params":{"suggestion":"xcoord","timeoutMs":10000}}
{"method":"key","params":{"target":"codeEditor","key":"Tab"}}
{"method":"assert","params":{"contains":"p.xcoord","modified":true}}
```

すべての条件が成立すると成功します。`timeoutMs` は `wait` のみで、既定は 5 秒、上限は 60 秒です。

- `text`、`selection`、`file`、`line`、`column`、`modified`、`focused` は完全一致です。
- `contains`、`diagnostic`、`suggestion`、`outputContains` は部分一致です。`diagnostics` は件数です。
- `visible`、`hidden` でウィジェットの表示状態を指定します。
- `busy` は索引作成、整形・検査、clangd の要求送信や応答待ち、Git、拡張の処理を表します。通知を受け取ったことを検証する場合は診断文や補完候補を直接条件にしてください。

## シンボル名の変更を確認して取り消す

ワークスペース内の `int main(){int before=41;return before+1;}` を含む C++ ファイルを開いた状態で使います。以下は宣言と参照の両方を変更し、保存せずに元に戻します。

```jsonl
{"method":"cursor","params":{"line":1,"column":17}}
{"method":"command","params":{"id":"renameSymbol"}}
{"method":"wait","params":{"visible":"renameName"}}
{"method":"insert","params":{"target":"renameName","text":"after"}}
{"method":"click","params":{"target":"renamePreview"}}
{"method":"wait","params":{"visible":"editPreview","timeoutMs":12000}}
{"method":"click","params":{"target":"editApply"}}
{"method":"wait","params":{"contains":"int after=41;return after+1;","modified":true}}
{"method":"command","params":{"id":"undo"}}
{"method":"assert","params":{"contains":"int before=41;return before+1;"}}
```

診断に対する修正では、`wait` の `diagnostic` で対象の診断を待ってから `codeAction` コマンドを実行します。修正が複数ある場合は候補を選ぶと同じ確認画面を開きます。

## CMake プロジェクトをテストして実行する

```console
nix run . -- --headless --script examples/automation/run-project.jsonl examples/constellation
```

[このシナリオ](../examples/automation/run-project.jsonl) は `cmakeTest` コマンドでサンプルを構成してビルドし、CTest の成功を確認してから `run` で実行します。`busy` はビルド中も真です。プログラムの終了は `terminalRunning` を使って別途確認します。生成物はサンプル内の `build/` に残ります。

## ブレークポイントで停止する

`state.breakpoints` はアクティブなファイルの行番号、`state.debugState` は `idle`、`starting`、`running`、`paused`、`stopping` のいずれかです。ビルド開始からデバッグ起動までの間は `busy` も参照してください。`debugVariable` は変数一覧に読み込んだ文字列の部分一致です。

次の操作例は 4 行目で `answer` がスコープに入っている C++ ファイルを開いた状態で使います。

```jsonl
{"method":"cursor","params":{"line":4,"column":1}}
{"method":"command","params":{"id":"breakpoint"}}
{"method":"command","params":{"id":"debug"}}
{"method":"wait","params":{"debugState":"paused","line":4,"debugVariable":"answer","timeoutMs":30000}}
{"method":"widget","params":{"target":"debugStack"}}
{"method":"command","params":{"id":"stepOver"}}
{"method":"wait","params":{"debugState":"paused","line":5}}
{"method":"command","params":{"id":"debug"}}
{"method":"wait","params":{"debugState":"idle"}}
{"method":"widget","params":{"target":"debugConsole"}}
```

`debug` は一時停止中なら続行します。`debugPause`、`debugStop`、`stepIn`、`stepOut` も使えます。

## 統合ターミナルを操作する

`terminalNew` は実際にユーザーのシェルを開きます。テスト用のディレクトリで実行し、信頼する入力だけを渡してください。`terminalContains` は選択した端末の履歴と画面内で部分一致を調べ、`terminalRunning` は実行中かどうかを検証します。対話中のシェルは `busy` に含めません。

```jsonl
{"id":"open-shell","method":"command","params":{"id":"terminalNew"}}
{"method":"wait","params":{"visible":"terminalScreen","terminalRunning":true}}
{"method":"insert","params":{"target":"terminalScreen","text":"printf 'reply=%d\\n' 42"}}
{"method":"key","params":{"target":"terminalScreen","key":"Return"}}
{"method":"wait","params":{"terminalContains":"reply=42"}}
{"method":"widget","params":{"target":"terminalScreen"}}
{"method":"command","params":{"id":"terminalClose"}}
```

ログは端末の起動と終了を同じ `traceId` で記録します。入力や画面出力はログに含めません。`widget` の応答には画面内の文字やスクロール履歴が含まれます。

[リクエスト](../schemas/request.schema.json) と [応答](../schemas/response.schema.json) の JSON Schema はそれぞれ 1 行分を定義します。連続した JSON Lines ファイル全体を 1 オブジェクトとして渡すことはできません。
