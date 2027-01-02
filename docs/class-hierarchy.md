# クラスの階層図

エンジン (`include/igusado/igusa/` と `src/igusa/`、名前空間 `igusado::igusa`) と、動作確認用のアプリ (`examples/`) の主なクラスの関係です。
データだけの構造体、`.cpp` の中だけで使うクラス、自己テスト (`tests/`) のクラスは省きました。
クラスを加えたり継承を変えたりしたら、この図も直します。ファイルの配置は [ファイル構成](file-structure.md) を参照してください。

各節の「場所」は `.cpp` と内部用のヘッダーのあるフォルダです。エンジンの公開ヘッダーは、`include/igusado/igusa/` の同じ名前のフォルダにあります
(基底クラスの `PieceTextBuffer` と `TextRendererBase` は `detail/`)。

- 白い三角の実線: 継承 (矢印の先が基底クラス)
- 白い三角の点線: インタフェースの実装
- 黒いひし形: 所有 (ひし形の側が持ち主)。白いひし形は共有
- 点線の矢印: 所有せずに使う
- `interface` はインタフェース、`abstract` は共通処理を持つ基底クラス、`Qt` は Qt のクラス

## 全体の構成

テキスト・履歴・装飾は文書 (`TextDocument`) が持ち、複数のエディタで共有できます。そのほかの部品は、エディタごとに持ちます。
`interface` の部品は、実装を入れ替えられます。`EditorInput` は、派生クラスに入れ替えられます。

```mermaid
classDiagram
    class ITextBuffer { <<interface>> }
    class ITextRenderer { <<interface>> }
    class ILineMap { <<interface>> }
    class ITextDecorations { <<interface>> }
    class QObject { <<Qt>> }
    QObject <|-- TextDocument
    TextEditorEngine o-- TextDocument : 文書
    TextDocument *-- ITextBuffer : テキスト
    TextDocument *-- EditHistory : Undo/Redo
    TextDocument *-- ITextDecorations : 装飾
    TextEditorEngine *-- ILineMap : 折り返し
    TextEditorEngine *-- ITextRenderer : 描画
    TextEditorEngine *-- EditorInput : 入力
    EditHistory ..> ITextBuffer : 編集する
    EditorSearch ..> TextEditorEngine : 検索と置換
```

## エディタ

場所: `src/igusa/editor/`

下へ行くほど機能が増えます。

```mermaid
classDiagram
    class QWidget { <<Qt>> }
    class TextEditorEngine { 装飾なし }
    class StyledTextEditor { 文字の装飾 }
    class CompoundTextEditor { 行ごとの高さとオブジェクト }
    class MarkdownEditor { Markdownの装飾 }
    QWidget <|-- TextEditorEngine
    TextEditorEngine <|-- StyledTextEditor
    StyledTextEditor <|-- CompoundTextEditor
    CompoundTextEditor <|-- MarkdownEditor
    CompoundTextEditor *-- RowHeights : 行の高さ
```

## テキストバッファ

場所: `src/igusa/buffer/` (`ICharacterCodec` と `TextEncoder` は `io/`)

```mermaid
classDiagram
    class ITextReader { <<interface>> }
    class ITextBuffer { <<interface>> }
    class PieceTextBuffer { <<abstract>> }
    class ICharacterCodec { <<interface>> }
    class Utf8MemoryBuffer { UTF-8に変換して保持 }
    class EncodedMemoryBuffer { 元の文字コードのまま保持 }
    class MappedFileBuffer { ファイルを直接参照 }
    ITextReader <|-- ITextBuffer
    ITextBuffer <|.. PieceTextBuffer
    PieceTextBuffer <|-- Utf8MemoryBuffer
    PieceTextBuffer <|-- EncodedMemoryBuffer
    EncodedMemoryBuffer <|-- MappedFileBuffer
    PieceTextBuffer *-- PieceTree : 断片の木
    PieceTextBuffer *-- PieceTreeEditor : 木の編集
    PieceTree ..> ICharacterCodec : 断片の変換
    EncodedMemoryBuffer *-- TextEncoder : 入力した部分の変換
    MappedFileBuffer o-- MappedFile
```

