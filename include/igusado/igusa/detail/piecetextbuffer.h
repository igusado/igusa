// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include <igusado/igusa/buffer/itextbuffer.h>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace igusado::igusa {

class ICharacterCodec;
class PieceTree;

// ピーステーブルでテキストを保持する、オンメモリのテキストバッファの共通部分
class PieceTextBuffer : public ITextBuffer
{
public:
    PieceTextBuffer();
    ~PieceTextBuffer() override;
    PieceTextBuffer(const PieceTextBuffer &) = delete;
    PieceTextBuffer &operator=(const PieceTextBuffer &) = delete;

    TextOffset size() const override;
    std::int64_t lineCount() const override;
    TextOffset lineStart(std::int64_t line) const override;
    std::int64_t lineAt(TextOffset offset) const override;
    void visit(TextOffset offset, std::int64_t length,
               const ChunkVisitor &visitor) const override;
    void visitEncoded(TextOffset offset, std::int64_t length, const std::string &encoding,
                      const EncodedVisitor &visitor) const override;

    EditResult replace(TextOffset offset, std::int64_t length, std::string_view text) override;
    EditResult assign(std::string text) override;
    std::shared_ptr<const ITextReader> snapshot() const override;
    std::uint64_t revision() const override { return m_revision; }
    ListenerId addChangeListener(ChangeListener listener) override;
    void removeChangeListener(ListenerId id) override;

protected:
    // bytes を元の文字コードのまま保持する木を作る。変換した結果が text と違えば nullopt
    std::optional<PieceTree> buildTree(std::string bytes, const ICharacterCodec &codec,
                                       std::string_view text);
    std::optional<PieceTree> buildTree(const EncodedText &content, const ICharacterCodec &codec,
                                       std::string_view text);
    // 範囲を inserted に置き換えて通知する。text は inserted の内容
    EditResult replaceTree(TextOffset offset, std::int64_t length, std::string_view text,
                           const PieceTree &inserted);
    // 全体を入れ替えて通知する
    void setTree(PieceTree tree);
    // 同じテキストを別の場所で保持する木に入れ替える。編集ではないので通知しない
    void relocate(PieceTree tree);
    const PieceTree &tree() const;
    // assign() で入れ替える直前に呼ばれる
    virtual void assigned() {}

private:
    EditResult checkEdit(TextOffset offset, std::int64_t length, std::string_view text) const;
    void notify(const TextChange &change);

    struct Storage; // ピーステーブルの型を、このヘッダーに出さないため
    std::unique_ptr<Storage> m_storage;
    std::uint64_t m_revision = 0;
    std::map<ListenerId, ChangeListener> m_listeners;
    ListenerId m_nextListenerId = 1;
};

} // namespace igusado::igusa
