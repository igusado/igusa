# Igusa ガイド

Qt で使える、独自実装のテキストエディタのウィジェットです。設計の考え方と全体の構成、エディタとテキストバッファの種類、
アプリへの組み込み方を説明します。

- [設計の考え方](#設計の考え方)
- [全体の構成](#全体の構成)
- [エディタの種類](#エディタの種類)
- [テキストバッファの種類](#テキストバッファの種類)
- [導入方法](#導入方法)
- [使い方](#使い方)
- [制限](#制限)

関連する文書: [ファイル構成](file-structure.md)、[クラスの階層図](class-hierarchy.md)

## 設計の考え方

**車輪の再発明かもしれないことは気にせず、独自の実装で自由に作っています。**
`QTextEdit` や `QPlainTextEdit` からは派生せず、`QWidget` の上にフルスクラッチで作っています。
配布ライセンスは、MIT Licenseです。

**必要な機能だけのエディタを選べます。**
装飾のないエディタを基底に、文字の装飾、行の中のオブジェクト、Markdown と、継承で機能を1段ずつ加えています。

**部品はインタフェースで分け、入れ替えられるようにします。**
テキストの保持、折り返し、装飾、描画、検索は、それぞれインタフェースと実装に分かれています。
描画エンジンを DirectWrite に替えたり、巨大なファイル用のバッファを使ったりしても、エディタの使い方は変わりません。

**テキストは UTF-8、位置はバイトで表します。**
インタフェースを通るテキストはすべて UTF-8 で、位置は先頭からのバイト数 (`TextOffset`) です。
元の文字コードのまま保持するバッファも、外からは UTF-8 に見えます。行と桁には、変換関数があります。

**ファイルの内容を、勝手に変えないようにします。**
改行 (LF・CRLF・CR) は混在していてもそのまま保ちます。不正なバイトや、保存先の文字コードで表せない文字があるときは、
黙って置き換えずにエラーにします。保存は新しいファイルに書いてから置き換えるので、途中で失敗しても元のファイルは残ります。

**文書と表示を分けます。**
テキスト・Undo の履歴・装飾は文書が持ち、カーソルやスクロールはエディタが持ちます。
1つの文書を複数のエディタに表示して、別の箇所を見ながら編集もできます。

**時間のかかる処理で、操作を止めないようにします。**
バッファのスナップショットは処理コストをかけずに取れて、別のスレッドから読めます。検索は別スレッドで動き、途中で取り消せます。
シンタックスハイライトは、合間に少しずつ進めます。

**日本語を最初から考えます。**
IME での変換中の文字は、折り返しも含めて、カーソルの位置にインラインで表示します。
簡単な禁則処理、和文の単語の区切り、Shift_JIS などの文字コードにも対応しています。

## 全体の構成

エディタのウィジェットは、文書 (`TextDocument`) を表示します。文書は、複数のエディタで共有できます。

```mermaid
flowchart TD
    editor["TextEditorEngine<br>ウィジェット"]
    document["TextDocument<br>文書"]
    input["EditorInput<br>キー・マウス・IME の入力"]
    history["EditHistory<br>Undo/Redo"]
    buffer["ITextBuffer<br>テキスト"]
    linemap["ILineMap<br>折り返し"]
    decorations["ITextDecorations<br>装飾とオブジェクト"]
    renderer["ITextRenderer<br>描画と文字の幅"]
    search["EditorSearch<br>検索と置換"]
    io["ITextIo<br>ファイルの読み書き"]
    editor --- input
    editor --- linemap
    editor --- renderer
    editor ===|共有できる| document
    document --- history
    document --- buffer
    document --- decorations
    search -.-> editor
    io -.-> buffer
```

実線は1つずつ持つ部品、点線は外から組み合わせて使うものです。テキストの編集は `EditHistory` を通して行います。

| 部品 | 役割 | 用意している実装 |
|---|---|---|
| `TextDocument` | 文書。テキスト・履歴・装飾をまとめて持つ | |
| `ITextBuffer` | テキストの保持と編集、スナップショット | `Utf8MemoryBuffer`・`EncodedMemoryBuffer`・`MappedFileBuffer` |
| `EditHistory` | Undo/Redo。編集はすべてここを通す | |
| `ILineMap` | 表示上の改行 | `UnwrappedLineMap`・`PixelLineMap`・`CharacterLineMap` |
| `ITextDecorations` | 文字の装飾と、行の中のオブジェクト | エディタの種類ごとに1つ |
| `ITextRenderer` | 描画と、文字の幅の測定 | `QtTextRenderer`・`DirectWriteTextRenderer`・`RhiTextRenderer` |
| `EditorInput` | 入力をエディタの操作に変換 | 派生して入れ替えられる |
| `ITextSearch` | 検索 | `RegexTextSearch` |
| `ITextIo` | 読み込みと保存 | `TextFileIo` |

### 1文字入力したときの流れ

```mermaid
sequenceDiagram
    participant I as EditorInput
    participant E as TextEditorEngine
    participant H as EditHistory
    participant B as ITextBuffer
    participant T as TextDocument
    participant D as ITextDecorations
    participant L as ILineMap
    participant R as ITextRenderer
    I->>E: insertText()
    E->>H: replace()
    H->>B: replace()
    B-->>T: 変更の通知
    T->>D: 装飾の位置を更新
    T->>E: 表示しているすべてのエディタへ
    E->>L: 変わった所の折り返しを更新
    E->>R: 見えている行だけを描画
```

バッファの変更は、編集の方法によらず通知で伝わります。Undo や置換でも、装飾・折り返し・表示は同じ仕組みで更新されます。

### テキストの持ち方

オンメモリのバッファは、テキストを1本の配列ではなく、断片を平衡木でつないだピーステーブルで持ちます。
編集は断片のつなぎ替えなので、テキスト全体を動かしません。木は書き換えずに新しく作るので、
スナップショットは木の根を覚えておくだけでよく、編集を続けながら別のスレッドで検索や保存ができます。

## エディタの種類

下へ行くほど機能が増えます。上のエディタの機能は、すべてそのまま使えます。

| クラス | 加わる機能 | 向いている用途 |
|---|---|---|
| `TextEditorEngine` | 編集、Undo、折り返し、行番号、IME、検索 | テキストの入力欄、ログの表示 |
| `StyledTextEditor` | 文字色・背景色・太字・斜体・下線・取り消し線、シンタックスハイライト | ソースコードや設定ファイル |
| `CompoundTextEditor` | 行の中のオブジェクト、行ごとに違う高さ | 画像や図の混ざったテキスト |
| `MarkdownEditor` | Markdown の装飾と、記号を付ける操作 | 文書やメモ |

### `TextEditorEngine`

![TextEditorEngine](images/plain.png)

装飾を持たない、最もシンプルなエディタです。空白・タブ・改行の記号、カーソルの形、色、行間などは `RenderOptions` で変えます。
折り返しは、なし・ウィジェットの幅やピクセル数・文字数から選べます。

### `StyledTextEditor`

![StyledTextEditor](images/styled.png)

装飾には2種類あり、重ねて使えます。

- **シンタックスハイライト**: `ISyntaxHighlighter` を実装して渡します。テキストの内容から決まり、編集に合わせて更新されます
- **範囲を指定した装飾**: `setStyle()`・`addStyle()` で付けます。編集に合わせて位置が動きます

付けられるのは、文字色・背景色・太字・斜体・下線・取り消し線・波線です。波線は文字と別の色にできます (`waveUnderline`)。
文字の大きさと行間は、テキスト全体で同じです。装飾で文字の幅は変わりません。装飾の変更は Undo の対象になりませんが、
消した文字の装飾は、Undo で文字と一緒に戻ります。

### `CompoundTextEditor`

![CompoundTextEditor](images/compound.png)

文字とオブジェクトが混在するテキストのエディタです。画像 (`ImageObject`) のほか、`IInlineObject` を実装した任意のものを
行の中に置けます。オブジェクトは1文字として扱われ、移動・選択・削除・Undo は文字と同じように働きます。

テキストとして保存すると、オブジェクトの位置には代わりの文字 (U+FFFC) だけが残ります。オブジェクトも保存するときは、
アプリの側で `objects()` から位置と内容を取り出して保存します。
フォントの変更や文字揃えなど、ワープロのような書式は扱いません。

### `MarkdownEditor`

![MarkdownEditor](images/markdown.png)

Markdown を装飾して表示します。テキストは Markdown のままで、`#` や `**` などの記号も薄い色で残ります。
規則は CommonMark と GitHub の拡張に合わせていますが、1行ずつ調べるので、行をまたぐ強調、下線形式の見出し、
参照形式のリンク、表には対応しません。

コードの部分 (文中のコードとコードブロック) は、`RenderOptions::codeFont` で本文と別のフォントと大きさにできます。
指定しなければ本文と同じです。見出しの中では、見出しの大きさに合わせて大きくなります。

```cpp
MarkdownEditor editor;
RenderOptions options = editor.renderOptions();
options.font = QFont("Yu Gothic UI", 11);
options.codeFont = QFont("Consolas", 11);
editor.setRenderOptions(options);
```

コードのフォントの方が高いときは、コードを含む行だけが高くなります。

## テキストバッファの種類

どのバッファも同じインタフェース (`ITextBuffer`) で使え、4つのエディタのどれとも組み合わせられます。
違うのは、読み込んだテキストの持ち方です。

| | `Utf8MemoryBuffer` (既定) | `EncodedMemoryBuffer` | `MappedFileBuffer` |
|---|---|---|---|
| 読み込んだ部分 | UTF-8 に変換してメモリに持つ | 元のバイト列のままメモリに持つ | ファイルを直接参照する |
| 入力した部分 | UTF-8 | UTF-8 (保存のときに変換) | UTF-8 (保存のときに変換) |
| 編集していない部分の保存 | 変換し直す | **元のバイト列のまま** | **元のバイト列のまま** |
| 読み書き | `TextFileIo` | `TextFileIo` | `MappedFileLoad`・`MappedFileSave` |
| 向いている用途 | ふつうのテキスト | UTF-8 以外の文字コードで、元のファイルを正確に保ちたいとき | メモリに載せたくない巨大なファイル |

**選び方**

- 迷ったら `Utf8MemoryBuffer` を選びます。読み書きのたびの変換がなく、仕組みも最も単純です
- Shift_JIS などでは、同じ文字に複数のコードがあることがあります。UTF-8 に変換してから戻すと、編集していない部分のバイト列が
  変わる場合があります。それを避けたいときは `EncodedMemoryBuffer` を選びます
- 巨大なファイルには `MappedFileBuffer` を使います。読み込みと保存を別スレッドで動かして、進み具合の表示と取り消しができます

**知っておくこと**

- 「元のバイト列のまま」になるのは、読み込んだときと同じ文字コードで保存するときです
- ISO-2022-JP のように、エスケープシーケンスで文字集合を切り替える文字コードにも対応しています。
  ISO-2022-JP-2 や ISO-2022-KR など、対応していない文字コードは、UTF-8 に変換して持ちます
- `MappedFileBuffer` でも、折り返し・シンタックスハイライト・全置換などは、行数に比例したメモリと時間を使います。
  改行のない巨大な1行は扱えません
- `MappedFileBuffer` で開いている間は、Windows ではできる限り、他のプログラムからの書き込みを禁止します

## 導入方法

### 必要なもの

- C++17 のコンパイラ
- CMake 3.21 以降
- Qt 6.7 以降 (Widgets)。Shift_JIS などの Unicode 以外の文字コードを使うには、ICU に対応した Qt が必要です。
  macOS では OS の変換機能を使うので、ICU のない Qt (公式のインストーラ版など) でもかまいません
  (EUC-JP と ISO-2022-JP-1 の補助漢字だけは、そのときは使えません)

Windows (Visual Studio 2022、Qt 6.12.1) で開発と確認をしています。Linux と macOS では、実機でビルドして、
アプリの動作を確認しています。

### 動作確認用のアプリで試す

エディタの種類ごとに、機能を一通り試せるアプリがあります。

```bat
set "QT_DIR=C:\Qt\6.12.1\msvc2022_64"
build_release.bat
build\Release\markdown_editor_example.exe
```

Linux と macOS でも、アプリは同じ `build/Release/` にできます。

```sh
sh ./build_release.sh
./build/Release/markdown_editor_example            # Linux
open ./build/Release/markdown_editor_example.app   # macOS
```

Qt の場所は環境変数 `QT_DIR` で、CMake の場所は `CMAKE_EXE` (実行ファイルのフルパス) で指定します。
上の `QT_DIR` は例なので、自分の環境に合わせてください。CMake が PATH にあれば `CMAKE_EXE` は要らず、
CMake が自分で見つけられる Qt (Linux のシステムの Qt など) なら `QT_DIR` も要りません。
`QT_DIR` を使うのは最初の構成のときだけで、`build` フォルダができた後は見ません。

### 自分のアプリに組み込む

このリポジトリを自分のプロジェクトのフォルダに置き (次の例では `external/igusa`)、
`igusa` をリンクします。インクルードパスと Qt の設定も、一緒に引き継がれます。

```cmake
cmake_minimum_required(VERSION 3.21)
project(my_app LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# EXCLUDE_FROM_ALL を付けると、動作確認用のアプリと自己テストはビルドしない
add_subdirectory(external/igusa EXCLUDE_FROM_ALL)

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE igusa)
```

構成のときに Qt の場所を指定します。

```bat
cmake -S . -B build -DCMAKE_PREFIX_PATH=C:\Qt\6.12.1\msvc2022_64
cmake --build build
```

## 使い方

クラスはすべて名前空間 `igusado::igusa` にあります。以下の例では `using namespace igusado::igusa;` を省いています。

### 最初の一歩

`main.cpp` をこのようにすると、行番号の付いたエディタが表示されます。

```cpp
#include <igusado/igusa/editor/texteditorengine.h>

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    igusado::igusa::TextEditorEngine editor;
    editor.buffer().assign("こんにちは。\nここに入力できます。\n");
    editor.history().markSaved();
    editor.resize(800, 600);
    editor.show();

    return app.exec();
}
```

ふつうの `QWidget` なので、レイアウトに入れたり、`QMainWindow` の中央に置いたりできます。

`buffer().assign()` は全体を入れ替え、Undo の履歴も消します。最初の内容を入れるときに使います。
`markSaved()` は今の状態を「保存済み」とします。その後の変更の有無は `history().isModified()` で分かります。

### 表示の設定

```cpp
RenderOptions options = editor.renderOptions();
options.font = QFont("Consolas", 12);
options.extraLineSpacing = 4;
options.showLineNumbers = true;
options.showSpaces = true;            // 半角の空白
options.showFullWidthSpaces = true;   // 全角の空白
options.showTabs = true;
options.tabMark = TabMark::Stretch;   // タブの幅に伸ばす。ほかに Center (既定)・Left・Right
options.showLineBreaks = true;
options.distinguishLineBreaks = true; // LF は ↓、CR+LF は ↵、CR は ←
options.showControlCharacters = true;  // そのほかの制御文字。^A や <85> の形 (既定でオン)
options.showEndOfFile = true;         // テキストの最後の [EOF]
options.caretShape = CaretShape::Line;
options.highlightCaretLine = true;    // カーソルのある行の背景色。色は caretLineColor
options.highlightCaretLineNumber = true; // 行番号の欄にも付ける
options.wrapGuide = GuideShape::Line; // 折り返しの目安 (「目安の表示」を参照)
options.tabGuide = GuideShape::Area;  // タブ位置の目安
options.showLineGuide = true;         // マウスで行番号を指した行に、下線を引く (「行番号の欄」を参照)
editor.setRenderOptions(options);

WrapSettings wrap;
wrap.mode = WrapMode::Pixels; // ウィジェットの幅で折り返す
editor.setWrapSettings(wrap);
```

フォントを指定しなければ、システムの等幅フォントを、11ポイント (macOS では13ポイント) 以上の大きさで使います。

行の高さは、選んだフォントの行間に、日本語の文字が収まるように決まり、すべての行で同じになります。
`extraLineSpacing` はそこに加えるピクセル数で、負の値にすると詰まります。

色も `RenderOptions` で変えます。指定しない色は、パレットの色と、ほかの色から決まります。

```cpp
RenderOptions options = editor.renderOptions();
options.textColor = QColor(220, 220, 220);
options.backgroundColor = QColor(30, 30, 30);
options.selectedTextColor = Qt::white; // 選択範囲の文字
options.selectionColor = QColor(38, 79, 120);
options.markColor = QColor(120, 160, 120); // 空白・改行・制御文字などの記号
options.markBackgroundColor = QColor(45, 50, 45); // 指定しなければ塗らない
options.caretColor = QColor(255, 200, 0);
options.lineNumberColor = QColor(130, 130, 130);
options.lineNumberBackgroundColor = QColor(40, 40, 40);
options.caretLineColor = QColor(45, 45, 60);
options.caretLineNumberColor = QColor(60, 60, 90); // 行番号の欄。指定しなければ caretLineColor
options.lineGuideColor = QColor(255, 140, 0);      // 行番号を指した行の下線
options.lineGuideNumberColor = QColor(90, 60, 20); // その行番号の欄の背景
options.wrapGuideLineColor = QColor(120, 70, 70);  // 折り返しの目安の縦線
options.wrapGuideAreaColor = QColor(50, 35, 35);   // 越えた部分の背景
options.tabGuideLineColor = QColor(60, 60, 60);    // タブ位置の目安の縦線
options.tabGuideAreaColor = QColor(36, 36, 36);    // その背景
editor.setRenderOptions(options);
```

`MarkdownEditor` は、テーマを指定していなければ、背景の明るさに合うものを選びます。

### 目安の表示

折り返しの位置とタブ位置の目安を、テキストの後ろに縦線か背景の色で示せます。既定はどちらもオフです。

```cpp
RenderOptions options = editor.renderOptions();
options.wrapGuide = GuideShape::Line;              // None (既定)・Line (縦線)・Area (越えた部分の背景)
options.wrapGuideUnit = GuideUnit::Characters;     // 半角の文字数。ほかに FullWidthCharacters (全角)・Pixels
options.wrapGuideCharacters = 80;                  // 文字数。Pixels のときは wrapGuidePixels
options.wrapGuideLineStyle = GuideLineStyle::Dash; // Solid (既定)・Dash・Dot・DashDot

options.tabGuide = GuideShape::Area;               // None (既定)・Line (縦線)・Area (1つおきの背景)
options.tabGuideAreas = TabGuideAreas::Even;       // 背景を付ける位置。Odd (既定) なら行頭から
options.tabGuideLineStyle = GuideLineStyle::Dot;   // Line のときの線の種類
options.tabGuideCount = 4;                         // 行頭から4番目のタブ位置まで。0 (既定) なら制限なし
editor.setRenderOptions(options);
```

- 折り返しの目安の位置は、`font` の半角か全角の空白の幅に、文字数を掛けて決まります。
  全角の幅はフォントによって違い、半角のちょうど2倍とは限りません
- タブ位置は、半角の空白の幅と `tabColumns` で決まります。`tabGuideCount` は、縦線ではその数の線、
  背景ではその数のタブの範囲までを対象にします (その中の奇数番目か偶数番目に付きます)
- 位置は本文のフォントだけで決まります。
  コード用のフォントで表示した部分や、大きさを変えた見出しとは合わないことがあります
- テキストは折り返しません。実際に折り返すには `setWrapSettings()` を使います。
  `WrapMode::Characters` は全角も1文字と数えるので、全角と半角が混ざると目安の位置とは合いません
- 横にスクロールすると、テキストと一緒に動きます

### 行番号の欄

行番号の欄では、マウスで行を選べます。設定は要りません。

| 操作 | 選ばれる範囲 |
|---|---|
| クリック | その行の全体 (改行を含む) |
| Shift+クリック | 選択範囲の行 (なければカーソルのある行) のうち、クリックした行から一番遠い行から、クリックした行まで |
| ドラッグ | 押した行から、マウスのある行まで |

折り返した行は、どの表示行の横でも行全体になります。行を選ぶと、カーソルは次の行の先頭に移ります。

`RenderOptions::showLineGuide` をオンにすると (既定はオフ)、マウスが行番号の欄にある間、行番号とテキストの対応が分かりやすくなります。

- その行の行番号の背景が `lineGuideNumberColor` になります。折り返した行では、すべての表示行に付きます
- テキストの下に、右端まで `lineGuideColor` の線を引きます。空の行にも引きます。折り返した行では、最後の表示行の下になります
- 行番号を表示していないとき (`showLineNumbers` がオフ) は働きません

### ファイルの読み書き

```cpp
// #include <igusado/igusa/io/textfileio.h>

// 文字コードと改行の種類は自動で判定する
TextIoResult loaded = TextFileIo(path).load(editor.buffer());
if (!loaded.ok())
    return false; // バッファは変わっていない。理由は loaded.status

editor.setLineEnding(loaded.format.lineEnding); // 新しく入力する改行
editor.history().markSaved();

// loaded.format を渡すと、元の文字コードと BOM のまま保存する
TextIoResult saved = TextFileIo(path).save(editor.buffer(), loaded.format);
if (!saved.ok())
    return false; // 元のファイルは残っている

editor.history().markSaved();
return true;
```

文字コードは BOM → 正しい UTF-8 → Shift_JIS の順に判定します。ほかの文字コードは、`TextLoadOptions` の `encoding` で指定します。
保存先の文字コードで表せない文字があると、`TextIoStatus::EncodeFailed` になります。

バイト列を1文字ずつ調べるには、`TextEncoding` を使います。ファイルの中身をバイト単位で表示するときなどに使うもので、
ふつうの読み書きには要りません。

```cpp
// #include <igusado/igusa/io/textencoding.h>

const auto encoding = TextEncoding::find("Shift_JIS"); // 対応していなければ std::nullopt
const auto range = encoding->encode(editor.buffer(), 0, editor.buffer().size());
if (!range)
    return false; // この文字コードで表せない文字がある

int state = range->startState;
for (std::size_t at = 0; at < range->bytes.size();) {
    const TextEncoding::Character c = encoding->characterAt(range->bytes, at, state);
    qInfo("%zu: %zu バイト %s", at, c.length, c.text.c_str());
    at += c.length;
}
return true;
```

16進エディタでの使い方は、`examples/common/hexdocument.cpp` にあります。

### 編集と Undo

位置は UTF-8 のバイト数で表します。行と桁 (0 から数え、桁もバイト数) からは `offsetAt()` で求めます。

```cpp
// カーソルの位置に入れる (選択していれば置き換える)
editor.insertText("追加するテキスト");

// 位置を指定して編集する。2行目の先頭に入れる
const TextOffset offset = editor.buffer().offsetAt({1, 0});
editor.history().replace(offset, 0, "// ");

// 複数の編集を、1回の Undo にまとめる。後ろの行から変えると、前の行の位置がずれない
{
    const EditGroup group(editor.history());
    for (std::int64_t line = editor.buffer().lineCount() - 1; line >= 0; --line)
        editor.history().replace(editor.buffer().lineStart(line), 0, "> ");
}
editor.undo(); // 全部の行が元に戻る
```

**編集は、必ずエディタか `history()` を通してください。** `buffer()` を直接編集すると、位置が合わなくなるので、Undo の履歴が消えます。

変更を知るには、シグナルを使います。

```cpp
QObject::connect(&editor, &TextEditorEngine::textChanged, &editor, [&editor] {
    editor.window()->setWindowModified(editor.history().isModified());
});
```

### 検索と置換

`EditorSearch` は別スレッドで検索し、結果をシグナルで知らせます。見つかった所は選択され、一致する箇所はすべて強調表示されます (`setHighlightEnabled(false)` で、強調表示だけを止められます)。

```cpp
// #include <igusado/igusa/editor/editorsearch.h>

auto *search = new EditorSearch(editor); // エディタと一緒に破棄される
QObject::connect(search, &EditorSearch::notFound, [] { qInfo("見つかりません"); });
QObject::connect(search, &EditorSearch::replaced, [](qint64 count) {
    qInfo("%lld 件を置き換えました", static_cast<long long>(count));
});

SearchQuery query;
query.pattern = "(\\w+)@example\\.com";
query.regex = true;
search->setQuery(query);

search->findNext();
```

すべて置き換えるには `replaceAll()` を呼びます。`$1` などで、一致した部分を使えます。1回の Undo で戻せます。

```cpp
search->replaceAll("$1@example.org");
```

### 装飾とシンタックスハイライト

規則は、1行ずつ調べるクラスとして作ります。`#` から行末までを、コメントとして表示する例です。

```cpp
// #include <igusado/igusa/decoration/isyntaxhighlighter.h>

class CommentHighlighter final : public ISyntaxHighlighter
{
public:
    int highlight(std::string_view line, int, std::vector<Token> &tokens) const override
    {
        const std::size_t at = line.find('#');
        if (at != std::string_view::npos) {
            TextStyle style;
            style.color = QColor(0, 120, 0);
            style.italic = true;
            tokens.push_back({at, line.size() - at, style});
        }
        return 0; // 次の行に渡す状態。複数行のコメントなどに使う
    }
};
```

```cpp
// #include <igusado/igusa/editor/styledtexteditor.h>

StyledTextEditor editor;
editor.setHighlighter(std::make_shared<CommentHighlighter>());

// 範囲を指定した装飾。先頭から5バイトに背景色を付ける
editor.buffer().assign("hello world # comment\n");
TextStyle marker;
marker.background = QColor(255, 240, 150);
editor.addStyle({0, 5}, marker);

// 誤りの表示などに使う波線。色を設定すると引かれる
TextStyle error;
error.waveUnderline = Qt::red;
editor.addStyle({6, 5}, error);
```

### 画像やオブジェクトを入れる

画像は `ImageObject` で入れます。独自の表示をするものは、`IInlineObject` を実装します。

```cpp
// #include <igusado/igusa/decoration/inlineobjects.h>

class ProgressObject final : public IInlineObject
{
public:
    explicit ProgressObject(double value) : m_value(value) {}

    QSizeF size() const override { return {120, 14}; }
    void paint(QPainter &painter, const QRectF &rect, const QPalette &palette) const override
    {
        painter.fillRect(rect, palette.color(QPalette::Mid));
        painter.fillRect(QRectF(rect.topLeft(), QSizeF(rect.width() * m_value, rect.height())),
                         palette.color(QPalette::Highlight));
    }

private:
    double m_value;
};
```

```cpp
// #include <igusado/igusa/editor/compoundtexteditor.h>

CompoundTextEditor editor;
editor.insertText("進み具合: ");
editor.insertObject(std::make_shared<ProgressObject>(0.7));
editor.insertText("\n画像: ");
editor.insertObject(std::make_shared<ImageObject>(image, QSizeF(160, 90)));
```

### Markdown

```cpp
// #include <igusado/igusa/editor/markdowneditor.h>

MarkdownEditor editor;
editor.buffer().assign("見出し\n\n強調する単語\n");

editor.setSelection({0, 0});
editor.setHeadingLevel(1); // カーソルのある行を見出しにする

editor.setSelection({editor.buffer().lineStart(2), editor.buffer().lineEnd(2)});
editor.toggleBold(); // 選択範囲を ** で囲む。もう一度呼ぶと外す
```

### テキストバッファを選ぶ

バッファは、エディタを作るときに渡します。後からは変えられません。

```cpp
// #include <igusado/igusa/buffer/encodedmemorybuffer.h>
// #include <igusado/igusa/render/qttextrenderer.h>

TextEditorEngine editor(std::make_unique<EncodedMemoryBuffer>(),
                        std::make_unique<QtTextRenderer>());
```

ほかの3つのエディタも、同じ引数で作れます。`MappedFileBuffer` は、専用のクラスで読み書きします。

```cpp
// #include <igusado/igusa/buffer/mappedfilebuffer.h>
// #include <igusado/igusa/io/mappedfileio.h>
// #include <igusado/igusa/render/qttextrenderer.h>

auto owned = std::make_unique<MappedFileBuffer>();
MappedFileBuffer &buffer = *owned;
TextEditorEngine editor(std::move(owned), std::make_unique<QtTextRenderer>());

MappedFileLoad loader(path);
const TextIoResult loaded = loader.run(); // 時間がかかる。別のスレッドで呼んでもよい
if (!loaded.ok())
    return false;
loader.finish(buffer); // エディタのスレッドで呼ぶ
editor.history().markSaved();

MappedFileSave saver(buffer, path, loaded.format); // 開いているファイルにも上書きできる
const TextIoResult saved = saver.run(); // 別のスレッドで呼んでもよい。その間も編集できる
saver.finish(); // 失敗したときも呼ぶ
return saved.ok();
```

`run()` に `CancelToken` と進み具合を受け取る関数を渡すと、途中での取り消しと、進み具合の表示ができます。
別スレッドで動かす例は、`examples/common/editorwindow.cpp` の `runWithProgress()` にあります。
開いた後に、ほかのプログラムがファイルを変えたかどうかは、`buffer.isFileChanged()` で分かります。

### 1つの文書を複数のエディタに表示する

![画面を分割して、同じ文書の別の箇所を表示した例](images/split.png)

ほかのエディタの `document()` を渡すと、同じ文書を表示します。片方での編集は、もう片方にもすぐに反映されます。

```cpp
// #include <igusado/igusa/editor/styledtexteditor.h>
// #include <QSplitter>

QSplitter splitter;
auto *first = new StyledTextEditor;
auto *second = new StyledTextEditor(first->document());
splitter.addWidget(first);
splitter.addWidget(second);

first->insertText("どちらで編集しても、両方に反映されます。\n");
second->setReadOnly(true); // 片方を参照専用にすることもできる
```

| 文書で共通 | エディタごと |
|---|---|
| テキスト、Undo の履歴、保存済みかどうか | カーソルと選択範囲、スクロールの位置 |
| 装飾、行の中のオブジェクト、シンタックスハイライトの規則 | 折り返し、フォントなどの表示の設定、描画エンジン |
| 新しく入力する改行の種類 | 読み取り専用かどうか、検索の強調表示 |

- 上の方で行が増減しても、もう片方のカーソルと見えている位置は、同じテキストを指したままになります
- Undo の履歴は、文書に1つです。どちらから実行しても、最後の編集から順に戻り、実行した側のカーソルが編集した所へ移ります
- 文書は、表示しているエディタがすべてなくなるまで残ります。エディタはどの順番で消してもかまいません
- `history()` を直接使って編集するときは、先に `makeCurrent()` を呼びます。編集の後のカーソルの移動が、そのエディタのものになります
- 種類の違うエディタで表示することもできます。そのエディタが対応している装飾だけが表示されます

### GPU で描画する

```cpp
// #include <igusado/igusa/render/rhitextrenderer.h>

editor.setRenderer(std::make_unique<RhiTextRenderer>());
```

4K などの大きな画面で、なめらかにスクロールできます。文字の位置と折り返しは、既定の描画エンジンと同じです。
Windows では Direct3D、macOS では Metal、そのほかでは OpenGL を使います。GPU を使えない環境では、既定の描画に戻ります。

- メモリの使用量は、小さな文書でも数十 MB 増えます
- 同じウィンドウの中で、普通のウィジェットを頻繁に描き直すと、大きな画面では遅くなります
- Qt の非公開ヘッダ (`GuiPrivate`) が必要です。使わないときや、Qt の版を上げてビルドできなくなったときは、CMake の構成で `-DIGUSA_RHI_RENDERER=OFF` を付けると外せます。組み込んだビルドでは、`IGUSA_RHI_RENDERER` が定義されます
- Linux では、`GuiPrivate` を使うのに xkbcommon の開発用ファイルも必要です (Debian・Ubuntu では `libxkbcommon-dev`、Fedora では `libxkbcommon-devel`)。配布版の Qt では、非公開ヘッダも別のパッケージに分かれていることが多いです (`qt6-base-private-dev`、`qt6-qtbase-private-devel`)

### DirectWrite で描画する (Windows)

```cpp
// #include <igusado/igusa/render/directwritetextrenderer.h>

if (auto renderer = DirectWriteTextRenderer::create()) // 使えない環境では nullptr
    editor.setRenderer(std::move(renderer));
```

表示の設定は引き継がれます。文字の幅をピクセルに丸めないので、Qt の描画とは折り返しの位置が少し違うことがあります。

### キーの操作を変える

`Tab` でタブ文字の代わりに空白を入れるには、`editor.setTabExpanded(true)` を呼びます。次のタブ位置までの空白が入ります。
`editor.setAutoIndent(true)` を呼ぶと、改行したときに、元の行の行頭の空白とタブを、新しい行の行頭にも入れます。
複数の行を選択しているときは、`Tab` と `Shift+Tab` で字下げを増減します。プログラムからは `indent()` と `unindent()` を呼びます
(選択がなければカーソルの行に働きます)。`setTabExpanded(true)` なら、行ごとに次か前のタブ位置にそろえます。

そのほかのキーは、`EditorInput` を派生して、変えたいものだけを処理します。`Shift+Enter` で Markdown の改行 (行末に空白2つ) を
入れる例です。

```cpp
// #include <igusado/igusa/editor/editorinput.h>

class MarkdownBreak : public EditorInput
{
public:
    using EditorInput::EditorInput;

    bool keyPress(QKeyEvent &event) override
    {
        if (event.key() == Qt::Key_Return && event.modifiers() == Qt::ShiftModifier) {
            editor().insertText("  \n");
            return true;
        }
        return EditorInput::keyPress(event);
    }
};
```

```cpp
editor.setInputHandler(std::make_unique<MarkdownBreak>(editor));
```

### さらに詳しく

- 関数ごとの説明は、公開ヘッダーのコメント (英語) にあります。公開ヘッダーは `include/igusado/igusa/` にあります。その中の `detail/` と、`@internal` の付いたものは内部用で、予告なく変わるので、使わないでください
- メニューや検索バーを含む実際の使い方は、動作確認用のアプリ (`examples/`) が参考になります

## 制限

- アラビア語など、右から左に書く言語には対応していません
- `CompoundTextEditor` のオブジェクトと、範囲を指定した装飾は、テキストファイルには保存されません
- 正規表現は `QRegularExpression` (PCRE) を使います。複雑すぎるものは、途中で打ち切られてエラーになります
- DirectWrite の描画エンジンで使えるのは、Windows に登録されたフォントだけです
