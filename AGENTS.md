# AGENTS.md

Instructions for coding agents that **use** this library in an application.

- This file does not cover working on the library itself.
- Do not edit files in this directory. Extend it from the application by subclassing or by implementing its interfaces.

Igusa is a set of text editor widgets for Qt 6, written from scratch in C++17. The editors are plain `QWidget`s and do **not** derive from `QTextEdit` or `QPlainTextEdit`, so do not assume the API of those classes: there is no `toPlainText()`, `setPlainText()`, `textCursor()`, `QTextDocument`, `QTextCursor` or `QSyntaxHighlighter`.

The headers in `include/igusado/igusa/` are the reference for every signature. Read the header before you call something that is not shown here. `docs/` is in Japanese.

Do not include headers from `src/` or `include/igusado/igusa/detail/`, and do not use a declaration marked `@internal`. They are not part of the public API and may change without notice.

## Add it to a CMake project

Requirements: a C++17 compiler, CMake 3.21 or later, Qt 6.7 or later (Widgets).

```cmake
# EXCLUDE_FROM_ALL skips the demo applications and the self tests
add_subdirectory(external/igusa EXCLUDE_FROM_ALL)
target_link_libraries(my_app PRIVATE igusa)
```

- Include paths and Qt6::Widgets come with the target. There is no install step and no `find_package()` support.
- Include headers as `#include <igusado/igusa/editor/texteditorengine.h>`. Header names in the tables below are relative to `igusado/igusa/`.
- Everything is in the namespace `igusado::igusa`. The examples below assume `using namespace igusado::igusa;`.
- The GPU renderer is built by default and needs the private headers of Qt (`GuiPrivate`). If configuring fails because of them and the GPU renderer is not needed, set `-DIGUSA_RHI_RENDERER=OFF`.

## Rules that are easy to get wrong

1. **All text is UTF-8 and all positions are UTF-8 byte offsets** (`TextOffset`), not `QChar` indexes. Lines and columns start at 0, and columns are bytes too. Convert with `toStdString()` and `QString::fromStdString()`, and never mix in `QString::length()` or `indexOf()`.
2. **An offset must be on a character boundary.** Otherwise the edit fails with `EditResult::NotCharBoundary` and changes nothing. Check the returned `EditResult`.
3. **Edit through the editor or `history()`, never through `buffer()`.** `buffer().insert()`, `replace()`, `remove()` and `assign()` erase the undo history. Use `buffer()` for reading, and `buffer().assign()` only to load new content.
4. **`editor.insertText()` converts line breaks to `lineEnding()`. `history().replace()` and `buffer().assign()` do not.** The default is the native line ending (CR+LF on Windows), so the inserted text can be longer than the text you passed. Existing line breaks are never converted, and a text may mix LF, CR+LF and CR.
5. **`selectedText()` returns LF line breaks.** Do not compute offsets from its length. Use `selection()` and `buffer().text(offset, length)`.
6. **`setReadOnly(true)` blocks the user and the functions of the editor, including `insertText()` and `undo()`. It does not block `history().replace()`.**
7. **Use `editor.undo()` and `editor.redo()`**, not the functions of `history()`, so that the selection is restored too.
8. **Call `history().markSaved()` after loading and after saving.** Nothing does it for you. `history().isModified()` tells whether there are unsaved changes.
9. **Options are values.** Copy `renderOptions()`, change the copy, and pass it to `setRenderOptions()`. The same goes for `wrapSettings()`. Colors left invalid (`QColor()`) follow the palette.
10. **Use editors, documents and buffers only on the GUI thread.** Other threads may read `buffer().snapshot()`.
11. **Do not edit inside a listener of `ITextBuffer::addChangeListener()`.** Use the signal `textChanged()` of the editor to react to edits.
12. The engine does not use exceptions. Check `EditResult`, `TextIoResult::ok()` and `SearchStatus`.

## Choose a class

Each editor adds to the one above it.

