// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include "io/charactercodec.h"

#include <igusado/igusa/buffer/itextbuffer.h>

#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace igusado::igusa {

// ピーステーブルの断片を並べた木 (ノードを書き換えない treap)。
//
// 編集は変更する経路のノードだけを作り直すので、値のコピーがそのままスナップショットになり、
// コピーは O(1)、編集と位置の検索は断片の数に対して平均 O(log n) で済む。
// 1つの断片は maxPieceSize 以下なので、断片の中の行の検索は単純な走査で行う。
//
// 断片は UTF-8 か、元の文字コード (codec) のバイト列を持つ。位置と大きさはどちらも UTF-8 で数え、
// 元の文字コードの断片は、読むたびに変換する
class PieceTree
{
public:
    // 行の検索は断片の中を走査するので、小さいほど速い。その分ノードは増える。
    // 巨大なファイルを扱うときなど、build() にはこれより大きい断片も渡せる
    static constexpr std::int64_t maxPieceSize = 2 * 1024;

    // LF と CR の数。crLf はそのうち、CRLF になっているものの数
    struct BreakCounts
    {
        std::int64_t lf = 0;
        std::int64_t cr = 0;
        std::int64_t crLf = 0;
    };
    static BreakCounts countLineBreaks(std::string_view text);

    // 連続したテキストの改行の集計。隣り合う範囲の集計は join() でつなげられ、
    // 境目で CR と LF に分かれた CRLF も1つの改行と数える
    struct LineBreaks
    {
        std::int64_t count = 0;
        bool startsWithLf = false;
        bool endsWithCr = false;
        bool empty = true;

        static LineBreaks of(std::string_view text);
        static LineBreaks join(const LineBreaks &left, const LineBreaks &right);
    };

    struct Piece
    {
        std::shared_ptr<const char> data; // 断片の先頭。元のメモリ全体を保持する
        std::int64_t size = 0; // UTF-8 でのバイト数
        LineBreaks breaks;
        const ICharacterCodec *codec = nullptr; // nullptr なら UTF-8
        std::int64_t encodedSize = 0;           // codec があるときの、data のバイト数
        int startState = 0;                     // codec があるときの、先頭と末尾の状態
        int endState = 0;

        // data の内容
        std::string_view stored() const
        {
            return {data.get(), static_cast<std::size_t>(codec ? encodedSize : size)};
        }
        // 先頭から limit バイトまで (文字の途中なら、その前まで) の UTF-8 のテキスト。
        // storage は変換に使う。戻り値は、storage と断片が有効な間だけ使える
        std::string_view text(std::string &storage,
                              std::int64_t limit = std::numeric_limits<std::int64_t>::max()) const;

        static Piece utf8(std::shared_ptr<const char> data, std::int64_t size);
        // text は data を変換したもの
        static Piece encoded(std::shared_ptr<const char> data, std::int64_t encodedSize,
                             const ICharacterCodec &codec, std::string_view text,
                             int startState = 0, int endState = 0);
    };

    std::int64_t size() const;
    // 改行 (LF・CRLF・CR 単独) の数
    std::int64_t lineBreakCount() const;
    // offset 以前に終わる改行の数。CRLF の途中では、その CRLF を数えない
    std::int64_t lineBreaksBefore(std::int64_t offset) const;
    // index 番目 (0 始まり) の改行の直後の位置
    std::int64_t offsetAfterLineBreak(std::int64_t index) const;
    void visit(std::int64_t offset, std::int64_t length,
               const ITextReader::ChunkVisitor &visitor) const;
    // 断片を順に渡す。false を返すと中断する
    void visitPieces(const std::function<bool(const Piece &)> &visitor) const;
    // 範囲にかかる断片と、その断片の中での範囲 [from, to) を順に渡す
    using PieceVisitor
        = std::function<void(const Piece &piece, std::int64_t from, std::int64_t to)>;
    void visitPieces(std::int64_t offset, std::int64_t length, const PieceVisitor &visitor) const;
    // 元のファイルの終わりでの、文字コードの状態。編集しても変わらない
    int finalState() const { return m_finalState; }
    void setFinalState(int state) { m_finalState = state; }

private:
    friend class PieceTreeEditor;
    struct Node;
    using NodePtr = std::shared_ptr<const Node>;

    bool isLfAt(std::int64_t offset) const;
    static bool visitNode(const Node *node, std::int64_t begin, std::int64_t end,
                          const ITextReader::ChunkVisitor &visitor);

    static bool visitPiecesOf(const Node *node, const std::function<bool(const Piece &)> &visitor);

    static void visitPiecesOf(const Node *node, std::int64_t begin, std::int64_t end,
                              const PieceVisitor &visitor);

    NodePtr m_root;
    int m_finalState = 0;
};

// PieceTree を編集する。追記用のメモリを持つ。
// 追記用メモリの書き込み済みの部分は変更しないので、スナップショットの読み取りと競合しない
class PieceTreeEditor
{
public:
    PieceTreeEditor();

    // 引数の検査は呼び出し側で行う
    void replace(PieceTree &tree, std::int64_t offset, std::int64_t length,
                 std::string_view text);
    // 範囲を inserted の内容に置き換える
    void replace(PieceTree &tree, std::int64_t offset, std::int64_t length,
                 const PieceTree &inserted);
    PieceTree build(std::string text);
    // bytes を codec の文字コードのまま保持する。変換した結果が text と違えば nullopt。
    // state は先頭の状態
    std::optional<PieceTree> buildEncoded(std::string bytes, const ICharacterCodec &codec,
                                          std::string_view text, int state = 0);
    // 空でない断片を順につなげる
    PieceTree build(std::vector<PieceTree::Piece> pieces);
    // 断片を順に function で置き換えた木を作る。断片の大きさと改行は変えないこと
    using PieceFunction = std::function<PieceTree::Piece(const PieceTree::Piece &)>;
    static PieceTree transform(const PieceTree &tree, const PieceFunction &function);

private:
    using Node = PieceTree::Node;
    using NodePtr = PieceTree::NodePtr;
    using Piece = PieceTree::Piece;
    struct SplitResult;

    static NodePtr makeNode(NodePtr left, Piece piece, NodePtr right, std::uint32_t priority);
    static NodePtr merge(const NodePtr &left, const NodePtr &right);
    static SplitResult splitNode(const NodePtr &node, std::int64_t offset);
    static NodePtr transformNode(const NodePtr &node, const PieceFunction &function);
    static NodePtr removeLast(const NodePtr &node, Piece &last);

    NodePtr leaf(Piece piece);
    void split(const NodePtr &node, std::int64_t offset, NodePtr &left, NodePtr &right);
    NodePtr buildFromBlock(const std::shared_ptr<const char> &block, std::string_view text);
    NodePtr append(NodePtr left, std::string_view text);
    // 範囲を取り除き、その前後の部分を返す
    std::pair<NodePtr, NodePtr> cut(const PieceTree &tree, std::int64_t offset,
                                    std::int64_t length);

    std::mt19937 m_random;
    std::shared_ptr<char> m_block; // 追記用メモリ
    std::int64_t m_blockUsed = 0;
};

} // namespace igusado::igusa