`ICharacterCodec` の実装は `charactercodec.cpp` の中にあり、`characterCodec()` に文字コードの名前を渡して取得します。
変換表は `CharsetDecoder` (Qt か OS の変換器) の結果から作ります。`TextEncoder` も `CharsetEncoder`・`CharsetDecoder` を使います。

## ファイルの読み書き

場所: `src/igusa/io/`

保存のときは、バッファの断片を `EncodedWriter` が1つのバイト列につなげます。UTF-8 で持っている断片は `TextEncoder` で変換し、
ISO-2022-JP では、断片の継ぎ目に必要なエスケープシーケンスを補います。

```mermaid
classDiagram
    class ITextIo { <<interface>> }
    class ITextBuffer { <<interface>> }
    class ICharacterCodec { <<interface>> }
    class TextEncoding { バイト列を1文字ずつ扱う }
    ITextIo <|.. TextFileIo
    ITextIo ..> ITextBuffer : 読み書きする
    MappedFileLoad ..> MappedFileBuffer : 読み込む
    MappedFileSave ..> MappedFileBuffer : 保存する
    TextFileIo ..> EncodedWriter : 保存のとき
    MappedFileSave ..> EncodedWriter
    EncodedWriter *-- TextEncoder : UTF-8の断片の変換
    EncodedWriter ..> ICharacterCodec
    TextEncoder ..> ICharacterCodec
    TextEncoding ..> EncodedWriter : 範囲の変換
    TextEncoding ..> TextEncoder
    TextEncoding ..> ICharacterCodec
```

## 装飾と行の中のオブジェクト

場所: `src/igusa/decoration/` (`IInlineMetrics` は `layout/`)

`CompoundDecorations` は、文字の幅を変えるための `IInlineMetrics` も実装します。

```mermaid
classDiagram
    class ITextDecorations { <<interface>> }
    class IInlineMetrics { <<interface>> }
    class ISyntaxHighlighter { <<interface>> }
    class IInlineObject { <<interface>> }
    ITextDecorations <|.. NoDecorations
    ITextDecorations <|.. SyntaxDecorations
    ITextDecorations <|.. RangeDecorations
    ITextDecorations <|.. StyledDecorations
    StyledDecorations <|-- CompoundDecorations
    IInlineMetrics <|.. CompoundDecorations
    StyledDecorations *-- SyntaxDecorations
    StyledDecorations *-- RangeDecorations
    CompoundDecorations *-- InlineObjects
    InlineObjects o-- IInlineObject
    IInlineObject <|.. ImageObject
    SyntaxDecorations o-- ISyntaxHighlighter : 規則
    ISyntaxHighlighter <|.. MarkdownHighlighter
```

エディタごとに、次の装飾を使います (装飾は文書が持ち、エディタを作るときに用意します)。

| エディタ | 装飾のクラス |
|---|---|
| `TextEditorEngine` | `NoDecorations` |
| `StyledTextEditor` | `StyledDecorations` |
| `CompoundTextEditor` | `CompoundDecorations` |
| `MarkdownEditor` | `CompoundDecorations` (規則は `MarkdownHighlighter`) |

## 描画と折り返し

場所: `src/igusa/render/` と `src/igusa/layout/`

描画エンジンは文字の幅も測ります。`PixelLineMap` は同じ描画エンジンで測るので、折り返しと描画の幅が一致します。

