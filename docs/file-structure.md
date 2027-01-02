# ファイル構成

リポジトリのファイルの配置と、フォルダごとの役割です。使い方は [ガイド](guide.md)、クラスどうしの関係は [クラスの階層図](class-hierarchy.md) を参照してください。
ファイルを加えたり移したりしたら、この文書も直します。

## 全体

```text
igusa/
├─ include/igusado/igusa/ 公開ヘッダー。src/igusa/ と同じ名前のフォルダに分ける
│   └─ detail/            公開ヘッダーの基底クラス (内部用)
├─ src/
│   └─ igusa/             エンジン本体 (名前空間 igusado::igusa)。.cpp と内部用のヘッダー
│       ├─ common/        共通の部品
│       ├─ buffer/        テキストバッファと Undo/Redo
│       ├─ io/            ファイルの読み書きと文字コードの変換
│       ├─ layout/        折り返し、行の高さ、文字の幅
│       ├─ decoration/    装飾と、行の中のオブジェクト
│       ├─ render/        描画エンジン
│       ├─ search/        検索
│       └─ editor/        文書、4つのエディタ、入力、検索と置換の操作
├─ tests/                 自己テスト
├─ examples/              動作確認用のアプリ
│   ├─ common/            4つのアプリの共通部分
│   ├─ plain_editor/      アプリごとの main.cpp、ウィンドウ、アイコン
│   ├─ styled_editor/
│   ├─ compound_editor/
│   └─ markdown_editor/
├─ docs/                  使う人向けの文書
│   ├─ class-hierarchy.md クラスの階層図
│   ├─ guide.md           設計の考え方、概要、使い方
│   ├─ file-structure.md  この文書
│   └─ images/            文書で使う画像
├─ .github/               CI (Windows・Linux・macOS でのビルドと自己テスト)
├─ CMakeLists.txt         ビルドの定義
├─ build_*.bat / .sh      ビルド (debug / release)
├─ clean_*.bat / .sh      ビルドしたものの削除 (debug / release)
├─ AGENTS.md              ライブラリを使う coding agent 向けの説明 (英語)
├─ CHANGELOG.md           リリースノート
├─ README.md
└─ LICENSE                MIT License
```

## ビルドで作られるもの

エンジンとアプリの共通部分は静的ライブラリで、exe にリンクされます。矢印は、リンクする側からされる側へ向きます。

```mermaid
flowchart TD
    subgraph exe [実行ファイル]
        plain["plain_editor_example<br>examples/plain_editor/main.cpp"]
        styled["styled_editor_example<br>examples/styled_editor/main.cpp"]
        compound["compound_editor_example<br>examples/compound_editor/main.cpp"]
        markdown["markdown_editor_example<br>examples/markdown_editor/main.cpp"]
        test["text_editor_test<br>tests/"]
    end
    ui["editor_example_ui<br>静的ライブラリ<br>examples/ の main.cpp 以外"]
    engine["igusa<br>静的ライブラリ<br>src/igusa/"]
    qt["Qt6 Widgets"]
    plain --> ui
    styled --> ui
    compound --> ui
    markdown --> ui
    test --> ui
    ui --> engine
    engine --> qt
```

実行ファイルは、どの OS でも `build/Debug/` と `build/Release/` にできます。macOS のアプリはバンドル (`markdown_editor_example.app` など) になります。
Windows では `build/` が CMake のビルドフォルダで、Linux と macOS では、構成ごとに `build/Debug/` と `build/Release/` を別のビルドフォルダにしています。

エンジンだけを使うときは、`igusa` をリンクして `#include <igusado/igusa/editor/texteditorengine.h>` のように書きます。見えるのは `include/` だけで、`src/igusa/` のヘッダーはインクルードできません。

## エンジンのフォルダの依存関係

矢印は、使う側から使われる側へ向きます。`common/` はすべてのフォルダから使われるので省きました。

