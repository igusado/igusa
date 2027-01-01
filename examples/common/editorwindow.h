// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include "common/hexdocument.h"

#include <igusado/igusa/buffer/encodedmemorybuffer.h>
#include <igusado/igusa/editor/texteditorengine.h>
#include <igusado/igusa/io/itextio.h>
#include <igusado/igusa/io/mappedfileio.h>

#include <QFont>
#include <QMainWindow>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

class HexView;
class QAction;
class QActionGroup;
class QLabel;
class QMenu;
class QSplitter;
class SearchBar;

// エディタのテキストを持つクラス
enum class BufferKind { Utf8, Encoded, Mapped };

// 描画エンジンの種類。使えないものを選ぶと Qt になる
enum class RendererKind { Qt, DirectWrite, Gpu };

// 同じ文書を2つのエディタに表示するときの並べ方
enum class SplitMode { None, SideBySide, Stacked };

// TextEditorEngine の動作確認用のウィンドウ。
// 他のエディタのウィンドウは、エディタのクラスと同じ形で、ここから派生させる
class EditorWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit EditorWindow(QWidget *parent = nullptr);

    // エディタを作る。作った後に必ず1回呼ぶ
    void initialize(BufferKind kind = BufferKind::Utf8,
                    RendererKind renderer = RendererKind::Qt);

    BufferKind bufferKind() const { return m_kind; }
    // エディタを作り直して、開いているファイルを読み込み直す。
    // 変更があれば保存するか尋ね、やめたときは false を返す。Undo の履歴と選択範囲は消える
    bool setBufferKind(BufferKind kind);

    bool openFile(const QString &path, const std::string &encoding = {});
    bool save();

    // バッファの内容を、一時的に16進エディタで表示・編集する (デバッグ用)。
    // 編集した内容は、off にするときと保存するときに、1回の編集としてバッファに書き戻す。
    // 大きなテキストでは、カーソルの前後を最大で hexLimit() バイト (UTF-8 で) だけ取り込む。
    // 選択範囲は、切り替えるたびに引き継ぐ。
    // 切り替えられなかったときは false を返す
    bool setHexMode(bool on);
    igusado::igusa::TextOffset hexLimit() const { return m_hexLimit; }
    void setHexLimit(igusado::igusa::TextOffset limit) { m_hexLimit = limit; }
    // 16進エディタ。表示していなければ nullptr
    HexView *hexView() { return m_hex; }

    igusado::igusa::TextEditorEngine &editor() { return *m_editor; }

    // 画面の分割。やめると、操作しているエディタが残る
    void setSplitMode(SplitMode mode);
    SplitMode splitMode() const { return m_split; }
    const std::vector<igusado::igusa::TextEditorEngine *> &editors() const { return m_editors; }
    // 操作するエディタを変える。フォーカスが移ったときは自動で変わる
    void setActiveEditor(igusado::igusa::TextEditorEngine &editor);

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

    virtual igusado::igusa::TextEditorEngine *createEditor(
        std::shared_ptr<igusado::igusa::TextDocument> document,
        std::unique_ptr<igusado::igusa::ITextRenderer> renderer);
    virtual QString editorName() const;
    // エディタの種類に固有のメニューを加える
    virtual void addEditorMenus() {}
    // ファイルを開いた後と、エディタを作った後 (suffix は空) に呼ばれる
    virtual void documentOpened(const QString &) {}
    // 色の設定や OS の配色で、操作しているエディタの背景色が変わった後に呼ばれる
    virtual void backgroundChanged() {}
    // 保存した後に表示する文。空なら表示しない
    virtual QString savedMessage() const { return {}; }
    std::optional<QFont> chooseFont(const QFont &current);