| Editor | Header | Adds |
|---|---|---|
| `TextEditorEngine` | `editor/texteditorengine.h` | Editing, undo, wrapping, line numbers, input methods |
| `StyledTextEditor` | `editor/styledtexteditor.h` | Syntax highlighting, colors, bold, italic, underlines |
| `CompoundTextEditor` | `editor/compoundtexteditor.h` | Images and custom objects in the text, row heights that differ |
| `MarkdownEditor` | `editor/markdowneditor.h` | Styled Markdown source and commands such as `toggleBold()` |

| Buffer | Use it for |
|---|---|
| `Utf8MemoryBuffer` | The default. Right for almost everything |
| `EncodedMemoryBuffer` | Files that are not UTF-8 and whose unedited bytes must not change |
| `MappedFileBuffer` | Files too large for memory. Load and save with `MappedFileLoad` and `MappedFileSave` (`io/mappedfileio.h`), not `TextFileIo` |

The buffer is passed to the constructor of the editor and cannot be replaced later:

```cpp
#include <igusado/igusa/buffer/encodedmemorybuffer.h>
#include <igusado/igusa/editor/styledtexteditor.h>
#include <igusado/igusa/render/qttextrenderer.h>

auto *editor = new StyledTextEditor(std::make_unique<EncodedMemoryBuffer>(),
                                    std::make_unique<QtTextRenderer>(), parent);
```

## Recipes

### Create and configure

```cpp
#include <igusado/igusa/editor/texteditorengine.h>

auto *editor = new TextEditorEngine(parent);

RenderOptions options = editor->renderOptions();
options.font = QFont("Consolas", 11);
options.tabColumns = 4;
options.showLineNumbers = true;
options.highlightCaretLine = true;
options.showLineGuide = true; // underlines the line whose number is under the mouse
editor->setRenderOptions(options);

WrapSettings wrap = editor->wrapSettings();
wrap.mode = WrapMode::Pixels; // wrap at the width of the widget
editor->setWrapSettings(wrap);

editor->setTabExpanded(true); // the Tab key inserts spaces
editor->setAutoIndent(true);
```

### Set and get the whole text

```cpp
#include <igusado/igusa/editor/texteditorengine.h>

// New content. Clears the undo history
if (editor->buffer().assign(newText.toStdString()) == EditResult::Ok) {
    editor->setSelection({0, 0});
    editor->history().markSaved();
}

const QString text = QString::fromStdString(editor->buffer().text());
```

To replace the whole text as an edit that can be undone, use `selectAll()` and `insertText()`.

### Load and save a file

```cpp
#include <igusado/igusa/editor/texteditorengine.h>
#include <igusado/igusa/io/textfileio.h>

// Detects the encoding (BOM, then valid UTF-8, then Shift_JIS)
const TextIoResult loaded = TextFileIo(path).load(editor->buffer());
if (!loaded.ok())
    return false; // the buffer is unchanged; see loaded.status
editor->setLineEnding(loaded.format.lineEnding); // for line breaks typed from now on
editor->history().markSaved();

// Keep loaded.format and pass it back to save in the original encoding
const TextIoResult saved = TextFileIo(path).save(editor->buffer(), loaded.format);
if (!saved.ok())
    return false; // the old file is still there
editor->history().markSaved();
```

`TextLoadOptions::fallbackEncoding` replaces Shift_JIS in the detection, and `TextLoadOptions::encoding` skips it. Characters that the encoding cannot represent make saving fail with `TextIoStatus::EncodeFailed`. They are never replaced silently.

To look at the bytes of a text in an encoding one character at a time, as a hex editor does, use `TextEncoding` (`io/textencoding.h`). Loading and saving do not need it. `examples/common/hexdocument.cpp` shows how to use it.

### Edit from code

