// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/detail/piecetextbuffer.h>

#include "buffer/piecetree.h"
#include "common/utf8.h"

#include <algorithm>
#include <utility>

namespace igusado::igusa {

namespace {

TextOffset treeLineStart(const PieceTree &tree, std::int64_t line)
{
    line = std::clamp<std::int64_t>(line, 0, tree.lineBreakCount());
    return line == 0 ? 0 : tree.offsetAfterLineBreak(line - 1);
}

std::int64_t treeLineAt(const PieceTree &tree, TextOffset offset)
{
    return tree.lineBreaksBefore(std::clamp<TextOffset>(offset, 0, tree.size()));
}

void treeVisit(const PieceTree &tree, TextOffset offset, std::int64_t length,
               const ITextReader::ChunkVisitor &visitor)
{
    const TextOffset begin = std::clamp<TextOffset>(offset, 0, tree.size());
    tree.visit(begin, std::clamp<std::int64_t>(length, 0, tree.size() - begin), visitor);
}

void treeVisitEncoded(const PieceTree &tree, TextOffset offset, std::int64_t length,
                      const std::string &encoding, const ITextReader::EncodedVisitor &visitor)
{
    std::string storage;
    tree.visitPieces(offset, length, [&](const PieceTree::Piece &piece, std::int64_t from,
                                         std::int64_t to) {
        if (!piece.codec || piece.codec->name() != encoding) {
            visitor({piece.text(storage, to).substr(static_cast<std::size_t>(from))});
            return;
        }
        // 途中までのときだけ、変換してバイト数と状態を調べる
        const std::string_view stored = piece.stored();
        const auto bytesTo = [&](std::int64_t position, int &state) {
            state = position == piece.size ? piece.endState : piece.startState;
            if (position == 0 || position == piece.size)
                return position ? stored.size() : 0;
            return piece.codec->decode(stored, static_cast<std::size_t>(position), storage, state);
        };
        EncodedChunk chunk;
        chunk.encoded = true;
        const std::size_t begin = bytesTo(from, chunk.startState);
        chunk.data = stored.substr(begin, bytesTo(to, chunk.endState) - begin);
        visitor(chunk);
    });
    if (tree.finalState() != 0 && offset + length >= tree.size())
        visitor({{}, true, tree.finalState(), tree.finalState()});
}

class Snapshot final : public ITextReader
{
public:
    explicit Snapshot(PieceTree tree) : m_tree(std::move(tree)) {}