```mermaid
flowchart TD
    editor["editor/<br>エディタ"]
    render["render/<br>描画"]
    search["search/<br>検索"]
    decoration["decoration/<br>装飾"]
    layout["layout/<br>折り返しと幅"]
    io["io/<br>読み書きと文字コード"]
    buffer["buffer/<br>テキストバッファ"]
    editor --> render
    editor --> search
    editor --> decoration
    editor --> layout
    editor --> io
    editor --> buffer
    render --> decoration
    render --> layout
    render --> buffer
    decoration --> layout
    decoration <==> buffer
    layout --> buffer
    search --> buffer
    io <==> buffer
```

両向きの太い矢印は、互いに参照している所です。そのほかは、上から下への一方向になっています。`buffer/` からの参照は次の2つです。

- `buffer/` → `io/`: 元の文字コードのまま保持するバッファが、文字コードの変換 (`charactercodec`・`textcodec`) を使います
- `buffer/` → `decoration/`: `EditHistory` が、消した文字の装飾を覚えておき、Undo で戻します

図では省きましたが、`common/` にも `buffer/`・`layout/` への参照があります。`textnavigation` が、`ITextReader` からテキストを読み、文字の区切りを調べるためです。

## `#include` の書き方

- 公開ヘッダーは、エンジンの中でも `include/` からのパスを山括弧で書きます: `#include <igusado/igusa/buffer/itextbuffer.h>`
- 内部用のヘッダーとアプリのヘッダーは、`src/igusa/`・`examples/` からの相対パスで、同じフォルダのファイルでもフォルダ名を付けます: `#include "buffer/piecetree.h"`
- `tests/` のファイルだけは、フォルダ名を付けません: `#include "tester.h"`

## 各フォルダのファイル

ヘッダーには、ライブラリを使う側のための公開ヘッダーと、内部用のヘッダーがあります。

- **公開ヘッダー**: `include/igusado/igusa/` の、下の見出しと同じ名前のフォルダに置きます。`.cpp` は `src/igusa/` に置きます。コメントは英語で、公開部分には `///` を付けます (Doxygen などで読み取れる形です)。この中でも `@internal` の付いたものは内部用です
- **内部用のヘッダー**: `src/igusa/` に置きます。先頭に `Internal header` と書いてあります。下の表では † を付けました。予告なく変わります
  - ‡ を付けた2つは、公開ヘッダーの基底クラスなので、`include/igusado/igusa/detail/` に置きます。使う側からは直接使いません

拡張子のないものは、`.h` と `.cpp` の組です。`I` で始まる名前のクラスはインタフェースで、実装と同じフォルダに置きます。

### `src/igusa/common/`

| ファイル | 内容 |
|---|---|
| `utf8` † | UTF-8 の検査と、文字の区切りの判定 |
| `qtstring.h` | UTF-8 と `QString` の変換 |
| `textnavigation` | 文字・単語単位の位置の移動 (CRLF と書記素クラスタを1文字とみなす)。`TextRange` |
| `canceltoken.h` | `CancelToken`: 別スレッドからもできる処理の取り消し |

### `src/igusa/buffer/`

| ファイル | 内容 |
|---|---|
| `itextbuffer` | `ITextReader`・`ITextBuffer`: テキストの読み取りと編集のインタフェース |
| `piecetree` † | `PieceTree`・`PieceTreeEditor`: ピーステーブル (断片の平衡木) |
| `piecetextbuffer` ‡ | `PieceTextBuffer`: ピーステーブルを使うバッファの共通部分 |
| `utf8memorybuffer.h` | `Utf8MemoryBuffer`: UTF-8 に変換して保持する |
| `encodedmemorybuffer` | `EncodedMemoryBuffer`: 元の文字コードのまま保持する |
| `mappedfilebuffer` | `MappedFileBuffer`: 巨大ファイル用。ファイルを直接参照する |
| `mappedfile` † | `MappedFile`: memory mapped file |
| `edithistory` | `EditHistory`: Undo/Redo の履歴。編集はすべてここを通す。`EditGroup` |

### `src/igusa/io/`

