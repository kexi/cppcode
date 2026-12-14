# CppCode 拡張 API v1

拡張機能の単位は `plugin.json` を含むディレクトリです。「拡張機能」ビューの「フォルダーから追加」でそのディレクトリを登録し、内容を確認して「有効にする」を選びます。登録解除は元のファイルを削除しません。アプリのデータディレクトリにある `extensions` の直下も検索します。ワークスペース内のファイルを自動で実行することはありません。

**実行ファイルはユーザーと同じ権限で動作します。** プロセスはエディタ本体と別ですが、OS レベルのサンドボックスには入りません。信頼できる拡張だけを有効にしてください。外部拡張はマニフェストまたは実行ファイルの内容が変わると、再読み込みと有効化が必要です。読み込むライブラリやスクリプトが参照するほかのファイルは照合対象外です。`--disable-extensions` を指定すると同梱拡張も含めて起動時に無効化します。

## コードを実行しない拡張

次の内容を `plugin.json` に保存して登録できます。コマンドパレットで「ヘッダーガード」を選ぶと、C++ のエディタに挿入されます。

```json
{
  "apiVersion": 1,
  "id": "example.headers",
  "name": "Headers",
  "version": "1.0.0",
  "snippets": [
    {
      "id": "header",
      "title": "ヘッダーガード",
      "language": "cpp",
      "prefix": "once",
      "body": "#pragma once\n\n$0"
    }
  ]
}
```

`language` は省略可能です。`cpp`、`c`、`python` などを指定できます。挿入時に `$TM_SELECTED_TEXT` は選択文字列に置換されます。`${1:初期値}`、`$1`、`${1}` で入力位置を指定します。Tab と Shift+Tab で番号順に移動し、最後に `$0`（省略時は末尾）へ移動します。同じ番号の最初の位置だけが移動対象で、複数箇所の同期編集は行いません。Esc で移動を終了できます。`prefix` を指定すると補完一覧にも表示されます。

## コマンドを提供する拡張

動作例は [Text Tools](../plugins/text-tools/main.cpp) と [マニフェスト](../plugins/text-tools/plugin.json) です。`just build-app` で一緒にビルドされます。言語は任意です。標準入力の EOF までに届いた UTF-8 の JSON オブジェクト 1 件を処理し、標準出力に JSON オブジェクト 1 件を返して正常終了してください。

| キー | 内容 |
| --- | --- |
| `apiVersion`, `id`, `name`, `version` | API 番号の 1、重複しない識別子、表示名、バージョン文字列 |
| `executable` | 同じディレクトリ直下の実行ファイル名。コマンドかイベントを宣言した場合に必須。シェル文字列やシンボリックリンクは指定不可 |
| `commands` | `id` と `title`、任意の `language` と `shortcut` を持つ配列 |
| `events` | 保存時に呼び出す場合は `["didSave"]`。登録すると保存時に本文全体が渡される |
| `snippets` | コマンドに加えてテキスト挿入を登録する配列 |

識別子と実行ファイル名は英字で始まる英数字、ドット、ハイフン、アンダースコアの 96 文字以内です。連続したドットは使用できません。コマンドとスニペットは合わせて 128 件までです。

### リクエスト

```json
{
  "apiVersion": 1,
  "requestId": "b48c73a9-4c77-4231-b44f-e6deb42c918d",
  "event": "command",
  "command": "upper",
  "workspace": "/project",
  "document": {
    "path": "/project/main.cpp",
    "language": "cpp",
    "text": "a🌙 code",
    "revision": 3
  },
  "selection": { "start": 4, "end": 8 }
}
```

`selection` と `edits` の位置は 0 始まりの UTF-16 コード単位で、終端を含みません。上記の選択は `code` です。改行は LF です。未保存の新規ドキュメントでは `path` は空文字列です。保存イベントは `event` が `didSave`、`command` は空文字列です。

### レスポンス

```json
{
  "apiVersion": 1,
  "requestId": "b48c73a9-4c77-4231-b44f-e6deb42c918d",
  "edits": [{ "start": 4, "end": 8, "text": "CODE" }],
  "message": "変換しました。"
}
```

- `requestId` をそのまま返します。`message`、`edits`、`diagnostics` は任意です。
- 編集は元の本文を基準に指定します。無効な範囲、重複、UTF-16 のサロゲートペアの分断、文書の更新があると適用しません。変更はまとめて 1 回の Undo で元に戻せます。`didSave` は編集できません。
- 診断は `{"line":1,"column":5,"length":4,"severity":"warning","message":"説明"}` の配列です。行と列は **1 始まり**、列と長さは UTF-16 コード単位です。`severity` は `error`、`warning`、`info` を使います。`[]` でその拡張の診断を消します。
- 制限は 1 回 8 秒、並列 8 プロセス、本文 4,194,304 UTF-16 コード単位、標準出力と標準エラーの合計 8 MiB、編集と診断はそれぞれ 4,000 件です。シェルを経由せず拡張のディレクトリを作業ディレクトリとして起動します。
- 実行失敗や不正な応答は「出力」パネルで確認できます。VS Code の JavaScript 拡張 API や VSIX とのバイナリ互換性はありません。