    TextOffset size() const override { return m_tree.size(); }
    std::int64_t lineCount() const override { return m_tree.lineBreakCount() + 1; }
    TextOffset lineStart(std::int64_t line) const override { return treeLineStart(m_tree, line); }
    std::int64_t lineAt(TextOffset offset) const override { return treeLineAt(m_tree, offset); }
    void visit(TextOffset offset, std::int64_t length,
               const ChunkVisitor &visitor) const override
    {
        treeVisit(m_tree, offset, length, visitor);
    }
    void visitEncoded(TextOffset offset, std::int64_t length, const std::string &encoding,
                      const EncodedVisitor &visitor) const override
    {
        treeVisitEncoded(m_tree, offset, length, encoding, visitor);
    }

private:
    const PieceTree m_tree;
};

} // namespace

struct PieceTextBuffer::Storage
{
    PieceTree tree;
    PieceTreeEditor editor;
};

PieceTextBuffer::PieceTextBuffer()
    : m_storage(std::make_unique<Storage>())
{
}

PieceTextBuffer::~PieceTextBuffer()
    = default;

TextOffset PieceTextBuffer::size() const
{
    return m_storage->tree.size();
}

std::int64_t PieceTextBuffer::lineCount() const
{
    return m_storage->tree.lineBreakCount() + 1;
}

TextOffset PieceTextBuffer::lineStart(std::int64_t line) const
{
    return treeLineStart(m_storage->tree, line);
}

std::int64_t PieceTextBuffer::lineAt(TextOffset offset) const
{
    return treeLineAt(m_storage->tree, offset);
}

void PieceTextBuffer::visit(TextOffset offset, std::int64_t length,
                            const ChunkVisitor &visitor) const
{
    treeVisit(m_storage->tree, offset, length, visitor);
}

void PieceTextBuffer::visitEncoded(TextOffset offset, std::int64_t length,
                                   const std::string &encoding,
                                   const EncodedVisitor &visitor) const
{
    treeVisitEncoded(m_storage->tree, offset, length, encoding, visitor);
}

EditResult PieceTextBuffer::checkEdit(TextOffset offset, std::int64_t length,
                                      std::string_view text) const
{
    if (offset < 0 || length < 0 || offset > size() || length > size() - offset)
        return EditResult::OutOfRange;
    if (!isCharBoundary(offset) || !isCharBoundary(offset + length))
        return EditResult::NotCharBoundary;
    if (!utf8::isValid(text))
        return EditResult::InvalidUtf8;
    return EditResult::Ok;
}

EditResult PieceTextBuffer::replace(TextOffset offset, std::int64_t length,
                                    std::string_view text)
{
    const EditResult checked = checkEdit(offset, length, text);
    if (checked != EditResult::Ok || (length == 0 && text.empty()))
        return checked;
    const auto inserted = static_cast<std::int64_t>(text.size());
    m_storage->editor.replace(m_storage->tree, offset, length, text);
    notify({offset, length, inserted});
    return EditResult::Ok;
}

EditResult PieceTextBuffer::replaceTree(TextOffset offset, std::int64_t length,
                                        std::string_view text, const PieceTree &inserted)
{
    const EditResult checked = checkEdit(offset, length, text);
    if (checked != EditResult::Ok || (length == 0 && text.empty()))
        return checked;
    m_storage->editor.replace(m_storage->tree, offset, length, inserted);
    notify({offset, length, inserted.size()});
    return EditResult::Ok;
}

EditResult PieceTextBuffer::assign(std::string text)
{
    if (!utf8::isValid(text))
        return EditResult::InvalidUtf8;
    assigned();
    setTree(m_storage->editor.build(std::move(text)));
    return EditResult::Ok;
}

std::optional<PieceTree> PieceTextBuffer::buildTree(std::string bytes, const ICharacterCodec &codec,
                                                    std::string_view text)
{
    return m_storage->editor.buildEncoded(std::move(bytes), codec, text);
}

std::optional<PieceTree> PieceTextBuffer::buildTree(const EncodedText &content,
                                                    const ICharacterCodec &codec,
                                                    std::string_view text)
{
    PieceTree tree;
    std::string decoded;
    for (const EncodedPart &part : content.parts) {
        PieceTree built;
        std::size_t size = part.bytes.size();
        if (part.encoded) {
            int state = part.startState;
            if (codec.decode(part.bytes, text.size(), decoded, state) != part.bytes.size())
                return std::nullopt;
            size = decoded.size();
            auto encoded = m_storage->editor.buildEncoded(part.bytes, codec, text.substr(0, size),
                                                 part.startState);
            if (!encoded)
                return std::nullopt;
            built = std::move(*encoded);
        } else {
            if (text.substr(0, size) != part.bytes || !utf8::isValid(part.bytes))
                return std::nullopt;
            built = m_storage->editor.build(part.bytes);
        }
        m_storage->editor.replace(tree, tree.size(), 0, built);
        text.remove_prefix(size);
    }
    if (!text.empty())
        return std::nullopt;
    return tree;
}

void PieceTextBuffer::setTree(PieceTree tree)
{
    const std::int64_t oldSize = size();
    m_storage->tree = std::move(tree);
    notify({0, oldSize, size()});
}

void PieceTextBuffer::relocate(PieceTree tree)
{
    m_storage->tree = std::move(tree);
}

const PieceTree &PieceTextBuffer::tree() const
{
    return m_storage->tree;
}

std::shared_ptr<const ITextReader> PieceTextBuffer::snapshot() const
{
    return std::make_shared<Snapshot>(m_storage->tree);
}

ITextBuffer::ListenerId PieceTextBuffer::addChangeListener(ChangeListener listener)
{
    const ListenerId id = m_nextListenerId++;
    m_listeners.emplace(id, std::move(listener));
    return id;
}

void PieceTextBuffer::removeChangeListener(ListenerId id)
{
    m_listeners.erase(id);
}

void PieceTextBuffer::notify(const TextChange &change)
{
    ++m_revision;
    // 通知の中で登録・解除されてもよいように、コピーを回す
    const auto listeners = m_listeners;
    for (const auto &entry : listeners) {
        if (m_listeners.count(entry.first))
            entry.second(change);
    }
}

} // namespace igusado::igusa