| ファイル | 内容 |
|---|---|
| `itextio.h` | `ITextIo`: 読み込みと保存のインタフェース。形式と結果の型 |
| `textfileio` | `TextFileIo`: ファイルの読み書き |
| `textencoding` | `TextEncoding`: テキストを、指定した文字コードのバイト列として1文字ずつ扱う |
| `mappedfileio` | `MappedFileLoad`・`MappedFileSave`: `MappedFileBuffer` 用の読み込みと保存 |
| `textcodec` † | 文字コードと改行の判定、テキスト全体の変換。`TextEncoder`・`EncodedWriter` |
| `charactercodec` † | `ICharacterCodec`: 断片ごとの文字コードの変換 |
| `charsetconverter` † | `CharsetDecoder`・`CharsetEncoder`: Qt の変換器。Qt が対応していなければ、macOS では CoreFoundation で作った変換表を使う |

### `src/igusa/layout/`

| ファイル | 内容 |
|---|---|
| `ilinemap.h` | `ILineMap`: 表示上の改行のインタフェース |
| `linemaps` † | 折り返しなし・ピクセル・文字数の、3種類の折り返し |
| `rowheights` † | `RowHeights`: 標準と違う行の高さ |
| `textmeasure` | `ITextMeasurer`・`IInlineMetrics`: 文字とオブジェクトの幅の測定 |

### `src/igusa/decoration/`

| ファイル | 内容 |
|---|---|
| `textstyle` | `TextStyle`: 文字の装飾 (色・太字・下線など) |
| `isyntaxhighlighter.h` | `ISyntaxHighlighter`: シンタックスハイライトの規則のインタフェース |
| `itextdecorations` | `ITextDecorations`: 装飾のインタフェース。装飾なしの `NoDecorations` |
| `syntaxdecorations` † | `SyntaxDecorations`: シンタックスハイライト。規則に従って調べた結果を保持する |
| `rangedecorations` † | `RangeDecorations`: 範囲を指定した装飾 |
| `styleddecorations` † | `StyledDecorations`: 上の2つを重ねたもの |
| `compounddecorations` † | `CompoundDecorations`: さらに、行の中のオブジェクトを加えたもの |
| `inlineobjects` | `IInlineObject`: 行の中のオブジェクト。画像の `ImageObject` と、位置を保持する `InlineObjects` |
| `markdownhighlighter` | `MarkdownHighlighter`: Markdown の規則 |

### `src/igusa/render/`

| ファイル | 内容 |
|---|---|
| `itextrenderer.h` | `ITextRenderer`: 描画エンジンのインタフェースと、描画のオプション |
| `textrendererbase` ‡ | `TextRendererBase`: 文字の配置や背景・カーソルの描画など、共通部分 |
| `qttextrenderer` | `QtTextRenderer`: Qt の描画エンジン (既定) |
| `rhitextrenderer` | `RhiTextRenderer`: GPU の描画エンジン。描く内容を四角形にする (※) |
| `rhitextsurface` † | `RhiTextSurface`: GPU の描画面 (`QRhiWidget`)。GPU の資源を持つ (※) |
| `glyphatlas` † | `GlyphAtlas`: 文字の形を貯める画像 (※) |
| `rhitext.vert`・`rhitext.frag` | GPU のシェーダ。`.qsb` は変換済みのもの (※) |
| `directwritetextrenderer` | `DirectWriteTextRenderer`: DirectWrite の描画エンジン (Windows だけでビルドする) |

※ GPU の描画エンジンのファイルです。CMake のオプション `IGUSA_RHI_RENDERER` が `OFF` のときはビルドしません。

### `src/igusa/search/`

| ファイル | 内容 |
|---|---|
| `itextsearch.h` | `ITextSearch`: 検索のインタフェース。検索の条件と結果の型 |
| `regextextsearch` | `RegexTextSearch`: 正規表現による検索 |
| `searchjob` | `SearchJob`: 別スレッドでの非同期の検索 |

### `src/igusa/editor/`