```mermaid
classDiagram
    class ITextMeasurer { <<interface>> }
    class ITextRenderer { <<interface>> }
    class TextRendererBase { <<abstract>> }
    class ILineMap { <<interface>> }
    class WrappedLineMap { <<abstract>> }
    class DirectWriteTextRenderer { Windows専用 }
    class RhiTextRenderer { GPUで描く }
    class RhiTextSurface { QRhiWidgetの派生クラス }
    class GlyphAtlas { 文字の形を貯める }
    ITextMeasurer <|-- ITextRenderer
    ITextRenderer <|.. TextRendererBase
    TextRendererBase <|-- QtTextRenderer
    TextRendererBase <|-- DirectWriteTextRenderer
    QtTextRenderer <|-- RhiTextRenderer
    RhiTextRenderer ..> RhiTextSurface : 作る
    RhiTextSurface *-- GlyphAtlas
    ILineMap <|.. UnwrappedLineMap
    ILineMap <|.. WrappedLineMap
    WrappedLineMap <|-- CharacterLineMap
    WrappedLineMap <|-- PixelLineMap
    PixelLineMap ..> ITextMeasurer : 幅を測る
```

## 検索と入力

場所: `src/igusa/search/` (`EditorSearch` と `EditorInput` は `editor/`、`CancelToken` は `common/`)

```mermaid
classDiagram
    class QObject { <<Qt>> }
    class ITextSearch { <<interface>> }
    QObject <|-- EditorInput
    QObject <|-- EditorSearch
    QObject <|-- SearchJob
    ITextSearch <|.. RegexTextSearch
    EditorSearch *-- SearchJob : 非同期の検索
    EditorSearch o-- ITextSearch
    SearchJob ..> ITextSearch : 別スレッドで呼ぶ
    SearchJob *-- CancelToken : 取り消し
```

## 動作確認用のアプリ

場所: `examples/common/` と、アプリごとのフォルダ (`examples/styled_editor/` など)

ウィンドウは、エディタと同じ継承の形にしています。`createEditor()` を再定義して、対応するエディタを作ります。

```mermaid
classDiagram
    class QMainWindow { <<Qt>> }
    class QWidget { <<Qt>> }
    class QDialog { <<Qt>> }
    class EditorWindow { TextEditorEngineを表示 }
    class StyledWindow { StyledTextEditorを表示 }
    class CompoundWindow { CompoundTextEditorを表示 }
    class MarkdownWindow { MarkdownEditorを表示 }
    class ISyntaxHighlighter { <<interface>> }
    QMainWindow <|-- EditorWindow
    EditorWindow <|-- StyledWindow
    StyledWindow <|-- CompoundWindow
    CompoundWindow <|-- MarkdownWindow
    QWidget <|-- SearchBar
    QDialog <|-- ColorDialog
    EditorWindow *-- TextEditorEngine : 1つか2つ
    EditorWindow *-- SearchBar : 検索バー
    SearchBar ..> EditorSearch : 検索と置換
    EditorWindow ..> ColorDialog : 色の設定
    StyledWindow ..> CppHighlighter : 選んだとき
    ISyntaxHighlighter <|.. CppHighlighter
```

アプリとウィンドウの対応は、次のとおりです。

| アプリ | ウィンドウ |
|---|---|
| `plain_editor_example` | `EditorWindow` |
| `styled_editor_example` | `StyledWindow` |
| `compound_editor_example` | `CompoundWindow` |
| `markdown_editor_example` | `MarkdownWindow` |

### 16進エディタ

場所: `examples/common/`

`HexDocument` は、バッファから取り込んだバイト列の写しと、その Undo を持ちます。変わった部分は、`EditorWindow` が `EditHistory` を通してバッファに書き戻します。

```mermaid
classDiagram
    class QAbstractScrollArea { <<Qt>> }
    class ITextReader { <<interface>> }
    class TextEncoding { バイト列を1文字ずつ扱う }
    class HexView { 表示と入力 }
    class HexDocument { バイト列とUndo }
    QAbstractScrollArea <|-- HexView
    EditorWindow *-- HexView : 表示している間だけ
    HexView *-- HexDocument
    EditorWindow ..> EditHistory : 書き戻す
    HexDocument ..> ITextReader : 取り込む
    HexDocument *-- TextEncoding : 文字の区切りと変換
```
