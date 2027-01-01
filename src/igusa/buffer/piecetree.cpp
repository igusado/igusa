// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "buffer/piecetree.h"

#include "common/utf8.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <utility>

namespace igusado::igusa {

namespace {

constexpr std::int64_t blockSize = 64 * 1024;

// word の中で 0x80 になっているバイトが、c に等しいバイトを表す値
std::uint64_t matchBytes(std::uint64_t word, char c)
{
    constexpr std::uint64_t ones = 0x0101010101010101u;
    constexpr std::uint64_t low = 0x7F7F7F7F7F7F7F7Fu;
    const std::uint64_t x = word ^ (ones * static_cast<unsigned char>(c));
    return ~(((x & low) + low) | x | low);
}

std::int64_t countMarks(std::uint64_t marks)
{
    return static_cast<std::int64_t>(((marks >> 7) * 0x0101010101010101u) >> 56);
}

// 断片を offset で2つに分ける
std::pair<PieceTree::Piece, PieceTree::Piece> splitPiece(const PieceTree::Piece &piece,
                                                         std::int64_t offset)
{
    const auto at = [&piece](std::int64_t position) {
        return std::shared_ptr<const char>(piece.data, piece.data.get() + position);
    };
    if (!piece.codec) {
        return {PieceTree::Piece::utf8(piece.data, offset),
                PieceTree::Piece::utf8(at(offset), piece.size - offset)};
    }
    std::string text;
    int state = piece.startState;
    const auto first = static_cast<std::int64_t>(
        piece.codec->decode(piece.stored(), static_cast<std::size_t>(offset), text, state));
    PieceTree::Piece left = PieceTree::Piece::encoded(piece.data, first, *piece.codec, text,
                                                      piece.startState, state);
    const int middle = state;
    piece.codec->decode(piece.stored().substr(static_cast<std::size_t>(first)),
                        static_cast<std::size_t>(piece.size - offset), text, state);
    return {std::move(left),
            PieceTree::Piece::encoded(at(first), piece.encodedSize - first, *piece.codec, text,
                                      middle, piece.endState)};
}

} // namespace

struct PieceTree::Node
{
    NodePtr left;
    NodePtr right;
    Piece piece;
    std::uint32_t priority = 0;
    // 部分木の合計
    std::int64_t size = 0;
    LineBreaks breaks;
};

std::string_view PieceTree::Piece::text(std::string &storage, std::int64_t limit) const
{
    limit = std::min(limit, size);
    if (!codec)
        return stored().substr(0, static_cast<std::size_t>(limit));
    int state = startState;
    codec->decode(stored(), static_cast<std::size_t>(limit), storage, state);
    return storage;
}

PieceTree::Piece PieceTree::Piece::utf8(std::shared_ptr<const char> data, std::int64_t size)
{
    Piece piece{std::move(data), size, {}, nullptr, 0};
    piece.breaks = LineBreaks::of(piece.stored());
    return piece;
}

PieceTree::Piece PieceTree::Piece::encoded(std::shared_ptr<const char> data,
                                           std::int64_t encodedSize, const ICharacterCodec &codec,
                                           std::string_view text, int startState, int endState)
{
    return {std::move(data), static_cast<std::int64_t>(text.size()), LineBreaks::of(text), &codec,
            encodedSize, startState, endState};
}

PieceTree::BreakCounts PieceTree::countLineBreaks(std::string_view text)
{
    BreakCounts counts;
    const char *data = text.data();
    const std::size_t size = text.size();
    std::size_t i = 0;
    if (size > 0) {
        counts.lf += data[0] == '\n';
        counts.cr += data[0] == '\r';
        i = 1;
    }
    // 8バイトずつ数える。1バイト前から読んだ値と比べて、CR の直後の LF を見つける
    for (; i + 8 <= size; i += 8) {
        std::uint64_t word;
        std::uint64_t previous;
        std::memcpy(&word, data + i, 8);
        const std::uint64_t lf = matchBytes(word, '\n');
        const std::uint64_t cr = matchBytes(word, '\r');
        if (!(lf | cr))
            continue;
        std::memcpy(&previous, data + i - 1, 8);
        counts.lf += countMarks(lf);
        counts.cr += countMarks(cr);
        counts.crLf += countMarks(lf & matchBytes(previous, '\r'));
    }
    for (; i < size; ++i) {
        counts.lf += data[i] == '\n';
        counts.cr += data[i] == '\r';
        counts.crLf += data[i] == '\n' && data[i - 1] == '\r';
    }
    return counts;
}

PieceTree::LineBreaks PieceTree::LineBreaks::of(std::string_view text)
{
    LineBreaks result;
    if (text.empty())
        return result;
    result.empty = false;
    result.startsWithLf = text.front() == '\n';
    result.endsWithCr = text.back() == '\r';
    const BreakCounts counts = countLineBreaks(text);
    result.count = counts.lf + counts.cr - counts.crLf;
    return result;
}

PieceTree::LineBreaks PieceTree::LineBreaks::join(const LineBreaks &left, const LineBreaks &right)
{
    if (left.empty)
        return right;
    if (right.empty)
        return left;
    LineBreaks result;
    result.empty = false;
    result.startsWithLf = left.startsWithLf;
    result.endsWithCr = right.endsWithCr;
    result.count = left.count + right.count - (left.endsWithCr && right.startsWithLf ? 1 : 0);
    return result;
}

std::int64_t PieceTree::size() const
{
    return m_root ? m_root->size : 0;
}

std::int64_t PieceTree::lineBreakCount() const
{
    return m_root ? m_root->breaks.count : 0;
}

bool PieceTree::isLfAt(std::int64_t offset) const
{
    bool result = false;
    visit(offset, 1, [&result](std::string_view chunk) {
        result = chunk.front() == '\n';
        return false;
    });
    return result;
}

std::int64_t PieceTree::lineBreaksBefore(std::int64_t offset) const
{
    LineBreaks before; // 先頭から、調べ終わった所までの集計
    std::int64_t rest = offset;
    const Node *node = m_root.get();
    while (node) {
        const std::int64_t leftSize = node->left ? node->left->size : 0;
        if (rest <= leftSize) {
            node = node->left.get();
            continue;
        }
        if (node->left)
            before = LineBreaks::join(before, node->left->breaks);
        rest -= leftSize;
        if (rest <= node->piece.size) {
            std::string storage;
            before = LineBreaks::join(before, LineBreaks::of(node->piece.text(storage, rest)));
            break;
        }
        before = LineBreaks::join(before, node->piece.breaks);
        rest -= node->piece.size;
        node = node->right.get();
    }
    // CRLF の途中なら、その改行はまだ終わっていない
    if (before.endsWithCr && isLfAt(offset))
        return before.count - 1;
    return before.count;
}

std::int64_t PieceTree::offsetAfterLineBreak(std::int64_t index) const
{
    // 改行の数が index を超える最短の範囲を探す。その末尾が目的の改行の1文字目になる
    LineBreaks before;
    std::int64_t offset = 0;
    const Node *node = m_root.get();
    while (node) {
        if (node->left) {
            const LineBreaks withLeft = LineBreaks::join(before, node->left->breaks);
            if (withLeft.count > index) {
                node = node->left.get();
                continue;
            }
            before = withLeft;
            offset += node->left->size;
        }
        const LineBreaks withPiece = LineBreaks::join(before, node->piece.breaks);
        if (withPiece.count > index) {
            std::string storage;
            std::string_view text = node->piece.text(storage);
            // 目的の改行のない所は、まとめて飛ばす
            constexpr std::size_t blockLength = 512;
            while (text.size() > blockLength) {
                const LineBreaks withBlock
                    = LineBreaks::join(before, LineBreaks::of(text.substr(0, blockLength)));
                if (withBlock.count > index)
                    break;
                before = withBlock;
                offset += static_cast<std::int64_t>(blockLength);
                text.remove_prefix(blockLength);
            }
            std::int64_t remaining = index - before.count;
            bool afterCr = before.endsWithCr;
            for (const char c : text) {
                ++offset;
                const bool isBreak = c == '\r' || (c == '\n' && !afterCr);
                afterCr = c == '\r';
                if (isBreak && remaining-- == 0)
                    break;
            }
            return afterCr && isLfAt(offset) ? offset + 1 : offset;
        }
        before = withPiece;
        offset += node->piece.size;
        node = node->right.get();
    }
    return offset;
}

void PieceTree::visit(std::int64_t offset, std::int64_t length,
                      const ITextReader::ChunkVisitor &visitor) const
{
    if (length > 0)
        visitNode(m_root.get(), offset, offset + length, visitor);
}

// begin / end は部分木の先頭からの位置
bool PieceTree::visitNode(const Node *node, std::int64_t begin, std::int64_t end,
                          const ITextReader::ChunkVisitor &visitor)
{
    if (!node || begin >= node->size || end <= 0)
        return true;
    const std::int64_t pieceStart = node->left ? node->left->size : 0;
    const std::int64_t pieceEnd = pieceStart + node->piece.size;
    if (begin < pieceStart && !visitNode(node->left.get(), begin, end, visitor))
        return false;
    const std::int64_t from = std::max(begin, pieceStart);
    const std::int64_t to = std::min(end, pieceEnd);
    if (from < to) {
        std::string storage;
        if (!visitor(node->piece.text(storage).substr(static_cast<std::size_t>(from - pieceStart),
                                                      static_cast<std::size_t>(to - from)))) {
            return false;
        }
    }
    return end <= pieceEnd
        || visitNode(node->right.get(), begin - pieceEnd, end - pieceEnd, visitor);
}

void PieceTree::visitPieces(const std::function<bool(const Piece &)> &visitor) const
{
    visitPiecesOf(m_root.get(), visitor);
}

bool PieceTree::visitPiecesOf(const Node *node, const std::function<bool(const Piece &)> &visitor)
{
    return !node
        || (visitPiecesOf(node->left.get(), visitor) && visitor(node->piece)
            && visitPiecesOf(node->right.get(), visitor));
}

void PieceTree::visitPieces(std::int64_t offset, std::int64_t length,
                            const PieceVisitor &visitor) const
{
    if (length > 0)
        visitPiecesOf(m_root.get(), offset, offset + length, visitor);
}

void PieceTree::visitPiecesOf(const Node *node, std::int64_t begin, std::int64_t end,
                              const PieceVisitor &visitor)
{
    if (!node || begin >= node->size || end <= 0)
        return;
    const std::int64_t start = node->left ? node->left->size : 0;
    const std::int64_t size = node->piece.size;
    visitPiecesOf(node->left.get(), begin, end, visitor);
    const std::int64_t from = std::max<std::int64_t>(begin - start, 0);
    const std::int64_t to = std::min(end - start, size);
    if (from < to)
        visitor(node->piece, from, to);
    visitPiecesOf(node->right.get(), begin - start - size, end - start - size, visitor);
}

struct PieceTreeEditor::SplitResult
{
    NodePtr left;
    NodePtr right;
    // 分割位置が断片の途中のとき、その断片と断片内の位置
    Piece middle;
    std::int64_t middleOffset = 0;
};

PieceTreeEditor::PieceTreeEditor()
    : m_random(std::random_device{}())
{
}

PieceTreeEditor::NodePtr PieceTreeEditor::makeNode(NodePtr left, Piece piece, NodePtr right,
                                                   std::uint32_t priority)
{
    auto node = std::make_shared<Node>();
    node->size = piece.size + (left ? left->size : 0) + (right ? right->size : 0);
    node->breaks = piece.breaks;
    if (left)
        node->breaks = PieceTree::LineBreaks::join(left->breaks, node->breaks);
    if (right)
        node->breaks = PieceTree::LineBreaks::join(node->breaks, right->breaks);
    node->left = std::move(left);
    node->right = std::move(right);
    node->piece = std::move(piece);
    node->priority = priority;
    return node;
}

PieceTreeEditor::NodePtr PieceTreeEditor::leaf(Piece piece)
{
    return makeNode(nullptr, std::move(piece), nullptr, static_cast<std::uint32_t>(m_random()));
}

PieceTreeEditor::NodePtr PieceTreeEditor::merge(const NodePtr &left, const NodePtr &right)
{
    if (!left)
        return right;
    if (!right)
        return left;
    if (left->priority >= right->priority)
        return makeNode(left->left, left->piece, merge(left->right, right), left->priority);
    return makeNode(merge(left, right->left), right->piece, right->right, right->priority);
}

PieceTreeEditor::SplitResult PieceTreeEditor::splitNode(const NodePtr &node, std::int64_t offset)
{
    if (!node || offset <= 0)
        return {nullptr, node, {}, 0};
    if (offset >= node->size)
        return {node, nullptr, {}, 0};
    const std::int64_t pieceStart = node->left ? node->left->size : 0;
    const std::int64_t pieceEnd = pieceStart + node->piece.size;
    if (offset <= pieceStart) {
        SplitResult result = splitNode(node->left, offset);
        result.right = makeNode(result.right, node->piece, node->right, node->priority);
        return result;
    }
    if (offset >= pieceEnd) {
        SplitResult result = splitNode(node->right, offset - pieceEnd);
        result.left = makeNode(node->left, node->piece, result.left, node->priority);
        return result;
    }
    return {node->left, node->right, node->piece, offset - pieceStart};
}

void PieceTreeEditor::split(const NodePtr &node, std::int64_t offset, NodePtr &left,
                            NodePtr &right)
{
    SplitResult result = splitNode(node, offset);
    left = std::move(result.left);
    right = std::move(result.right);
    if (result.middle.size > 0) {
        // 分けた断片には新しい優先度を振る (同じ優先度が並ぶと木が偏るため)
        auto [first, second] = splitPiece(result.middle, result.middleOffset);
        left = merge(left, leaf(std::move(first)));
        right = merge(leaf(std::move(second)), right);
    }
}

PieceTreeEditor::NodePtr PieceTreeEditor::removeLast(const NodePtr &node, Piece &last)
{
    if (!node->right) {
        last = node->piece;
        return node->left;
    }
    return makeNode(node->left, node->piece, removeLast(node->right, last), node->priority);
}

PieceTreeEditor::NodePtr PieceTreeEditor::buildFromBlock(const std::shared_ptr<const char> &block,
                                                         std::string_view text)
{
    NodePtr root;
    const auto total = static_cast<std::int64_t>(text.size());
    std::int64_t offset = 0;
    while (offset < total) {
        std::int64_t end = std::min(offset + PieceTree::maxPieceSize, total);
        // 文字の途中で切らない
        while (end < total && utf8::isContinuation(text[static_cast<std::size_t>(end)]))
            --end;
        root = merge(root, leaf(Piece::utf8(
                               std::shared_ptr<const char>(block, block.get() + offset),
                               end - offset)));
        offset = end;
    }
    return root;
}

PieceTreeEditor::NodePtr PieceTreeEditor::append(NodePtr left, std::string_view text)
{
    const auto length = static_cast<std::int64_t>(text.size());
    if (length > PieceTree::maxPieceSize) {
        auto owner = std::make_shared<const std::string>(text);
        return merge(left, buildFromBlock({owner, owner->data()}, *owner));
    }

    if (!m_block || m_blockUsed + length > blockSize) {
        m_block = std::shared_ptr<char>(new char[static_cast<std::size_t>(blockSize)],
                                        std::default_delete<char[]>());
        m_blockUsed = 0;
    }
    char *destination = m_block.get() + m_blockUsed;
    std::memcpy(destination, text.data(), text.size());
    m_blockUsed += length;
    Piece piece = Piece::utf8(std::shared_ptr<const char>(m_block, destination), length);

    // 直前の断片の続きに書けたときは1つにまとめる (連続した文字入力で断片を増やさない)
    if (left) {
        const Node *lastNode = left.get();
        while (lastNode->right)
            lastNode = lastNode->right.get();
        const Piece &last = lastNode->piece;
        const bool sameBlock = !last.data.owner_before(m_block) && !m_block.owner_before(last.data);
        if (sameBlock && last.data.get() + last.size == destination
            && last.size + length <= PieceTree::maxPieceSize) {
            Piece joined;
            left = removeLast(left, joined);
            joined.size += piece.size;
            joined.breaks = PieceTree::LineBreaks::join(joined.breaks, piece.breaks);
            piece = std::move(joined);
        }
    }
    return merge(left, leaf(std::move(piece)));
}

std::pair<PieceTreeEditor::NodePtr, PieceTreeEditor::NodePtr> PieceTreeEditor::cut(
    const PieceTree &tree, std::int64_t offset, std::int64_t length)
{
    NodePtr left;
    NodePtr rest;
    split(tree.m_root, offset, left, rest);
    if (length > 0) {
        NodePtr removed;
        NodePtr right;
        split(rest, length, removed, right);
        rest = std::move(right);
    }
    return {std::move(left), std::move(rest)};
}

void PieceTreeEditor::replace(PieceTree &tree, std::int64_t offset, std::int64_t length,
                              std::string_view text)
{
    auto [left, right] = cut(tree, offset, length);
    if (!text.empty())
        left = append(std::move(left), text);
    tree.m_root = merge(left, right);
}

void PieceTreeEditor::replace(PieceTree &tree, std::int64_t offset, std::int64_t length,
                              const PieceTree &inserted)
{
    const auto [left, right] = cut(tree, offset, length);
    tree.m_root = merge(merge(left, inserted.m_root), right);
}

PieceTree PieceTreeEditor::build(std::string text)
{
    PieceTree tree;
    auto owner = std::make_shared<const std::string>(std::move(text));
    tree.m_root = buildFromBlock({owner, owner->data()}, *owner);
    return tree;
}

std::optional<PieceTree> PieceTreeEditor::buildEncoded(std::string bytes,
                                                       const ICharacterCodec &codec,
                                                       std::string_view text, int state)
{
    const auto owner = std::make_shared<const std::string>(std::move(bytes));
    PieceTree tree;
    std::string decoded;
    std::size_t at = 0;
    while (at < owner->size()) {
        const int start = state;
        const std::size_t length = codec.decode(std::string_view(*owner).substr(at),
                                                static_cast<std::size_t>(PieceTree::maxPieceSize),
                                                decoded, state);
        if (decoded.empty() || text.substr(0, decoded.size()) != decoded)
            return std::nullopt;
        tree.m_root = merge(
            tree.m_root,
            leaf(Piece::encoded(std::shared_ptr<const char>(owner, owner->data() + at),
                                static_cast<std::int64_t>(length), codec, decoded, start,
                                state)));
        at += length;
        text.remove_prefix(decoded.size());
    }
    if (!text.empty())
        return std::nullopt;
    tree.setFinalState(state);
    return tree;
}

PieceTree PieceTreeEditor::build(std::vector<PieceTree::Piece> pieces)
{
    PieceTree tree;
    for (Piece &piece : pieces)
        tree.m_root = merge(tree.m_root, leaf(std::move(piece)));
    return tree;
}

PieceTree PieceTreeEditor::transform(const PieceTree &tree, const PieceFunction &function)
{
    PieceTree result;
    result.m_finalState = tree.m_finalState;
    result.m_root = transformNode(tree.m_root, function);
    return result;
}

PieceTreeEditor::NodePtr PieceTreeEditor::transformNode(const NodePtr &node,
                                                        const PieceFunction &function)
{
    if (!node)
        return nullptr;
    NodePtr left = transformNode(node->left, function);
    Piece piece = function(node->piece);
    NodePtr right = transformNode(node->right, function);
    // 何も変わらない部分は、元のノードをそのまま使う
    if (left == node->left && right == node->right && piece.data == node->piece.data
        && piece.codec == node->piece.codec && piece.encodedSize == node->piece.encodedSize) {
        return node;
    }
    return makeNode(std::move(left), std::move(piece), std::move(right), node->priority);
}

} // namespace igusado::igusa