| ファイル | 内容 |
|---|---|
| `textdocument` | `TextDocument`: 複数のエディタで共有できる文書 (テキスト・履歴・装飾) |
| `texteditorengine` | `TextEditorEngine`: 装飾のないエディタ。ほかのエディタの基底 |
| `styledtexteditor` | `StyledTextEditor`: 文字の装飾 |
| `compoundtexteditor` | `CompoundTextEditor`: 行の中のオブジェクトと、行ごとの高さ |
| `markdowneditor` | `MarkdownEditor`: Markdown の装飾 |
| `editorinput` | `EditorInput`: キーとマウスの入力を、エディタの操作に変換する |
| `editorsearch` | `EditorSearch`: 次を検索・全置換などの操作 |

### `examples/`

ウィンドウは `EditorWindow` → `StyledWindow` → `CompoundWindow` → `MarkdownWindow` の順に継承するので、後のアプリは、前のアプリのフォルダも使います。

| ファイル | 内容 |
|---|---|
| `plain_editor/`・`styled_editor/`・`compound_editor/`・`markdown_editor/` の `main.cpp` | アプリごとの `main()`。ウィンドウを選んで起動するだけ |
| 同じフォルダの `icon.*` | アプリごとのアイコン。元の図は `icon.svg` で、`png` (ウィンドウ)・`ico` (Windows)・`icns` (macOS) はそこから作ってある。`markdown_editor/` の絵柄は [Markdown Mark](https://github.com/dcurtis/markdown-mark) (CC0) を参考にした |
| `common/editorapp` | 起動の共通部分 (コマンドラインの引数) |
| `common/editorwindow` | `EditorWindow`: ウィンドウの共通部分。メニュー、読み込みと保存、画面の分割、16進エディタとの切り替え |
| `common/searchbar` | `SearchBar`: 検索バー |
| `common/colordialog` | `ColorDialog`: 色の設定 |
| `common/hexdocument` | `HexDocument`: 編集するバイト列の写しと Undo |
| `common/hexview` | `HexView`: 16進の表示と入力 |
| `styled_editor/styledwindow` | `StyledWindow`: 文字の装飾のメニュー |
| `styled_editor/cpphighlighter` | `CppHighlighter`: C++ のシンタックスハイライトの見本 |
| `compound_editor/compoundwindow` | `CompoundWindow`: 画像を入れるメニュー |
| `markdown_editor/markdownwindow` | `MarkdownWindow`: Markdown のメニュー |

### `tests/`

| ファイル | 内容 | 項目 (`--self-test` の引数) |
|---|---|---|
| `main.cpp` | `text_editor_test` の `main()` | |
| `selftest` | 項目の一覧と実行。バッファ・読み書き・履歴のテスト | `buffer`・`linebreaks`・`edits`・`thread`・`io`・`history` |
| `tester.h` | 結果を数える `Tester` と、`CHECK` マクロ | |
| `encodedtest.cpp` | 元の文字コードのまま保持するバッファ | `encoded` |
| `mappedtest.cpp` | 巨大ファイル用のバッファ | `mapped` |
| `viewtest.cpp` | 折り返しと表示 | `wrap`・`view` |
| `inputtest.cpp` | キー・マウス・IME の入力 | `input` |
| `searchtest.cpp` | 検索と置換 | `search` |
| `styletest.cpp` | 装飾とシンタックスハイライト | `style` |
| `objecttest.cpp` | 行の中のオブジェクトと、行の高さ | `objects` |
| `markdowntest.cpp` | Markdown の装飾 | `markdown` |
| `documenttest.cpp` | 1つの文書を複数のエディタに表示する | `document` |
| `hextest.cpp` | 16進エディタ | `hex` |
| `appstest.cpp` | 4つのアプリのウィンドウ | `apps` |
| `rhitest.cpp` | GPU の描画エンジン (`IGUSA_RHI_RENDERER` が `ON` のときだけ) | `gpu` |
| `directwritetest.cpp` | DirectWrite の描画エンジン (Windows だけ) | `directwrite`・`rendererspeed` |

速さを測る項目 `speed` は、複数のファイルの測定をまとめて実行します。
