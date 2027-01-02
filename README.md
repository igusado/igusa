# Igusa (イ草)

Igusa は、Qt 6 (6.7 以降) で使える、テキストエディタのWidgetです。外部依存をおさえた作りで、必要な外部のライブラリは Qt だけです。
名前は、畳表を作るのに使われる単子葉植物イグサ科イグサ属の多年草植物のイ草(イグサ、藺草、井草、Juncus decipiens)から来ています。

![MarkdownEditor の表示例](docs/images/markdown.png)

## 特徴

- **4種類のエディタWidget**: 装飾なし、シンタックスハイライト、画像などのオブジェクトの混在、Markdown エディタWidgetが用意されています
- **日本語**: IME での入力、禁則処理、Shift_JIS・EUC-JP・ISO-2022-JP などに対応しています
- **見やすい表示**: 行番号、空白や改行の記号、カーソルのある行の強調、折り返しとタブ位置の目安を、色も含めて設定できます
- **検索と置換**: 正規表現に対応した検索と置換が実装されています
- **変換は最小限**: 文字コードを自動で判定し、混在した改行もそのまま保ちます。元のバイト列のまま保持するバッファも選べます
- **巨大なファイル**: メモリに読み込まずに、ファイルを直接参照して編集することもできます
- **入れ替えられる部品**: 描画エンジン (Qt / DirectWrite / GPU)、テキストバッファ、折り返しなどを、柔軟に入れ替えられる設計です

## ビルド方法

Windows の場合、Visual Studio 2022・Qt 6・CMake を用意して、次のように実行します。`QT_DIR` は、使うコンパイラ用の Qt のフォルダ (`bin` や `lib` のある所) を示す環境変数です。

```bat
set "QT_DIR=C:\Qt\6.12.1\msvc2022_64"
build_release.bat
build\Release\markdown_editor_example.exe
```

CMake が PATH にないときは、環境変数 `CMAKE_EXE` に `cmake.exe` のフルパスを指定します。Linux と macOS 用のスクリプト (`build_release.sh`) もあります。

## Widgetの使い方

```cpp
#include <igusado/igusa/editor/texteditorengine.h>

igusado::igusa::TextEditorEngine editor;
editor.buffer().assign("こんにちは。\n");
editor.show();
```

ご自身のアプリへの組み込み方と使い方は、[ガイド](docs/guide.md) を参照してください。

## 文書

- [ガイド](docs/guide.md): 設計の考え方、全体の構成、エディタとテキストバッファの種類、導入方法、使い方
- [ファイル構成](docs/file-structure.md): フォルダとファイルの役割
- [クラスの階層図](docs/class-hierarchy.md): クラスどうしの関係
- [リリースノート](CHANGELOG.md): 版ごとの変更点
- [AGENTS.md](AGENTS.md): このライブラリを使う coding agent 向けの説明 (英語)

## ライセンス

[MIT License](LICENSE)