```cpp
#include <igusado/igusa/editor/texteditorengine.h>

editor->insertText("text"); // replaces the selection, or inserts at the caret

// Edit at a position: insert at the start of line 2 (index 1)
const TextOffset offset = editor->buffer().offsetAt({1, 0});
editor->makeCurrent(); // needed if several editors show the document
editor->history().replace(offset, 0, "// ");

// Several edits as one undo step. Go from the end, so that offsets stay valid
{
    const EditGroup group(editor->history());
    for (std::int64_t line = editor->buffer().lineCount() - 1; line >= 0; --line)
        editor->history().replace(editor->buffer().lineStart(line), 0, "> ");
}
```

### React to changes

```cpp
#include <igusado/igusa/editor/texteditorengine.h>

QObject::connect(editor, &TextEditorEngine::textChanged, window, [=] {
    window->setWindowModified(editor->history().isModified());
});
QObject::connect(editor, &TextEditorEngine::selectionChanged, window, [=] {
    const TextPosition at = editor->buffer().positionAt(editor->selection().caret);
    qInfo("line %lld, byte column %lld", static_cast<long long>(at.line + 1),
          static_cast<long long>(at.column + 1));
});
```

### Highlight syntax

Implement `ISyntaxHighlighter`. It gets one line at a time, without its line break. Token positions are bytes from the start of the line, in order and not overlapping. To carry a state across lines (such as a block comment), return it. The next line gets it as `state`, and the first line gets 0.

```cpp
#include <igusado/igusa/decoration/isyntaxhighlighter.h>

class CommentHighlighter final : public igusado::igusa::ISyntaxHighlighter
{
public:
    int highlight(std::string_view line, int, std::vector<Token> &tokens) const override
    {
        const std::size_t at = line.find('#');
        if (at != std::string_view::npos) {
            igusado::igusa::TextStyle style;
            style.color = QColor(0, 120, 0);
            tokens.push_back({at, line.size() - at, style});
        }
        return 0;
    }
};
```

```cpp
#include <igusado/igusa/editor/styledtexteditor.h>

auto *editor = new StyledTextEditor(parent);
editor->setHighlighter(std::make_shared<CommentHighlighter>());

// Style a range, for example to mark an error. The range moves with the text
editor->insertText("eror # comment");
TextStyle error;
error.waveUnderline = Qt::red;
editor->addStyle({0, 4}, error); // {start, end}, not {start, length}
```

### Search and replace

`EditorSearch` works on another thread and reports by signals. Results are not available when the call returns, and editing the text cancels a running search. `replaceAll()` is one undo step.

```cpp
#include <igusado/igusa/editor/editorsearch.h>
#include <igusado/igusa/editor/texteditorengine.h>

auto *search = new EditorSearch(*editor); // owned by the editor
QObject::connect(search, &EditorSearch::notFound, [] { qInfo("not found"); });
QObject::connect(search, &EditorSearch::failed, [](const QString &message) {
    qWarning("%s", qPrintable(message)); // for example, an invalid regular expression
});
QObject::connect(search, &EditorSearch::replaced, [](qint64 count) {
    qInfo("replaced %lld", static_cast<long long>(count));
});

SearchQuery query;
query.pattern = "(\\w+)@example\\.com";
query.regex = true;
query.caseSensitive = true; // the default is false
search->setQuery(query); // highlights all matches; an empty query clears them

search->findNext(); // selects the match
```

```cpp
search->replaceAll("$1@example.org");
```

To search synchronously, or without an editor, use `RegexTextSearch` (`search/regextextsearch.h`).

### Put images and objects in the text

```cpp
#include <igusado/igusa/decoration/inlineobjects.h>
#include <igusado/igusa/editor/compoundtexteditor.h>

auto *editor = new CompoundTextEditor(parent);
editor->insertText("Image: ");
editor->insertObject(std::make_shared<ImageObject>(image, QSizeF(160, 90)));
```

For other objects, implement `IInlineObject`, and do not change an object after inserting it. In the text, an object is the character U+FFFC. Saving as text writes only that character, so store the contents of `objects()` separately.