private:
    void buildEditor();
    void createMenus();
    void createFileMenu();
    void createEditMenu();
    void createBufferMenu();
    void createSearchMenu();
    void createViewMenu();
    void createWrapMenu();
    void createSplitMenu(QMenu &view);
    void createGuideMenus(QMenu &view);
    // 表示と入力の設定を引き継ぐ
    static void copySettings(const igusado::igusa::TextEditorEngine &from,
                             igusado::igusa::TextEditorEngine &to);
    void addToSplitter(igusado::igusa::TextEditorEngine &editor);
    void switchEditor();
    std::unique_ptr<igusado::igusa::ITextRenderer> createRenderer() const;
    // カーソルの前後を取り込み、選択範囲も合わせる
    bool showHex();
    void hideHex();
    void setHexSelection();
    // 16進エディタで編集した内容をバッファに書き戻す。文字として不正なバイトがあれば知らせ、
    // canDiscard なら捨てるかも尋ねる。続けてよければ true
    bool applyHex(bool canDiscard);
    // 取り込む範囲を、カーソルの前後に決める
    void chooseHexRange();
    // バッファの m_hexRange を、バッファが保持している文字コードのバイト列にしたもの
    HexDocument hexDocument() const;
    void updateHexMenus();
    // 変更を保存するか尋ねる。続けてよければ true
    bool confirmDiscard();
    bool saveAs();
    bool saveTo(const QString &path, const igusado::igusa::TextFormat &format);
    // task を別スレッドで実行し、終わるまで進み具合を表示する。取り消しもできる
    igusado::igusa::TextIoResult runWithProgress(
        const QString &title,
        const std::function<igusado::igusa::TextIoResult(
            const igusado::igusa::CancelToken &, const igusado::igusa::IoProgress &)> &task);
    bool chooseEncoding(QString &name);
    void updateStatus();
    template <typename Change> void changeOptions(Change change);
    void setWrap(igusado::igusa::WrapSettings settings);
    void setColors(const igusado::igusa::RenderOptions &options);
    void chooseColors();

    BufferKind m_kind = BufferKind::Utf8;
    RendererKind m_renderer = RendererKind::Qt;
    std::vector<igusado::igusa::TextEditorEngine *> m_editors; // 1つか2つ。同じ文書を表示する
    igusado::igusa::TextEditorEngine *m_editor = nullptr;      // そのうち、操作しているもの
    SplitMode m_split = SplitMode::None;
    QSplitter *m_splitter = nullptr;
    QActionGroup *m_splitActions = nullptr; // SplitMode の順
    // 操作するエディタに合わせて、メニューのチェックを直す
    std::vector<std::function<void()>> m_menuUpdates;
    // m_editor が持つバッファ。その種類でなければ nullptr
    igusado::igusa::EncodedMemoryBuffer *m_encoded = nullptr;
    igusado::igusa::MappedFileBuffer *m_mapped = nullptr;
    SearchBar *m_searchBar = nullptr;
    QActionGroup *m_bufferActions = nullptr; // BufferKind の順
    HexView *m_hex = nullptr;
    bool m_hexDecodesText = false;
    // 16進エディタの写しのために、メモリの使用量と待ち時間を抑える
    igusado::igusa::TextOffset m_hexLimit = 64 * 1024 * 1024;
    std::string m_hexEncoding; // 表示する文字コード
    igusado::igusa::TextRange m_hexRange; // 取り込んだ範囲
    // 切り替えたときの選択範囲。16進エディタで何もしなければ、このまま元に戻す
    igusado::igusa::TextSelection m_selectionBeforeHex;
    std::size_t m_initialHexAnchor = 0;
    std::size_t m_initialHexCaret = 0;
    std::uint64_t m_revisionBeforeHex = 0;
    QAction *m_hexAction = nullptr;
    QList<QAction *> m_textMenus; // 16進エディタでは使えないメニュー
    QLabel *m_status = nullptr;
    QString m_path;
    igusado::igusa::TextFormat m_format;
    bool m_mixedLineEndings = false;
    qint64 m_loadTime = 0;
};