### Show one document in two editors

```cpp
#include <igusado/igusa/editor/styledtexteditor.h>

auto *first = new StyledTextEditor(parent);
auto *second = new StyledTextEditor(first->document(), parent);
```

They share the text, undo history, styles, highlighter and `lineEnding()`. Each has its own selection, scroll position, wrapping, render options, renderer and read-only flag.

### Guides behind the text

`RenderOptions::wrapGuide` and `tabGuide` show a vertical line (`GuideShape::Line`) or a filled area (`GuideShape::Area`). Both are off by default. They only draw: to wrap the text, use `setWrapSettings()`.

```cpp
RenderOptions options = editor->renderOptions();
options.wrapGuide = GuideShape::Line;
options.wrapGuideCharacters = 80; // widths of a space; wrapGuideUnit selects full-width or pixels
options.wrapGuideLineStyle = GuideLineStyle::Dash;
options.tabGuide = GuideShape::Area; // every other area between tab stops
options.tabGuideCount = 4; // only up to the 4th tab stop; 0 (default) means no limit
editor->setRenderOptions(options);
```

### Line numbers

Clicking a line number selects the whole line, including its line break. Shift+click selects whole lines from the selected line (or the line of the caret) that is the farthest from the clicked one. Dragging selects line by line. This needs no option.

`RenderOptions::showLineGuide` (off by default, needs `showLineNumbers`) highlights the number of the line under the mouse and underlines the text of that line up to the right edge. Its colors are `lineGuideColor` and `lineGuideNumberColor`.

### Change the keys

```cpp
#include <igusado/igusa/editor/editorinput.h>
#include <igusado/igusa/editor/texteditorengine.h>

class MyInput final : public igusado::igusa::EditorInput
{
public:
    using EditorInput::EditorInput;

    bool keyPress(QKeyEvent &event) override
    {
        if (event.key() == Qt::Key_Return && event.modifiers() == Qt::ShiftModifier) {
            editor().insertText("  \n");
            return true;
        }
        return EditorInput::keyPress(event); // keep the other keys working
    }
};
```

```cpp
editor->setInputHandler(std::make_unique<MyInput>(*editor));
```

### Draw with the GPU

Try this only if scrolling in a large window is too slow. It falls back to `QPainter` when no GPU is available.

```cpp
#ifdef IGUSA_RHI_RENDERER
#include <igusado/igusa/render/rhitextrenderer.h>
#endif

#ifdef IGUSA_RHI_RENDERER
editor->setRenderer(std::make_unique<RhiTextRenderer>());
#endif
```

## Not supported

Do not promise or try to work around these:

- Right-to-left scripts
- Rich text formatting such as alignment, or fonts that change within a line (apart from `RenderOptions::codeFont`)
- Markdown tables, reference links, underlined headings, and emphasis that spans lines
- Changing the text buffer of an existing editor
- Syntax highlighting of lines longer than 20,000 bytes

## Where to look

| For | Read |
|---|---|
| Exact signatures and behavior | the headers in `include/igusado/igusa/` |
| More examples and explanations (Japanese) | [docs/guide.md](docs/guide.md) |
| What each file is for (Japanese) | [docs/file-structure.md](docs/file-structure.md) |
| A complete application: menus, search bar, progress and cancel for large files | `examples/common/` (shared by the examples) and the folder of each example |

The files in `examples/` and `tests/` are examples, not part of the library. Do not link to `editor_example_ui`.

## Check your work

- Build the application with warnings on, and run it. For a run without a display, set `QT_QPA_PLATFORM=offscreen`.
- Test text handling with non-ASCII text such as `日本語 é 😀` and with CR+LF. Mistakes with offsets do not show up in ASCII text.
- The self tests of the library (`text_editor_test`) test the library, not the application. Run them only if you suspect the library itself.

## License

MIT. Keep the copyright notice in [LICENSE](LICENSE) when you distribute the application.
